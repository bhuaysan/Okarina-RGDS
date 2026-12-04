"""oot3d-builder build --rom <dump.cci> --out <game.apk> [settings]: the command line."""
from __future__ import annotations

import argparse
import shutil
import sys
from pathlib import Path

from . import apk, build, keys, rom, sign
from .settings import GYRO_INVERT, RESOLUTIONS, Settings, SettingsError

# In a checkout the template and romtool are where app/build.sh --template and the CMake build
# put them; elsewhere they are given or found on PATH.
REPO = Path(__file__).resolve().parents[2]
DEFAULT_TEMPLATE = REPO / "build" / "template" / "oot3d-template.apk"
DEFAULT_ROMTOOL = REPO / "build" / "romtool"

OWN_USE = ("The APK holds your game data: it is for your own use on your own device. "
           "Do not share it.")


def _parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="oot3d-builder",
                                description="Build a playable APK for the Anbernic RG DS from your "
                                            "own decrypted dump of Ocarina of Time 3D (USA, Rev 1).")
    sub = p.add_subparsers(dest="command", required=True)
    b = sub.add_parser("build", help="build a signed APK from a dump")
    b.add_argument("--rom", required=True, type=Path, help="the decrypted card image (.cci / .3ds)")
    b.add_argument("--out", required=True, type=Path, help="the APK to write")
    b.add_argument("--template", type=Path, default=None,
                   help=f"the template APK (default: {DEFAULT_TEMPLATE})")
    b.add_argument("--romtool", type=Path, default=None,
                   help=f"romtool (default: {DEFAULT_ROMTOOL}, else romtool on PATH)")
    b.add_argument("--key-dir", type=Path, default=None,
                   help=f"where the signing key is kept (default: {keys.config_dir()})")
    d = Settings()
    b.add_argument("--resolution", choices=list(RESOLUTIONS), default=d.resolution,
                   help="2x: twice the 3DS size (default); native: the panels' size; 1x: the 3DS size")
    b.add_argument("--panel", action=argparse.BooleanOptionalAction, default=d.panel,
                   help="the top picture on the whole panel (default on)")
    b.add_argument("--hud", action=argparse.BooleanOptionalAction, default=None,
                   help="the HUD at 1:1, needs --panel (default on with --panel)")
    b.add_argument("--sound", action=argparse.BooleanOptionalAction, default=d.sound,
                   help="sound (default on)")
    b.add_argument("--gyro", action=argparse.BooleanOptionalAction, default=d.gyro,
                   help="aim by moving the device (default on)")
    b.add_argument("--gyro-sens", type=int, default=d.gyro_sens, metavar="PERCENT",
                   help="the turn given per turn of the device, 1-1000 %% (default 100)")
    b.add_argument("--gyro-invert", choices=list(GYRO_INVERT), default=d.gyro_invert,
                   help="turn yaw, pitch or both the other way (default none)")
    b.add_argument("--counter", action=argparse.BooleanOptionalAction, default=d.counter,
                   help="show the frame counter from the start (R3 toggles it; default off)")
    return p


def _romtool(given: Path | None) -> Path:
    if given:
        return given
    if DEFAULT_ROMTOOL.is_file():
        return DEFAULT_ROMTOOL
    found = shutil.which("romtool")
    if not found:
        raise rom.RomError("romtool not found: give --romtool")
    return Path(found)


def main(argv: list[str] | None = None) -> int:
    a = _parser().parse_args(argv)
    try:
        s = Settings(resolution=a.resolution, panel=a.panel,
                     hud=a.panel if a.hud is None else a.hud, sound=a.sound, gyro=a.gyro,
                     gyro_sens=a.gyro_sens, gyro_invert=a.gyro_invert, counter=a.counter)
        s.validate()
        template = a.template or DEFAULT_TEMPLATE
        if not template.is_file():
            raise apk.ApkError(f"no template APK at {template}: give --template "
                               "(sh app/build.sh --template <dir> makes one)")
        print(OWN_USE)
        r = build.build(a.rom, a.out, template, _romtool(a.romtool), s, a.key_dir)
    except (SettingsError, rom.RomError, apk.ApkError, sign.SignError, keys.KeyFileError,
            OSError) as e:
        print(f"oot3d-builder: {e}", file=sys.stderr)
        print("BUILD: FAIL", file=sys.stderr)
        return 1
    print(f"settings: {' '.join(f'{k}={v}' for k, v in s.values().items())}")
    print(f"signing key: {r.key_file}")
    print(f"BUILD: PASS {r.out} ({r.size} bytes)")
    return 0
