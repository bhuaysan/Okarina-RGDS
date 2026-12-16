"""The shader pack: the program binaries of an RG DS's shader cache in one STORED asset of the APK.

The first start on the RG DS links 1080 shader programs in about 18 s, play links their pairs at
about 1.8 s each, and only the device's own driver can make them. A cache pulled from a device
(tools/shader-cache.sh pull) goes into the APK, and the first start then takes each program from
there. app/jni/shader_pack.h has the layout and reads it.

A pack never has to fit: a binary's name is a hash of the program's text and the driver's strings,
so the app of another build or on another driver does not ask for it and links as without a pack.
"""
from __future__ import annotations

import re
import struct
from pathlib import Path
from typing import BinaryIO, Callable

MAGIC = b"OKSHPAK1"
BINARY_MAGIC = b"PICABIN1"  # runtime/pica/replay/fshader.cpp: magic, u32 GL format, u32 length
BINARY_HEAD = 16
MAX_FILES = 65536
MAX_BINARY = (16 << 20) + BINARY_HEAD
NAME = re.compile(r"[0-9a-f]{16}\.bin")


class PackError(Exception):
    """The folder is no shader cache; the message says why."""


def write(folder: Path, out: BinaryIO, log: Callable[[str], None] = print) -> int:
    """Writes the pack of the cache in `folder` to `out` (from where it stands); its size.

    A file that is cut short (a power loss while the device saved it) is left out and told: the
    device links that program itself."""
    folder = Path(folder)
    if not folder.is_dir():
        raise PackError(f"the shader cache {folder} is not a folder")
    files, cut = [], []
    for p in sorted(folder.iterdir()):
        if not NAME.fullmatch(p.name):
            continue
        size = p.stat().st_size
        with open(p, "rb") as f:
            head = f.read(BINARY_HEAD)
        whole = (len(head) == BINARY_HEAD and head[:8] == BINARY_MAGIC and size <= MAX_BINARY
                 and BINARY_HEAD < size == BINARY_HEAD + struct.unpack_from("<I", head, 12)[0])
        if whole:
            files.append((int(p.stem, 16), p, size))
        else:
            cut.append(p.name)
    if cut:
        log(f"shader cache: {len(cut)} files left out, not whole: {' '.join(cut[:5])}"
            + (" ..." if len(cut) > 5 else ""))
    if not files:
        raise PackError(f"{folder} holds no shader binaries (<16 hex digits>.bin): pull the cache "
                        "from an RG DS with tools/shader-cache.sh")
    if len(files) > MAX_FILES:
        raise PackError(f"{folder} holds {len(files)} shader binaries, more than {MAX_FILES}")
    at = 16 + 16 * len(files)
    table = [struct.pack("<8sII", MAGIC, len(files), 0)]
    for key, _, size in files:
        table.append(struct.pack("<QII", key, at, size))
        at += size
        if at > 0xFFFFFFFF:
            raise PackError(f"{folder} holds more than 4 GiB of shader binaries")
    out.write(b"".join(table))
    for _, p, size in files:
        data = p.read_bytes()
        if len(data) != size:
            raise PackError(f"{p} changed while it was read")
        out.write(data)
    log(f"shader cache: {len(files)} programs, {at / 1e6:.1f} MB")
    return at
