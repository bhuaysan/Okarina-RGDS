#!/usr/bin/env python3
"""The builder's inputs, all synthetic (no ROM data): card images made from tests/fixtures'
good.cci, and template APKs.

Usage: make_fixtures.py <good.cci with --icon> <outdir> <romfs range> <good.cci without icon>
Writes into outdir:
  aqee.cci       good.cci with the product code CTR-P-AQEE and title version 16 (Rev 1): accepted
  aqee-noicon.cci  the same from the image without an ExeFS icon: accepted, the placeholder stays
  foreign.cci    the same with another product code
  otherbuild.cci CTR-P-AQEE with a .code that is none of the known builds: refused as a revision
  tv0.cci        aqee.cci with title version 0 and card info 0xFFFFFFFF (a converted .3ds): accepted
  aqep.cci, aqej.cci  the EUR and JPN product codes at title version 16: accepted
  aqej-tv0.cci   the JPN product code with a zeroed card info: accepted
  aqep-otherbuild.cci  CTR-P-AQEP with an unknown .code: refused as a revision
  aqec.cci       CTR-P-AQEC (a code beside the three): refused as another title
  encrypted.cci  aqee.cci with its extended header scrambled, as a dump that was never decrypted
  badmerkle.cci  aqee.cci with one RomFS byte changed: romtool verif refuses it
  template.apk   a template of format 2: deflated entries, a STORED 1.5 MiB .so (page-aligned in
                 the output; makes section 1 of the signature span more than one 1 MiB chunk), a
                 STORED placeholder launcher icon named by template.json
  template-v2.apk, template-game.apk, template-pkg.apk, template-noicon.apk  templates the
                 builder must refuse
The NCCH and NCSD fields are those of builder/oot3d_builder/rom.py (docs/reference/NCSD,
NCCH - 3dbrew.html).
"""
import hashlib
import json
import random
import struct
import sys
import zipfile
from pathlib import Path


def patch(data: bytearray, product: bytes, title_version: int) -> bytearray:
    d = bytearray(data)
    ncch = struct.unpack_from("<I", d, 0x120)[0] * 0x200
    d[ncch + 0x150:ncch + 0x160] = product.ljust(0x10, b"\0")
    struct.pack_into("<H", d, 0x310, title_version)
    return d


def other_build(data: bytearray) -> bytearray:
    """A .code that is none of the known builds: the hash its ExeFS header holds is changed (so
    romtool verif would refuse it too, but check_header looks first)."""
    d = bytearray(data)
    ncch = struct.unpack_from("<I", d, 0x120)[0] * 0x200
    exefs = ncch + struct.unpack_from("<I", d, ncch + 0x1A0)[0] * 0x200
    assert d[exefs:exefs + 8] == b".code\0\0\0"
    d[exefs + 0x1E0] ^= 0xFF  # entry 0 (.code): its hash is the last 32 bytes of the header
    return d


def card_info_zeroed(data: bytearray) -> bytearray:
    """What a .3ds converted from an eShop title carries: title version 0, card info 0xFFFFFFFF."""
    d = bytearray(data)
    struct.pack_into("<I", d, 0x200, 0xFFFFFFFF)
    return d


ICON = "res/mipmap-mdpi-v4/ic_launcher.png"


def template(path: Path, meta: dict, extra: dict | None = None) -> None:
    rnd = random.Random(221)
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("AndroidManifest.xml", b"\x03\x00\x08\x00synthetic manifest" * 8, zipfile.ZIP_DEFLATED)
        z.writestr("classes.dex", b"dex\n035\0" + bytes(rnd.randrange(256) for _ in range(5000)),
                   zipfile.ZIP_DEFLATED)
        z.writestr("lib/arm64-v8a/libsynthetic.so",
                   bytes(rnd.randrange(256) for _ in range(3 << 19)), zipfile.ZIP_STORED)
        z.writestr("res/raw/odd.bin", b"stored, odd size", zipfile.ZIP_STORED)
        z.writestr(ICON, b"\x89PNG\r\n\x1a\nplaceholder of the synthetic template", zipfile.ZIP_STORED)
        z.writestr("assets/template.json", json.dumps(meta) + "\n", zipfile.ZIP_DEFLATED)
        for name, data in (extra or {}).items():
            z.writestr(name, data)


def main() -> int:
    good, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    base = bytearray(good.read_bytes())
    aqee = patch(base, b"CTR-P-AQEE", 16)
    (out / "aqee.cci").write_bytes(aqee)
    (out / "aqee-noicon.cci").write_bytes(patch(bytearray(Path(sys.argv[4]).read_bytes()), b"CTR-P-AQEE", 16))
    (out / "foreign.cci").write_bytes(patch(base, b"CTR-P-XXXE", 16))
    (out / "otherbuild.cci").write_bytes(other_build(patch(base, b"CTR-P-AQEE", 16)))
    (out / "tv0.cci").write_bytes(card_info_zeroed(patch(base, b"CTR-P-AQEE", 0)))
    (out / "aqep.cci").write_bytes(patch(base, b"CTR-P-AQEP", 16))
    (out / "aqej.cci").write_bytes(patch(base, b"CTR-P-AQEJ", 16))
    (out / "aqej-tv0.cci").write_bytes(card_info_zeroed(patch(base, b"CTR-P-AQEJ", 0)))
    (out / "aqep-otherbuild.cci").write_bytes(other_build(patch(base, b"CTR-P-AQEP", 16)))
    (out / "aqec.cci").write_bytes(patch(base, b"CTR-P-AQEC", 16))
    enc = bytearray(aqee)
    ncch = struct.unpack_from("<I", enc, 0x120)[0] * 0x200
    stream = b"".join(hashlib.sha256(b"ctr" + struct.pack("<I", i)).digest() for i in range(0x400 // 32))
    for i in range(0x400):
        enc[ncch + 0x200 + i] ^= stream[i]
    (out / "encrypted.cci").write_bytes(enc)
    # The RomFS's last byte (romtool romfs-range of good.cci gives its range; the test passes it).
    off, size = (int(x, 16) for x in sys.argv[3].split(":")[-2:])
    bad = bytearray(aqee)
    bad[off + size - 1] ^= 0xFF
    (out / "badmerkle.cci").write_bytes(bad)
    ok = {"template": 3, "package": "dev.okarina.game", "versionCode": 1, "icon": ICON}
    template(out / "template.apk", ok)
    template(out / "template-v2.apk", dict(ok, template=2))
    template(out / "template-noicon.apk", dict(ok, icon="res/none.png"))
    template(out / "template-pkg.apk", dict(ok, package="dev.okarina.app"))
    template(out / "template-game.apk", ok, {"assets/game/romfs.bin": b"x"})
    return 0


if __name__ == "__main__":
    sys.exit(main())
