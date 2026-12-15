"""The APK's zip: the template's entries as they are, plus the game's three assets and, when given,
its shader pack.

The format is PKWARE's APPNOTE (local file header 0x04034b50, central directory header 0x02014b50,
end of central directory 0x06054b50; extra fields are {id u16, size u16, data} blocks a reader
skips by id when it does not know them). The template's entries are copied raw (compressed bytes,
CRC and sizes from its central directory), so nothing of the shell is recompressed.

Alignment, as zipalign -p 4 checks it: every STORED entry's data starts on a 4-byte boundary, a
STORED `.so` on 4096 (the page). assets/game/romfs.bin is STORED: the app maps it in place from the
installed APK (AssetManager.openFd, docs/builder.md). The padding is an extra block of the private
id PAD_EXTRA_ID in the local header; the central directory carries no extra.

Zip64 is never written: the APK Signature Scheme v2 requires the central directory to be followed
immediately by the end of central directory record (docs/reference/APK Signature Scheme v2 -
source.android.com.html, "Verification" step 1), which a Zip64 end record and locator would break.
An APK that would need it (an entry, offset or archive of 4 GiB or more, 65535 entries or more) is
refused by name; the game's ~470 MB is far below that.
"""
from __future__ import annotations

import json
import struct
import zipfile
import zlib
from dataclasses import dataclass
from pathlib import Path
from typing import BinaryIO, Callable

# Format 3 (ROADMAP item 144 slice 5): the template may also be the release shell, the same zip
# signed with the project's key (APK Signature Scheme v2, `oot3d-builder shell`). Its signing
# block sits between the last entry and the central directory; entries are copied from their
# local headers, so the block is never copied and the build signs with the player's key alone.
# Format 2 had no import screen (slice 3) and no settings screen (slice 4).
TEMPLATE_FORMAT = 3
TEMPLATE_PACKAGE = "dev.okarina.game"
SETTINGS_NAME = "assets/settings.properties"
ELF_NAME = "assets/game/code.elf"
ROMFS_NAME = "assets/game/romfs.bin"
SHADERS_NAME = "assets/game/shader-cache.pack"
RESERVED_PREFIXES = ("assets/game/", "META-INF/")

LOCAL_SIG = 0x04034B50
CENTRAL_SIG = 0x02014B50
EOCD_SIG = 0x06054B50
LOCAL_FIXED = 30
PAD_EXTRA_ID = 0xD935
STORED, DEFLATED = 0, 8
LIMIT32 = 0xFFFFFFFF
LIMIT16 = 0xFFFF
COPY = 1 << 20
# New entries carry one fixed time (DOS date 2008-01-01 00:00), so the same inputs give the same
# zip bytes.
DOS_TIME, DOS_DATE = 0, (28 << 9) | (1 << 5) | 1

Progress = Callable[[int], None]


class ApkError(Exception):
    """The template or the archive is refused; the message names why."""


@dataclass
class _Central:
    name: bytes
    flags: int
    method: int
    time: int
    date: int
    crc: int
    csize: int
    usize: int
    offset: int
    version: int


def alignment(name: str, method: int) -> int:
    if method != STORED:
        return 1
    return 4096 if name.endswith(".so") else 4


