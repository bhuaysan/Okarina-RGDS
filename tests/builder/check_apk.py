#!/usr/bin/env python3
"""Checks a built APK against its inputs, independently of the builder's code (only the zip
format, APPNOTE, and the signing block's outer layout from docs/reference/APK Signature Scheme v2 -
source.android.com.html; apksigner is the judge of the signature itself).

Usage: check_apk.py <apk> <template.apk> <rom> <romfs offset> <romfs size> <code.elf>
                    <expected settings, k=v,...> [--cert-out FILE] [--icon rom|placeholder]
                    [--shaders DIR]
--icon rom: the launcher icon is a 48x48 PNG of make_fixture.py's synthetic pattern (icon_pixel);
placeholder (default): the template's icon entry, unchanged.
--shaders DIR: the APK ends with a shader pack (app/jni/shader_pack.h) of exactly DIR's files.
Prints one "ok:" line per check and "APK CHECK: PASS", or the first "FAIL:" and exits 1.
"""
import json
import struct
import sys
import zipfile
import zlib
from pathlib import Path


def fail(msg: str) -> None:
    print(f"FAIL: {msg}")
    sys.exit(1)


def u32(b: bytes, o: int) -> int:
    return struct.unpack_from("<I", b, o)[0]


def icon_pixel(x, y):  # tests/fixtures/make_fixture.py's pattern, 5/6/5 bits
    return (x * 31 // 47, y * 63 // 47, (x ^ y) & 31)


def check_icon(data: bytes, method: int) -> None:
    """A PNG (PNG specification: chunks of length, type, data, CRC) of 48x48 RGB 8-bit whose
    pixels are the pattern, each 5/6-bit channel widened by repeating its top bits."""
    if method != 0:
        fail("the icon is not STORED")
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        fail("the icon is not a PNG")
    pos, chunks = 8, {}
    while pos < len(data):
        n = struct.unpack_from(">I", data, pos)[0]
        kind, body = data[pos + 4:pos + 8], data[pos + 8:pos + 8 + n]
        if zlib.crc32(kind + body) != struct.unpack_from(">I", data, pos + 8 + n)[0]:
            fail(f"the icon's {kind} chunk has a bad CRC")
        chunks[kind] = chunks.get(kind, b"") + body
        pos += 12 + n
    w, h, depth, ctype = struct.unpack(">IIBB", chunks[b"IHDR"][:10])
    if (w, h, depth, ctype) != (48, 48, 8, 2) or b"IEND" not in chunks:
        fail(f"the icon is {w}x{h} depth {depth} type {ctype}")
    raw = zlib.decompress(chunks[b"IDAT"])
    for y in range(48):
        row = raw[y * 145:(y + 1) * 145]
        if row[0] != 0:
            fail("the icon uses a PNG filter this check does not read")
        for x in range(48):
            r, g, b = icon_pixel(x, y)
            want = ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))
            if tuple(row[1 + 3 * x:4 + 3 * x]) != want:
                fail(f"icon pixel ({x},{y}) is {tuple(row[1 + 3 * x:4 + 3 * x])}, want {want}")
    print("ok:   the launcher icon is the dump's: a STORED 48x48 PNG, every pixel the pattern")


