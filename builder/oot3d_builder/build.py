"""One build: check the dump, extract, assemble, sign, and only then put the APK in its place.

The output is written to a temporary file beside it and renamed over the destination when it is
complete and signed (os.replace is atomic on one file system), so a failed or interrupted build
never leaves a half-written APK and never touches an older one at that path.
"""
from __future__ import annotations

import os
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

from . import apk, icon, keys, rom, sign
from .settings import Settings


@dataclass
class Result:
    out: Path
    key_file: Path
    key_made: bool
    size: int


def build(rom_path: Path, out: Path, template: Path, romtool: Path, settings: Settings,
          key_dir: Path | None = None, log: Callable[[str], None] = print) -> Result:
    props = settings.properties()  # refuses bad settings before any work
    rom_path, out = Path(rom_path), Path(out)
    if out.is_dir():
        raise apk.ApkError(f"the output {out} is a directory: give the APK's file name")
    # The output never replaces an input: the dump, the template or the signing key.
    key_path = (key_dir or keys.config_dir()) / keys.KEY_FILE
    for what, p in (("the dump", rom_path), ("the template", Path(template)), ("the signing key", key_path)):
        if out.exists() and p.exists() and os.path.samefile(p, out):
            raise apk.ApkError(f"the output would overwrite {what}")
    apk.check_template(template).close()
    log(f"checking {rom_path.name}")
    info = rom.verify(rom_path, romtool)
    # The launcher icon is the dump's own (its Home Menu icon); without one the template's
    # placeholder stays.
    icon_png = None
    smdh = rom.read_exefs_file(rom_path, "icon")
    try:
        if smdh is None:
            raise icon.IconError("the dump has no ExeFS icon")
        icon_png = icon.png(icon.decode_large(smdh))
        log("launcher icon: the dump's own")
    except icon.IconError as e:
        log(f"launcher icon: the template's placeholder ({e})")
    key, cert, key_file, made = keys.load_or_create(key_dir)
    if made:
        log(f"made a new signing key: {key_file} - back it up: without it a new build installs "
            "only after an uninstall, which deletes the saves")
    out.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=f".{out.name}.", suffix=".tmp", dir=out.parent)
    tmp = Path(tmp_name)
    try:
        with tempfile.TemporaryDirectory(prefix="oot3d-builder-") as work:
            elf = rom.extract_elf(rom_path, romtool, Path(work))
            log(f"assembling ({info.romfs_size // (1 << 20)} MiB of game data)")
            f = os.fdopen(fd, "r+b")
            fd = -1  # f owns the descriptor now and closes it
            with f, apk.check_template(template) as template_zip, open(template, "rb") as tf:
                apk.assemble(f, template_zip, tf, props, elf, rom_path, info.romfs_offset,
                             info.romfs_size, icon_png)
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
    return Result(out, key_file, made, out.stat().st_size)
