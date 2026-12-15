"""One build: check the dump, extract, assemble, sign, and only then put the APK in its place.

The output is written to a temporary file beside it and renamed over the destination when it is
complete and signed (os.replace is atomic on one file system), so a failed or interrupted build
never leaves a half-written APK and never touches an older one at that path.

Progress goes to `progress(fraction)` (0..1); the callback may raise Cancelled to stop the build,
which then cleans up like any failure. It is called between steps and while the RomFS is copied
and signed; a running romtool step (verif, elf) is not interrupted, so a cancel waits for it.
"""
from __future__ import annotations

import os
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

from . import apk, icon, keys, rom, shaderpack, sign
from .settings import Settings


class Cancelled(Exception):
    """The build was stopped by its caller (the window's Cancel)."""


# The share of the whole build each step takes: a build from the real ROM (warm page cache,
# 2026-12-05) spent 3.5 s in the check (romtool verif hashes the whole RomFS), 0.1 s extracting,
# 0.5 s copying and 0.3 s signing, 4.4 s in all. The check reports no progress of its own.
P_CHECKED, P_EXTRACTED, P_ASSEMBLED = 0.70, 0.80, 0.92


@dataclass
class Result:
    out: Path
    key_file: Path
    key_made: bool
    size: int


def build(rom_path: Path, out: Path, template: Path, romtool: Path, settings: Settings,
          key_dir: Path | None = None, log: Callable[[str], None] = print,
          progress: Callable[[float], None] | None = None,
          shader_cache: Path | None = None) -> Result:
    step = progress or (lambda _: None)
    props = settings.properties()  # refuses bad settings before any work
    rom_path, out = Path(rom_path), Path(out)
    if out.is_dir():
        raise apk.ApkError(f"the output {out} is a directory: give the APK's file name")
    # The output never replaces an input: the dump, the template or the signing key.
    key_path = (key_dir or keys.config_dir()) / keys.KEY_FILE
    for what, p in (("the ROM", rom_path), ("the template", Path(template)), ("the signing key", key_path)):
        if out.exists() and p.exists() and os.path.samefile(p, out):
            raise apk.ApkError(f"the output would overwrite {what}")
    apk.check_template(template).close()
    log(f"checking {rom_path.name}")
    step(0.0)
    info = rom.verify(rom_path, romtool)
    step(P_CHECKED)
    # The launcher icon is the dump's own (its Home Menu icon); without one the template's
    # placeholder stays.
    icon_png = None
    smdh = rom.read_exefs_file(rom_path, "icon")
    try:
        if smdh is None:
            raise icon.IconError("the ROM has no ExeFS icon")
        icon_png = icon.png(icon.decode_large(smdh))
        log("launcher icon: the ROM's own")
    except icon.IconError as e:
        log(f"launcher icon: the template's placeholder ({e})")
    key, cert, key_file, made = keys.load_or_create(key_dir)
    if made:
        log(f"made a new signing key: {key_file} - with it a new build installs as an update; "
            "the saves stay in Okarina-RGDS/saves on the device either way")
    out.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=f".{out.name}.", suffix=".tmp", dir=out.parent)
    tmp = Path(tmp_name)
    try:
        with tempfile.TemporaryDirectory(prefix="oot3d-builder-") as work:
            elf = rom.extract_elf(rom_path, romtool, Path(work))
            pack = None
            if shader_cache is not None:
                pack = Path(work) / "shader-cache.pack"
                with open(pack, "wb") as pf:
                    shaderpack.write(shader_cache, pf, log)
            step(P_EXTRACTED)
            copied = 0

            def on_copy(n: int) -> None:
                nonlocal copied
                copied += n
                step(P_EXTRACTED + (P_ASSEMBLED - P_EXTRACTED) * copied / info.romfs_size)
            log(f"assembling ({info.romfs_size // (1 << 20)} MiB of game data)")
            f = os.fdopen(fd, "r+b")
            fd = -1  # f owns the descriptor now and closes it
            with f, apk.check_template(template) as template_zip, open(template, "rb") as tf:
                apk.assemble(f, template_zip, tf, props, elf, rom_path, info.romfs_offset,
                             info.romfs_size, icon_png, on_copy, pack)
                log("signing (APK Signature Scheme v2)")
                total = max(1, f.seek(0, os.SEEK_END))
                signed = 0

                def on_sign(n: int) -> None:
                    nonlocal signed
                    signed += n
                    step(P_ASSEMBLED + (1 - P_ASSEMBLED) * min(1.0, signed / total))
                sign.sign_in_place(f, key, cert, on_sign)
                f.flush()
                os.fsync(f.fileno())
        os.chmod(tmp, 0o644)
        step(1.0)  # the last point a cancel stops the build: after it the APK is in place
        os.replace(tmp, out)
    except BaseException:
        if fd != -1:
            os.close(fd)
        tmp.unlink(missing_ok=True)
        raise
    return Result(out, key_file, made, out.stat().st_size)


def shell(template: Path, out: Path, key_dir: Path | None = None,
          log: Callable[[str], None] = print) -> Result:
    """The release shell (ROADMAP item 144 slice 5, D51): the template as it is, signed with the
    key in key_dir, so it installs and imports the player's ROM on the device. Nothing is added:
    the shell carries no game data and no settings (the device's settings screen writes them).

    The key must exist already: the shell's signer is the project's key, which every later shell
    must carry for an update, so a missing key is refused rather than a new one made. The output
    is written beside its place and renamed when signed, as a build's is."""
    template, out = Path(template), Path(out)
    if out.is_dir():
        raise apk.ApkError(f"the output {out} is a directory: give the APK's file name")
    key_path = (key_dir or keys.config_dir()) / keys.KEY_FILE
    for what, p in (("the template", template), ("the signing key", key_path)):
        if out.exists() and p.exists() and os.path.samefile(p, out):
            raise apk.ApkError(f"the output would overwrite {what}")
    key, cert, key_file = keys.load(key_dir)
    apk.check_template(template).close()
    out.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=f".{out.name}.", suffix=".tmp", dir=out.parent)
    tmp = Path(tmp_name)
    try:
        with os.fdopen(fd, "r+b") as f:
            fd = -1
            with open(template, "rb") as src:
                while b := src.read(1 << 20):
                    f.write(b)
            log("signing (APK Signature Scheme v2)")
            sign.sign_in_place(f, key, cert)
            f.flush()
            os.fsync(f.fileno())
        os.chmod(tmp, 0o644)
        os.replace(tmp, out)
    except BaseException:
        if fd != -1:
            os.close(fd)
        tmp.unlink(missing_ok=True)
        raise
    return Result(out, key_file, False, out.stat().st_size)
