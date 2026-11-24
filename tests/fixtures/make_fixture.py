#!/usr/bin/env python3
"""Generate a synthetic NCSD/NCCH/ExeFS/RomFS fixture for romtool tests.

No game data is involved: every byte here is invented. It exists so `romtool`
can be tested in CI without the user's ROM, and so the parser contract stays
pinned by a fixture rather than by whatever one cart dump happens to contain.
"""
import argparse
import hashlib
import struct
import sys

UNIT = 0x200


def pad(b):
    return b + b"\0" * (-len(b) % UNIT)


def arm_like_code(blocks=128):
    """Synthetic ARM-looking .code: our own hand-written words, not game data.

    Exists as the *positive control* for `romtool payload`: if the ARM-sanity
    metric were always-fail it would prove nothing on a real dump, so a fixture
    has to make it say PASS too.
    """
    words = [
        0xE92D4FF0,  # push {r4-r11, lr}
        0xE1A00000,  # mov  r0, r0
        0xE24DD010,  # sub  sp, sp, #0x10
        0xE59D0004,  # ldr  r0, [sp, #4]
        0xE2800001,  # add  r0, r0, #1
        0xE58D0004,  # str  r0, [sp, #4]
        0xEB000000,  # bl   .+8
        0xEAFFFFFE,  # b    .
        0xE8BD8FF0,  # pop  {r4-r11, pc}
    ]
    return b"".join(struct.pack("<I", w) for _ in range(blocks) for w in words)


def noise_code(n):
    """Deterministic filler: a payload that is not code and not a known codec."""
    out = bytearray()
    x = 0x12345678
    for _ in range(n):
        x = (1103515245 * x + 12345) & 0xFFFFFFFF
        out.append((x >> 16) & 0xFF)
    return bytes(out)