def main() -> int:
    apk, tpl, rom, off, size, elf, want = sys.argv[1:8]
    cert_out = sys.argv[sys.argv.index("--cert-out") + 1] if "--cert-out" in sys.argv else None
    icon_mode = sys.argv[sys.argv.index("--icon") + 1] if "--icon" in sys.argv else "placeholder"
    icon = json.loads(zipfile.ZipFile(tpl).read("assets/template.json"))["icon"]
    off, size = int(off, 0), int(size, 0)
    data = Path(apk).read_bytes()
    z = zipfile.ZipFile(apk)
    if z.testzip() is not None:
        fail(f"CRC mismatch in {z.testzip()}")
    names = [i.filename for i in z.infolist()]
    t = zipfile.ZipFile(tpl)
    tnames = [i.filename for i in t.infolist()]
    want_names = tnames + ["assets/settings.properties", "assets/game/code.elf", "assets/game/romfs.bin"]
    shaders = sys.argv[sys.argv.index("--shaders") + 1] if "--shaders" in sys.argv else None
    if shaders:
        want_names.append("assets/game/shader-cache.pack")
    if names != want_names:
        fail(f"entries {names}, want {want_names}")
    for i in t.infolist():
        if icon_mode == "rom" and i.filename == icon:
            continue
        o = z.getinfo(i.filename)
        if (o.compress_type, o.CRC, o.compress_size, o.file_size) != (i.compress_type, i.CRC, i.compress_size, i.file_size) \
                or z.read(i.filename) != t.read(i.filename):
            fail(f"template entry {i.filename} changed")
    print(f"ok:   the template's {len(tnames)} entries are copied unchanged (method, CRC, sizes, bytes)"
          + (", but the icon" if icon_mode == "rom" else ", the placeholder icon included"))
    if icon_mode == "rom":
        check_icon(z.read(icon), z.getinfo(icon).compress_type)
    # Data offsets from the local headers.
    def data_off(info: zipfile.ZipInfo) -> int:
        h = info.header_offset
        if u32(data, h) != 0x04034B50:
            fail(f"{info.filename}: no local header")
        n, m = struct.unpack_from("<HH", data, h + 26)
        return h + 30 + n + m
    # Each local header agrees with its central entry (Android's zip reader refuses a mismatch
    # when bit 3 is clear; Python's zipfile, apksigner and zipalign do not compare them).
    cd = u32(data, len(data) - 22 + 16)
    for i in z.infolist():
        (sig, ver, flags, method, tm, dt, crc, csize, usize, n, m) = struct.unpack_from(
            "<IHHHHHIIIHH", data, i.header_offset)
        (csig, _, cver, cflags, cmethod, ctm, cdt, ccrc, ccsize, cusize, cn) = struct.unpack_from(
            "<IHHHHHHIIIH", data, cd)
        name = data[i.header_offset + 30:i.header_offset + 30 + n]
        cname = data[cd + 46:cd + 46 + cn]
        if sig != 0x04034B50 or csig != 0x02014B50:
            fail(f"{i.filename}: header signatures {sig:#x}/{csig:#x}")
        if (ver, flags, method, tm, dt, crc, csize, usize, name) != (cver, cflags, cmethod, ctm, cdt, ccrc, ccsize, cusize, cname):
            fail(f"{i.filename}: local header {(ver, flags, method, tm, dt, crc, csize, usize, name)} "
                 f"!= central {(cver, cflags, cmethod, ctm, cdt, ccrc, ccsize, cusize, cname)}")
        if flags & 0x8:
            fail(f"{i.filename}: bit 3 (data descriptor) set")
        extra_len, comment_len = struct.unpack_from("<HH", data, cd + 30)
        cd += 46 + cn + extra_len + comment_len
    print("ok:   every local header equals its central entry (version, flags, method, time, CRC, sizes, name)")
    for i in z.infolist():
        if i.compress_type == 0:
            a = 4096 if i.filename.endswith(".so") else 4
            if data_off(i) % a:
                fail(f"{i.filename} STORED at {data_off(i):#x}, not {a}-aligned")
    print("ok:   every STORED entry 4-byte aligned, .so 4096")
    r = z.getinfo("assets/game/romfs.bin")
    if r.compress_type != 0:
        fail("romfs.bin is not STORED")
    with open(rom, "rb") as f:
        f.seek(off)
        romfs = f.read(size)
    d0 = data_off(r)
    if r.file_size != size or data[d0:d0 + size] != romfs:
        fail("romfs.bin's bytes in place are not the dump's RomFS range")
    print(f"ok:   romfs.bin STORED, its {size} bytes in place at {d0:#x} equal the dump's RomFS")
    if shaders:
        s = z.getinfo("assets/game/shader-cache.pack")
        p = data[data_off(s):data_off(s) + s.file_size]
        n = u32(p, 8)
        if s.compress_type != 0 or p[:8] != b"OKSHPAK1" or u32(p, 12) != 0:
            fail("the shader pack is not STORED or has another head")
        recs = [struct.unpack_from("<QII", p, 16 + 16 * i) for i in range(n)]
        got = {f"{k:016x}.bin": p[o:o + m] for k, o, m in recs}
        if recs != sorted(recs) or got != {f.name: f.read_bytes() for f in Path(shaders).glob("*.bin")}:
            fail(f"the shader pack's files {sorted(got)} are not {shaders}'s, sorted by key")
        print(f"ok:   the shader pack STORED in place, its {n} files equal the cache's")
    e = z.getinfo("assets/game/code.elf")
    if e.compress_type != 8 or z.read(e.filename) != Path(elf).read_bytes():
        fail("code.elf is not deflated or not romtool's code.elf")
    print("ok:   code.elf deflated and equal to romtool elf's")
    props = z.read("assets/settings.properties").decode("ascii")
    got = [ln for ln in props.splitlines() if ln and not ln.startswith("#")]
    exp = want.split(",")
    if got != exp:
        fail(f"settings.properties {got}, want {exp}")
    print(f"ok:   settings.properties: {' '.join(got)}")
    # The signing block right before the central directory, its two sizes equal, the v2 pair.
    eocd = len(data) - 22
    if u32(data, eocd) != 0x06054B50:
        fail("no end record at the end")
    cd_off = u32(data, eocd + 16)
    if data[cd_off - 16:cd_off] != b"APK Sig Block 42":
        fail("no signing block before the central directory")
    size2 = struct.unpack_from("<Q", data, cd_off - 24)[0]
    start = cd_off - size2 - 8
    if struct.unpack_from("<Q", data, start)[0] != size2:
        fail("the signing block's two sizes differ")
    pid = u32(data, start + 16)
    if pid != 0x7109871A:
        fail(f"first pair id {pid:#x}")
    if start != max(data_off(i) + i.compress_size for i in z.infolist()):
        fail("the signing block does not follow the last entry")
    print("ok:   the signing block (v2 pair) sits between the entries and the central directory")
    if cert_out:
        # signers > signer > signed data > digests, certificates > first certificate
        p = start + 20 + 4 + 4 + 4
        sd = p + 4
        dl = u32(data, sd)
        cl = u32(data, sd + 4 + dl)
        first = sd + 4 + dl + 4
        Path(cert_out).write_bytes(data[first + 4:first + 4 + u32(data, first)])
    print("APK CHECK: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