def check_template(path: Path) -> zipfile.ZipFile:
    """Open the template and refuse one this builder does not know."""
    try:
        zf = zipfile.ZipFile(path)
    except (OSError, zipfile.BadZipFile) as e:
        raise ApkError(f"the template {path} is not a zip: {e}") from None
    try:
        try:
            meta = json.loads(zf.read("assets/template.json"))
        except KeyError:
            raise ApkError(f"{path} is not an oot3d template: no assets/template.json") from None
        except ValueError as e:
            raise ApkError(f"{path}: assets/template.json is not JSON: {e}") from None
        if not isinstance(meta, dict) or meta.get("template") != TEMPLATE_FORMAT:
            raise ApkError(f"{path}: template format {meta.get('template') if isinstance(meta, dict) else meta!r}"
                           f" is not {TEMPLATE_FORMAT}, the one this builder knows")
        if meta.get("package") != TEMPLATE_PACKAGE:
            raise ApkError(f"{path}: package {meta.get('package')!r} is not {TEMPLATE_PACKAGE}")
        icon = meta.get("icon")
        if not isinstance(icon, str) or icon not in zf.namelist() or not icon.endswith(".png"):
            raise ApkError(f"{path}: assets/template.json names no launcher icon PNG of the template")
        names = set()
        for info in zf.infolist():
            if info.filename in names:
                raise ApkError(f"{path}: entry {info.filename} appears twice")
            names.add(info.filename)
            if info.filename == SETTINGS_NAME or info.filename.startswith(RESERVED_PREFIXES):
                raise ApkError(f"{path}: the template already holds {info.filename} "
                               "(a template carries no game data, settings or signature)")
            if info.compress_type not in (STORED, DEFLATED):
                raise ApkError(f"{path}: {info.filename} uses compression {info.compress_type}")
            if info.flag_bits & 0x1:
                raise ApkError(f"{path}: {info.filename} is encrypted")
        return zf
    except BaseException:
        zf.close()
        raise