def build(tamper_exheader=False, tamper_exefs=False, tamper_superblock=False,
          tamper_code_hash=False, code_kind="arm"):
    # --- ExeFS: a fake ".code" plus banner and logo --------------------------
    code = arm_like_code() if code_kind == "arm" else noise_code(0x1200)
    files = [
        (".code", code),
        ("banner", b"B" * 0x40),
        ("logo", b"L" * 0x20),
    ]
    header = bytearray(0x200)
    blob = b""
    for i, (name, data) in enumerate(files):
        header[i * 16:i * 16 + 8] = name.encode().ljust(8, b"\0")
        struct.pack_into("<II", header, i * 16 + 8, len(blob), len(data))
        # GBATEK's ExeFS page: "File hashes are stored in reverse order, i.e. the
        # hash at offset 0x1E0 corresponds to the first ExeFS section."
        digest = hashlib.sha256(data).digest()
        if tamper_code_hash and name == ".code":
            digest = bytes(32)
        header[0x200 - 32 * (i + 1):0x200 - 32 * i] = digest
        blob += data.ljust(0x40, b"\0")
    exefs = bytes(header) + blob
    exefs = exefs.ljust(-(-len(exefs) // UNIT) * UNIT, b"\0")

    # --- RomFS: IVFC header plus a name inventory the scanner can find ------
    inv = b""
    for n in ["actor", "scene", "sound", "map", "zelda_ahg.zar", "CmbVShader.shbin"]:
        enc = n.encode("utf-16-le")
        inv += struct.pack("<I", len(enc)) + enc
    romfs = bytearray(0x1000)
    romfs[0:4] = b"IVFC"
    struct.pack_into("<I", romfs, 0x04, 0x00010000)
    struct.pack_into("<I", romfs, 0x08, 0x100)
    romfs += inv
    romfs = romfs.ljust(-(-len(romfs) // UNIT) * UNIT, b"\0")

    # --- ExHeader: 0x400 bytes whose sha256 goes into the NCCH header -------
    # Code Set Info: three {address, page count, size} segment triples, chained
    # so page_align(addr[i] + size[i]) == addr[i+1] as on the real dump.
    exheader = bytearray(0x400)
    exheader[0:8] = b"CtrApp\0\0"
    struct.pack_into("<Q", exheader, 0x200, 0x0004000000035300)
    addr = 0x00100000
    for i, (base, size) in enumerate(((0x010, len(code)), (0x020, 0), (0x030, 0))):
        struct.pack_into("<III", exheader, base, addr, -(-size // 0x1000), size)
        addr = (addr + size + 0xFFF) & ~0xFFF
    struct.pack_into("<I", exheader, 0x03C, 0x1000)          # bss
    exh_hash = hashlib.sha256(bytes(exheader)).digest()
    if tamper_exheader:
        exh_hash = bytes(32)

    # --- NCCH: header(0x200) + exheader(0x400) + plain(0x200) = 0x800 -------
    exefs_units = len(exefs) // UNIT
    exefs_off = 6                      # 0xC00, leaves room for header+exheader
    romfs_off = exefs_off + exefs_units
    romfs_units = len(romfs) // UNIT

    ncch = bytearray(0x200)
    ncch[0x100:0x104] = b"NCCH"   # 0x100-byte signature precedes the magic
    struct.pack_into("<I", ncch, 0x104, romfs_off + romfs_units)
    struct.pack_into("<Q", ncch, 0x108, 0x0003503000040000)
    struct.pack_into("<I", ncch, 0x110, 0x00020001)
    struct.pack_into("<Q", ncch, 0x114, 0x0004000000035300)
    ncch[0x150:0x160] = b"CTR-P-AQEE".ljust(16, b"\0")
    ncch[0x160:0x180] = exh_hash
    struct.pack_into("<I", ncch, 0x180, 0x400)     # exheader size
    struct.pack_into("<I", ncch, 0x190, 5)         # plain offset (units)
    struct.pack_into("<I", ncch, 0x194, 1)         # plain size
    struct.pack_into("<I", ncch, 0x1A0, exefs_off if not tamper_exefs else 0x7FFFFF)
    struct.pack_into("<I", ncch, 0x1A4, exefs_units)
    struct.pack_into("<I", ncch, 0x1A8, 1)
    struct.pack_into("<I", ncch, 0x1B0, romfs_off)
    struct.pack_into("<I", ncch, 0x1B4, romfs_units)
    struct.pack_into("<I", ncch, 0x1B8, 1)
    # Superblock hashes cover the first 0x200 bytes of each region (verified
    # against the dump), so they authenticate the entry table .code is read
    # through. --tamper-superblock breaks that on purpose.
    sb = bytes(32) if tamper_superblock else hashlib.sha256(exefs[:0x200]).digest()
    ncch[0x1C0:0x1E0] = sb
    ncch[0x1E0:0x200] = hashlib.sha256(romfs[:0x200]).digest()

    image = bytes(ncch) + bytes(exheader) + b"\0" * 0x200      # -> 0x800
    image = image.ljust(exefs_off * UNIT, b"\0")               # -> 0xC00
    image += exefs + romfs
    image = image.ljust(-(-len(image) // UNIT) * UNIT, b"\0")

    # --- NCSD ---------------------------------------------------------------
    head = bytearray(0x200)
    head[0x100:0x104] = b"NCSD"
    struct.pack_into("<I", head, 0x104, (0x4000 + len(image)) // UNIT)
    struct.pack_into("<Q", head, 0x108, 0x0003503000040000)
    struct.pack_into("<I", head, 0x120, 0x20)                  # partition 0 @0x4000
    struct.pack_into("<I", head, 0x124, len(image) // UNIT)
    out = bytes(head) + b"\0" * (0x4000 - 0x200) + image
    return out.ljust(-(-len(out) // UNIT) * UNIT, b"\0")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--tamper-exheader", action="store_true")
    ap.add_argument("--tamper-exefs", action="store_true")
    ap.add_argument("--tamper-superblock", action="store_true")
    ap.add_argument("--tamper-code-hash", action="store_true")
    ap.add_argument("--code-noise", action="store_true",
                    help="write a .code that is not ARM code (payload gate FAIL)")
    a = ap.parse_args()
    data = build(a.tamper_exheader, a.tamper_exefs, a.tamper_superblock,
                 a.tamper_code_hash, "noise" if a.code_noise else "arm")
    with open(a.out, "wb") as f:
        f.write(data)
    print(f"wrote {a.out} ({len(data)} B)")


if __name__ == "__main__":
    sys.exit(main())
