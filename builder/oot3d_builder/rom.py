"""The player's dump: is it the one title we play, decrypted and intact; its code.elf and RomFS range.

The header checks are read here (a few hundred bytes), everything else is romtool's: `verif` (the
exheader, ExeFS, superblock and RomFS merkle hashes), `elf` (code.elf) and `romfs-range` (where the
RomFS lies in the file). The RomFS itself is never read here: apk.py streams it from the dump.
No keys are handled (ROADMAP D7): an encrypted dump is refused, never decrypted.

Sources (all saved in docs/reference/):
- NCSD - 3dbrew.html: magic "NCSD" at 0x100, partition table at 0x120 ({offset, size} u32 in
  media units of 0x200).
- NCCH - 3dbrew.html: magic "NCCH" at 0x100, 0x150 "Product code" (0x10 bytes), 0x160
  "Extended header SHA-256 hash (SHA256 of 2x Alignment Size, beginning at 0x0 of ExHeader)",
  0x180 exheader size; the exheader follows the 0x200-byte header.
- docs/rom-layout.md, "Decryption check": sha256(NCCH+0x200 .. +0x5FF) == NCCH+0x160; "ExeFS":
  the NCCH's ExeFS offset at 0x1A0 (media units), a header of 10 entries {char name[8], offset u32,
  size u32}, file data from header + 0x200 (romtool verif checks each file's hash).
"""
from __future__ import annotations

import hashlib
import os
import shutil
import struct
import subprocess
import tempfile
from dataclasses import dataclass
from pathlib import Path

# {product code: (region, SHA-256 of the stored .code from the ExeFS header)}; mirrors kTitles in
# romtool/src/romtool.cpp. The build is told by its .code, not by the card's title version.
# The hashes are identifiers of a build only (owner, 2026-12-09), no content; each was measured on
# the owner's dump of that region (USA Rev 1 .cci, Europe .3ds, Japan .3ds).
# ASSUMPTION: the card title version does not tell the build: the owner's JPN .3ds reads 0 (card
# info 0x200 is 0xFFFFFFFF) with the same .code as the eShop title (TMD 16); a .3ds converted
# from a CIA likely zeroes it for any region. Flips if a Rev 0 and a Rev 1 .code are found to
# share one ExeFS hash.
TITLES = {
    "CTR-P-AQEE": ("USA", "53d792affc60a195e65d196896e3eabcef80b6cca918dcc9f14d92d6275160db"),
    "CTR-P-AQEP": ("EUR", "fe5830b147f48c4ec01f3c534823625104157c343725b32510acfe5ab3d407f3"),
    "CTR-P-AQEJ": ("JPN", "d35d0af509a5f2c4db6d6780f01b25c464b427b8be96ea072f0ffe8ac40bd13e"),
}
MEDIA_UNIT = 0x200
EXHEADER_HASHED = 0x400  # "2x Alignment Size" (NCCH page; docs/rom-layout.md: 0x4200..0x45FF)


class RomError(Exception):
    """The ROM is refused; the message says why. `kind` names the reason for the window, which
    words each kind for the player (gui.py): not_card, cut_short, no_game, foreign, encrypted,
    revision, verif (romtool's hashes fail: damaged or modified), tool (romtool itself failed or
    is missing; not the ROM's fault)."""

    def __init__(self, message: str, kind: str = "tool"):
        super().__init__(message)
        self.kind = kind


@dataclass(frozen=True)
class RomInfo:
    path: Path
    romfs_offset: int
    romfs_size: int


def _read(f, off: int, n: int) -> bytes:
    f.seek(off)
    b = f.read(n)
    if len(b) != n:
        raise RomError("the file is cut short: it is not a whole 3DS card image (.cci / .3ds)",
                       "cut_short")
    return b