class ZipWriter:
    """Writes entries to a seekable file and the central directory at the end."""

    def __init__(self, f: BinaryIO):
        self.f = f
        self.entries: list[_Central] = []

    def _local(self, name: bytes, flags: int, method: int, time: int, date: int, crc: int,
               csize: int, usize: int, align: int, version: int) -> int:
        """Writes a local header (padded so the data starts aligned); returns its offset."""
        off = self.f.tell()
        extra = b""
        if align > 1:
            base = off + LOCAL_FIXED + len(name) + 4  # data start with an empty pad block
            pad = (-base) % align
            extra = struct.pack("<HH", PAD_EXTRA_ID, pad) + b"\0" * pad
        self.f.write(struct.pack("<IHHHHHIIIHH", LOCAL_SIG, version, flags, method, time, date,
                                 crc, csize, usize, len(name), len(extra)))
        self.f.write(name)
        self.f.write(extra)
        return off

    def _patch(self, off: int, crc: int, csize: int, usize: int) -> None:
        end = self.f.tell()
        self.f.seek(off + 14)
        self.f.write(struct.pack("<III", crc, csize, usize))
        self.f.seek(end)

    def _check32(self, what: str, n: int) -> None:
        if n >= LIMIT32:
            raise ApkError(f"{what} is {n} bytes: the APK would need Zip64, which an APK signed "
                           "with scheme v2 cannot hold")

    def copy_entry(self, src: BinaryIO, info: zipfile.ZipInfo) -> None:
        """One template entry, its compressed bytes unchanged."""
        src.seek(info.header_offset)
        hdr = src.read(LOCAL_FIXED)
        if len(hdr) != LOCAL_FIXED or struct.unpack_from("<I", hdr)[0] != LOCAL_SIG:
            raise ApkError(f"template entry {info.filename}: no local header at {info.header_offset}")
        n, m = struct.unpack_from("<HH", hdr, 26)
        name = info.orig_filename.encode("utf-8" if info.flag_bits & 0x800 else "cp437")
        # Bit 3 (sizes in a data descriptor after the data): the sizes go into the header here,
        # the descriptor is not copied.
        flags = info.flag_bits & ~0x8
        time = (info.date_time[3] << 11) | (info.date_time[4] << 5) | (info.date_time[5] // 2)
        date = ((info.date_time[0] - 1980) << 9) | (info.date_time[1] << 5) | info.date_time[2]
        version = max(20, info.extract_version)
        off = self._local(name, flags, info.compress_type, time, date, info.CRC,
                          info.compress_size, info.file_size,
                          alignment(info.filename, info.compress_type), version)
        src.seek(info.header_offset + LOCAL_FIXED + n + m)
        left = info.compress_size
        while left:
            b = src.read(min(COPY, left))
            if not b:
                raise ApkError(f"template entry {info.filename} is cut short")
            self.f.write(b)
            left -= len(b)
        self.entries.append(_Central(name, flags, info.compress_type, time, date, info.CRC,
                                     info.compress_size, info.file_size, off, version))

    def add_stream(self, name: str, method: int, src: BinaryIO, size: int,
                   progress: Progress | None = None) -> None:
        """A new entry of `size` bytes read from src (from where it stands), stored or deflated."""
        self._check32(name, size)
        nb = name.encode("ascii")
        off = self._local(nb, 0, method, DOS_TIME, DOS_DATE, 0, 0, 0, alignment(name, method), 20)
        self._check32(f"the offset of {name}", off)
        comp = zlib.compressobj(9, zlib.DEFLATED, -15) if method == DEFLATED else None
        crc = 0
        csize = 0
        left = size
        while left:
            b = src.read(min(COPY, left))
            if not b:
                raise ApkError(f"{name}: the input ended {left} bytes early")
            left -= len(b)
            crc = zlib.crc32(b, crc)
            out = comp.compress(b) if comp else b
            self.f.write(out)
            csize += len(out)
            if progress:
                progress(len(b))
        if comp:
            out = comp.flush()
            self.f.write(out)
            csize += len(out)
        self._check32(name, csize)
        self._patch(off, crc, csize, size)
        self.entries.append(_Central(nb, 0, method, DOS_TIME, DOS_DATE, crc, csize, size, off, 20))

    def add_bytes(self, name: str, method: int, data: bytes) -> None:
        import io
        self.add_stream(name, method, io.BytesIO(data), len(data))

    def finish(self) -> None:
        """The central directory and the end record (no comment)."""
        if len(self.entries) >= LIMIT16:
            raise ApkError(f"{len(self.entries)} entries: the APK would need Zip64")
        cd_off = self.f.tell()
        self._check32("the central directory's offset", cd_off)
        for e in self.entries:
            self.f.write(struct.pack("<IHHHHHHIIIHHHHHII", CENTRAL_SIG, e.version, e.version,
                                     e.flags, e.method, e.time, e.date, e.crc, e.csize, e.usize,
                                     len(e.name), 0, 0, 0, 0, 0, e.offset))
            self.f.write(e.name)
        cd_size = self.f.tell() - cd_off
        self._check32("the central directory", cd_size)
        self.f.write(struct.pack("<IHHHHIIH", EOCD_SIG, 0, 0, len(self.entries),
                                 len(self.entries), cd_size, cd_off, 0))
        self.f.truncate()


def template_icon(template: zipfile.ZipFile) -> str:
    """The path of the template's launcher icon (check_template made sure it is there)."""
    return json.loads(template.read("assets/template.json"))["icon"]


def assemble(out: BinaryIO, template: zipfile.ZipFile, template_file: BinaryIO, settings: bytes,
             elf: Path, rom: Path, romfs_offset: int, romfs_size: int,
             icon_png: bytes | None = None, progress: Progress | None = None,
             shaders: Path | None = None) -> None:
    """The unsigned APK: the template's entries (its launcher icon replaced by icon_png when
    given, STORED like aapt2's), settings, code.elf (deflated), romfs.bin (STORED, streamed from
    the dump's RomFS range), then the shader pack (shaderpack.py) when given, STORED: the app reads
    both in place."""
    w = ZipWriter(out)
    icon = template_icon(template)
    for info in template.infolist():
        if icon_png is not None and info.filename == icon:
            w.add_bytes(icon, STORED, icon_png)
        else:
            w.copy_entry(template_file, info)
    w.add_bytes(SETTINGS_NAME, DEFLATED, settings)
    with open(elf, "rb") as f:
        w.add_stream(ELF_NAME, DEFLATED, f, elf.stat().st_size)
    with open(rom, "rb") as f:
        f.seek(romfs_offset)
        w.add_stream(ROMFS_NAME, STORED, f, romfs_size, progress)
    if shaders is not None:
        with open(shaders, "rb") as f:
            w.add_stream(SHADERS_NAME, STORED, f, shaders.stat().st_size)
    w.finish()
