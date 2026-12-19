"""oot3d-builder build --rom <rom.cci> --out <game.apk> [settings]: the command line.
oot3d-builder shell --out <shell.apk>: the release shell, the template signed (ROADMAP item 144).
The window (gui.py) is frozen (owner 2026-12-05): the command line is the only way offered on the
PC, so no command opens it; gui.py stays in the tree, tested by tests/builder/gui_check.py."""
from __future__ import annotations

import argparse
import shutil
import sys
from pathlib import Path

from . import apk, build, keys, rom, shaderpack, sign
from .settings import GYRO_INVERT, LANGUAGES, RESOLUTIONS, Settings, SettingsError

# In a checkout the template and romtool are where app/build.sh --template and the CMake build
# put them; elsewhere they are given or found on PATH.
REPO = Path(__file__).resolve().parents[2]
DEFAULT_TEMPLATE = REPO / "build" / "template" / "oot3d-template.apk"
DEFAULT_ROMTOOL = REPO / "build" / "romtool"

OWN_USE = ("The APK holds your game data: it is for your own use on your own device. "
           "Do not share it.")


def _parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="oot3d-builder",
                                description="Build a playable APK for the Anbernic RG DS and RG DDS from your "
                                            "own decrypted ROM of Ocarina of Time 3D (US, Europe or Japan; .cci or .3ds).")
    sub = p.add_subparsers(dest="command")
    b = sub.add_parser("build", help="build a signed APK from a ROM")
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
                   help="2x: the sharpest, twice the 3DS size on the RG DS, three times on the RG DDS "
                        "(default); native: the panels' size; 1x: the 3DS size")
    b.add_argument("--aspect-4-3", action=argparse.BooleanOptionalAction, default=d.aspect_4_3,
                   help="the top picture on the whole 4:3 panel, the HUD at 1:1 with it "
                        "(default on; off: the 3DS's own shape); no effect on the RG DDS, whose "
                        "top panel is 5:3")
    b.add_argument("--gyro", action=argparse.BooleanOptionalAction, default=d.gyro,
                   help="aim by moving the device (default on)")
    b.add_argument("--gyro-sens", type=int, default=d.gyro_sens, metavar="PERCENT",
                   help="the turn given per turn of the device, 1-1000 %% (default 100)")
    b.add_argument("--gyro-invert", choices=list(GYRO_INVERT), default=d.gyro_invert,
                   help="turn yaw, pitch or both the other way (default none)")
    b.add_argument("--counter", action=argparse.BooleanOptionalAction, default=d.counter,
                   help="show the frame counter from the start (R3 toggles it; default off)")
    b.add_argument("--language", choices=list(LANGUAGES), default=d.language,
                   help="the game's language if the version has it, else English (default: the "
                        "device's; the in-game menu can change it)")
    b.add_argument("--shader-cache", type=Path, default=None, metavar="DIR",
                   help="a shader cache pulled from an RG DS (tools/shader-cache.sh pull): the "
                        "first start copies it instead of building the shaders, as long as "
                        "the device has the same graphics driver")
    sh = sub.add_parser("shell", help="sign the template as the release shell, which imports "
                                      "the ROM on the device (no game data)")
    sh.add_argument("--out", required=True, type=Path, help="the shell APK to write")
    sh.add_argument("--template", type=Path, default=None,
                    help=f"the template APK (default: {DEFAULT_TEMPLATE})")
    sh.add_argument("--key-dir", type=Path, default=None,
                    help=f"where the signing key is kept; it must exist (default: {keys.config_dir()})")
    return p


def _shell(a: argparse.Namespace) -> int:
    try:
        template = a.template or DEFAULT_TEMPLATE
        if not template.is_file():
            raise apk.ApkError(f"no template APK at {template}: give --template "
                               "(sh app/build.sh --template <dir> makes one)")
        r = build.shell(template, a.out, a.key_dir)
    except (apk.ApkError, sign.SignError, keys.KeyFileError, OSError) as e:
        print(f"oot3d-builder: {e}", file=sys.stderr)
        print("SHELL: FAIL", file=sys.stderr)
        return 1
    print(f"signing key: {r.key_file}")
    print(f"SHELL: PASS {r.out} ({r.size} bytes)")
    return 0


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
    p = _parser()
    a = p.parse_args(argv)
    if a.command is None:
        p.print_help(sys.stderr)
        return 2
    if a.command == "shell":
        return _shell(a)
    try:
        s = Settings(resolution=a.resolution, aspect_4_3=a.aspect_4_3, gyro=a.gyro,
                     gyro_sens=a.gyro_sens, gyro_invert=a.gyro_invert, counter=a.counter,
                     language=a.language)
        s.validate()
        template = a.template or DEFAULT_TEMPLATE
        if not template.is_file():
            raise apk.ApkError(f"no template APK at {template}: give --template "
                               "(sh app/build.sh --template <dir> makes one)")
        print(OWN_USE)
        r = build.build(a.rom, a.out, template, _romtool(a.romtool), s, a.key_dir,
                        shader_cache=a.shader_cache)
    except (SettingsError, rom.RomError, apk.ApkError, sign.SignError, keys.KeyFileError,
            shaderpack.PackError, OSError) as e:
        print(f"oot3d-builder: {e}", file=sys.stderr)
        print("BUILD: FAIL", file=sys.stderr)
        return 1
    print(f"settings: {' '.join(f'{k}={v}' for k, v in s.values().items())}")
    print(f"signing key: {r.key_file}")
    print(f"BUILD: PASS {r.out} ({r.size} bytes)")
    return 0