def check_header(path: Path) -> str:
    """Refuse anything but a decrypted Ocarina of Time 3D card image (USA, Europe or Japan, each by its
    .code), by name; returns the region."""
    with open(path, "rb") as f:
        if _read(f, 0x100, 4) != b"NCSD":
            raise RomError("not a 3DS card image (.cci / .3ds): no NCSD header. "
                           "A .cia, .cxi or an encrypted container is not accepted", "not_card")
        p0_off, p0_size = struct.unpack("<II", _read(f, 0x120, 8))
        if p0_size == 0:
            raise RomError("the card image has no game partition", "no_game")
        ncch = p0_off * MEDIA_UNIT
        if _read(f, ncch + 0x100, 4) != b"NCCH":
            raise RomError("the game partition has no NCCH header", "no_game")
        product = _read(f, ncch + 0x150, 0x10).rstrip(b"\0").decode("ascii", "replace")
        if product not in TITLES:
            raise RomError(f"this is {product!r}, not The Legend of Zelda: Ocarina of Time 3D "
                           f"({', '.join(TITLES)}) - only those are supported", "foreign")
        region, want_code = TITLES[product]
        # The decryption check comes before the revision: the exheader hash needs no key, and an
        # encrypted dump is the commonest wrong input.
        want = _read(f, ncch + 0x160, 0x20)
        exh = _read(f, ncch + 0x200, EXHEADER_HASHED)
        if hashlib.sha256(exh).digest() != want:
            raise RomError("the ROM is encrypted (or damaged): its extended header does not match "
                           "its hash. Dump the card again as a decrypted image", "encrypted")
        # The ExeFS header: ten 16-byte entries (name, offset, size), hashes from 0x200 down
        # (3dbrew ExeFS); romtool verif later checks the file against its entry.
        (exefs_off,) = struct.unpack("<I", _read(f, ncch + 0x1A0, 4))
        exefs = _read(f, ncch + exefs_off * MEDIA_UNIT, 0x200)
        code_hex = ""
        for i in range(10):
            if exefs[i * 16:i * 16 + 8] == b".code\0\0\0":
                code_hex = exefs[0x200 - 32 * (i + 1):0x200 - 32 * i].hex()
                break
        if not code_hex:
            raise RomError("the game partition has no .code", "no_game")
        # Test hook, as in romtool.cpp: hashes of synthetic fixtures, unset in the product.
        extra = os.environ.get("OKARINA_TEST_BUILD_SHA256", "").split(",")
        if code_hex != want_code and code_hex not in extra:
            raise RomError(f"the .code of this {product} is not a build this port knows "
                           "(Rev 1 of the USA, Europe or Japan game)", "revision")
        return region


def _run(romtool: Path, *args: str) -> str:
    try:
        r = subprocess.run([str(romtool), *args], capture_output=True, text=True, timeout=600)
    except FileNotFoundError:
        raise RomError(f"romtool not found at {romtool}") from None
    except subprocess.TimeoutExpired:
        raise RomError(f"romtool {args[0]} did not finish in 10 minutes") from None
    if r.returncode != 0:
        tail = "\n".join((r.stdout + r.stderr).strip().splitlines()[-8:])
        # verif's refusal is the ROM's (a hash does not match); any other step's is romtool's.
        raise RomError(f"romtool {args[0]} refused the ROM (exit {r.returncode}):\n{tail}",
                       "verif" if args[0] == "verif" else "tool")
    return r.stdout


def verify(path: Path, romtool: Path) -> RomInfo:
    """The header checks, then romtool's verif; returns where the RomFS lies."""
    check_header(path)
    out = _run(romtool, "verif", str(path))
    if "RESULT: PASS" not in out.splitlines():
        raise RomError("romtool verif did not pass:\n" + out.strip(), "verif")
    # romfs-range prints <path>:0x<offset>:0x<size>; the path may hold colons, the numbers not.
    line = _run(romtool, "romfs-range", str(path)).strip().splitlines()[-1]
    try:
        _, off, size = line.rsplit(":", 2)
        romfs_offset, romfs_size = int(off, 16), int(size, 16)
    except ValueError:
        raise RomError(f"romtool romfs-range printed {line!r}, not <path>:<offset>:<size>") from None
    total = os.path.getsize(path)
    if romfs_size <= 0 or romfs_offset < 0 or romfs_offset + romfs_size > total:
        raise RomError(f"the RomFS range {romfs_offset:#x}+{romfs_size:#x} lies outside the "
                       f"{total:#x}-byte file", "cut_short")
    return RomInfo(path, romfs_offset, romfs_size)


def extract_elf(path: Path, romtool: Path, workdir: Path) -> Path:
    """romtool elf into a fresh directory under workdir; returns code.elf's path."""
    out = Path(tempfile.mkdtemp(prefix="elf-", dir=workdir))
    try:
        _run(romtool, "elf", str(path), "--out", str(out))
        elf = out / "code.elf"
        if not elf.is_file():
            raise RomError("romtool elf wrote no code.elf")
        return elf
    except BaseException:
        shutil.rmtree(out, ignore_errors=True)
        raise


def read_exefs_file(path: Path, name: str) -> bytes | None:
    """One ExeFS file of the (checked) dump, or None when it has none of that name."""
    with open(path, "rb") as f:
        ncch = struct.unpack("<I", _read(f, 0x120, 4))[0] * MEDIA_UNIT
        exefs = ncch + struct.unpack("<I", _read(f, ncch + 0x1A0, 4))[0] * MEDIA_UNIT
        header = _read(f, exefs, 0x200)
        for i in range(10):
            off, size = struct.unpack_from("<II", header, i * 16 + 8)
            # An entry of size 0 is an empty slot (romtool skips it the same way).
            if size and header[i * 16:i * 16 + 8].rstrip(b"\0") == name.encode():
                return _read(f, exefs + 0x200 + off, size)
    return None
