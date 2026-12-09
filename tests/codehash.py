#!/usr/bin/env python3
"""Print the ExeFS header's SHA-256 of .code of each card image given (lowercase hex, one per
line): the identifier romtool check / rom.py's check_header know a build by. The synthetic
fixtures' tests export it as OKARINA_TEST_BUILD_SHA256 (tests/lib.sh, fixture_builds)."""
import struct
import sys

for path in sys.argv[1:]:
    with open(path, "rb") as f:
        f.seek(0x120)
        ncch = struct.unpack("<I", f.read(4))[0] * 0x200
        f.seek(ncch + 0x1A0)
        f.seek(ncch + struct.unpack("<I", f.read(4))[0] * 0x200)
        h = f.read(0x200)
    for i in range(10):
        if h[i * 16:i * 16 + 8] == b".code\0\0\0":
            print(h[0x200 - 32 * (i + 1):0x200 - 32 * i].hex())
            break
