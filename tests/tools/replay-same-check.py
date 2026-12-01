#!/usr/bin/env python3
"""ROADMAP item 119 (D38): tools/replay-same.sh on synthetic recordings (tests/pica/make-capture.py)
and a build changed on purpose. The changed build is a wrapper around the real pica-replay that
rewrites one frame's bottom screen: `frames ... digest` prints the crc32 of the changed pixels and
`replay <dir> <k> top bottom` writes them (REPLAY_SAME_MUT = <kind>).
Usage: python3 tests/tools/replay-same-check.py <scratch dir> (last line: REPLAY SAME CHECK: PASS <n> cases)
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib

W = os.path.abspath(sys.argv[1])
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.environ.get("BUILD", "build")
REAL = os.path.join(ROOT, BUILD, "pica-replay")
SCRIPT = os.path.join(ROOT, "tools", "replay-same.sh")

MUTANT = r'''#!/usr/bin/env python3
# a pica-replay changed on purpose: REPLAY_SAME_MUT = pixel3 (one channel of one pixel + 3) |
# pixel40 (the same + 40) | block8 (an 8x8 block, every channel + 8) | drop (frame 3 not shown)
import os, re, struct, subprocess, sys, tempfile, zlib
REAL, MUT, FRAME = os.environ["MUT_REAL"], os.environ.get("REPLAY_SAME_MUT", ""), 3

def mutate(path):
    data = open(path, "rb").read()
    at, idat, w, h = 8, b"", 0, 0
    while at < len(data):
        size, kind = struct.unpack(">I4s", data[at:at + 8])
        if kind == b"IHDR":
            w, h = struct.unpack(">II", data[at + 8:at + 16])
        elif kind == b"IDAT":
            idat += data[at + 8:at + 8 + size]
        at += 12 + size
    raw = bytearray(zlib.decompress(idat))
    stride = 1 + 4 * w
    def bump(x, y, c, d):
        i = y * stride + 1 + 4 * x + c
        raw[i] = raw[i] + d if raw[i] + d <= 255 else raw[i] - d
    if MUT in ("pixel3", "pixel40"):
        bump(5, 5, 0, 3 if MUT == "pixel3" else 40)
    elif MUT == "block8":
        for y in range(16, 24):
            for x in range(16, 24):
                for c in range(4):
                    bump(x, y, c, 8)
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                           chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b""))
    return bytes(b"".join(raw[y * stride + 1:(y + 1) * stride] for y in range(h)))

a = sys.argv[1:]
if a[0] == "frames" and MUT:
    out = subprocess.run([REAL] + a, capture_output=True, text=True)
    lines = []
    for line in out.stdout.splitlines():
        m = re.fullmatch(r"frame (\d+) top (\w+) bottom (\w+)", line)
        if m and int(m.group(1)) == FRAME:
            if MUT == "drop":
                continue
            with tempfile.TemporaryDirectory() as t:
                subprocess.run([REAL, "replay", a[1], str(FRAME), t + "/t.png", t + "/b.png"], capture_output=True)
                line = "frame %d top %s bottom %08X" % (FRAME, m.group(2), zlib.crc32(mutate(t + "/b.png")))
        lines.append(line)
    print("\n".join(lines))
    sys.exit(out.returncode)
r = subprocess.run([REAL] + a)
if a[0] == "replay" and len(a) == 5 and int(a[2]) == FRAME and MUT and MUT != "drop" and r.returncode == 0:
    mutate(a[4])
sys.exit(r.returncode)
'''

n = bad = 0


def check(label, ok, detail=""):
    global n, bad
    n += 1
    if not ok:
        bad += 1
        print("FAIL: %s %s" % (label, detail))


def run(cap, ref=None, mut="", cur=REAL, refbin=None, env_extra=None):
    env = dict(os.environ, MUT_REAL=REAL, REPLAY_SAME_CUR=cur, REPLAY_SAME_MUT=mut)
    if refbin is not None:
        env["REPLAY_SAME_REF_BIN"] = refbin
    env.update(env_extra or {})
    r = subprocess.run(["sh", SCRIPT, cap, ref or "main"], capture_output=True, text=True, env=env)
    return r.returncode, (r.stdout.strip().splitlines() or [""])[-1]


shutil.rmtree(W, ignore_errors=True)
os.makedirs(W)
mutant = os.path.join(W, "pica-replay-mutant")
open(mutant, "w").write(MUTANT)
os.chmod(mutant, 0o755)


def capture(kind):
    d = os.path.join(W, "rec-" + kind)
    subprocess.run([sys.executable, os.path.join(ROOT, "tests/pica/make-capture.py"), d, kind],
                   check=True, capture_output=True)
    return d


tri = capture("triangle")

# 1. The same build against itself: SAME, exit 0.
rc, last = run(tri, refbin=REAL)
check("same build", rc == 0 and last == "picture: SAME 4 frames", (rc, last))
# 2. A wrapper that changes nothing is SAME as well (the wrapper itself is not a difference).
rc, last = run(tri, refbin=mutant, mut="")
check("unchanged wrapper", rc == 0 and last == "picture: SAME 4 frames", (rc, last))

# 3. One channel of one pixel by 3: EQUIVALENT, exit 1, the numbers named.
rc, last = run(tri, refbin=mutant, mut="pixel3")
check("pixel 3", rc == 1 and re.fullmatch(
    r"picture: EQUIVALENT 1 of 4 frames differ, max 3, block 0\.01 \(threshold max 8, block 2\.0\)", last), (rc, last))
# 4. One channel of one pixel by 40: over the max, DIFFERENT, exit 2, frame 3 listed.
rc, last = run(tri, refbin=mutant, mut="pixel40")
check("pixel 40", rc == 2 and last.startswith("picture: DIFFERENT 1 of 4 frames differ, max 40,") and
      "above it: 3;" in last and "frame 3 max 40" in last, (rc, last))
# 5. An 8x8 block by 8 in every channel: the channel max passes (8), the block mean (8.0) does not.
rc, last = run(tri, refbin=mutant, mut="block8")
check("block 8", rc == 2 and "max 8, block 8.00 (threshold max 8, block 2.0), above it: 3;" in last, (rc, last))

# 6. Errors, each exit 3 and never SAME.
rc, last = run(os.path.join(W, "nowhere"), refbin=REAL)
check("missing capture", rc == 3 and last.startswith("picture: ERROR no capture.bin and index.bin in "), (rc, last))
rc, last = run(tri, refbin=mutant, mut="drop")
check("frame count", rc == 3 and last.startswith("picture: ERROR the builds show frames [3] and []"), (rc, last))
rc, last = run(capture("draw"), refbin=REAL)  # stops at frame 2: not a recording both builds finish
check("stop", rc == 3 and "last line [pica: STOP COLOR_OPERATION (0x100) frame 2]" in last, (rc, last))
rc, last = run(tri, ref="no-such-ref-xyz")
check("unknown ref", rc == 3 and last == "picture: ERROR unknown git ref no-such-ref-xyz", (rc, last))
rc, last = run(tri, refbin=os.path.join(W, "no-binary"))
check("missing ref binary", rc == 3 and last.startswith("picture: ERROR no pica-replay at "), (rc, last))
rc, last = run(tri, refbin=REAL, cur=os.path.join(W, "no-binary"))
check("missing current binary", rc == 3 and last.startswith("picture: ERROR the current build has no pica-replay"), (rc, last))
rc, last = run(tri, refbin=REAL, env_extra={"REPLAY_SAME_CUR": os.path.join(W, "pica-replay-mutant"), "MUT_REAL": "/nonexistent"})
check("broken binary", rc == 3 and last.startswith("picture: ERROR "), (rc, last))

print("REPLAY SAME CHECK: %s %d cases" % ("FAIL" if bad else "PASS", n))
sys.exit(1 if bad else 0)
