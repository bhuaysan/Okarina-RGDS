#!/usr/bin/env python3
"""ROADMAP item 119 (D38): the picture check of tools/replay-same.sh (read its header for the
rules). Usage: replay-same.py <capture-dir> <current pica-replay> <ref pica-replay>

Digests come from `pica-replay frames <dir> 0 <n-1> digest` of both builds. Of the frames whose
digests differ, the two builds' PNGs (`pica-replay replay <dir> <k> top.png bottom.png`) are
compared: the largest channel difference and the worst 8x8 block's mean absolute difference.
A replay per differing frame runs from frame 0, so after MAX_ABOVE frames above the threshold the
check stops and says so.
"""
import os
import re
import struct
import subprocess
import sys
import tempfile
import zlib

EQUIVALENT_MAX = 8      # largest per-channel difference an equivalent picture may have
EQUIVALENT_BLOCK = 2.0  # largest mean absolute difference over an 8x8 block (64 px x 4 channels)
MAX_ABOVE = 8           # frames above the threshold after which the check stops
TIMEOUT = 1800


def error(what):
    print("picture: ERROR " + what)
    sys.exit(3)


def run(binary, *args):
    try:
        r = subprocess.run([binary, *args], capture_output=True, text=True, timeout=TIMEOUT)
    except (OSError, subprocess.TimeoutExpired) as e:
        error("%s: %s" % (binary, e))
    return r.returncode, r.stdout


def digests(binary, cap, n):
    rc, out = run(binary, "frames", cap, "0", str(n - 1), "digest")
    lines = out.splitlines()
    last = lines[-1] if lines else ""
    if rc != 0 or last != "pica: END after %d frames" % n:
        error("%s: exit %d, last line [%s], want [pica: END after %d frames]" % (binary, rc, last, n))
    d = {}
    for line in lines:
        m = re.fullmatch(r"frame (\d+) top ([0-9A-F]{8}) bottom ([0-9A-F]{8})", line)
        if m:
            d[int(m.group(1))] = (m.group(2), m.group(3))
    return d


def read_png(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        error("%s is not a PNG" % path)
    at, idat, w, h = 8, b"", 0, 0
    while at < len(data):
        size, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + size]
        if kind == b"IHDR":
            w, h, depth, colour = struct.unpack(">IIBB", body[:10])
            if depth != 8 or colour != 6:
                error("%s is not 8-bit RGBA" % path)
        elif kind == b"IDAT":
            idat += body
        at += 12 + size
    raw = zlib.decompress(idat)
    stride = 1 + 4 * w
    rows = []
    for y in range(h):
        if raw[y * stride] != 0:
            error("%s: a row with a PNG filter" % path)
        rows.append(raw[y * stride + 1:(y + 1) * stride])
    return w, h, rows


def compare_pngs(a, b):
    """(largest channel difference, worst 8x8 block mean) of two PNGs."""
    wa, ha, ra = read_png(a)
    wb, hb, rb = read_png(b)
    if (wa, ha) != (wb, hb):
        error("the screens' sizes differ: %dx%d vs %dx%d" % (wa, ha, wb, hb))
    biggest = 0
    blocks = {}
    for y in range(ha):
        if ra[y] == rb[y]:
            continue
        for x in range(wa):
            p, q = ra[y][4 * x:4 * x + 4], rb[y][4 * x:4 * x + 4]
            if p == q:
                continue
            ds = [abs(p[i] - q[i]) for i in range(4)]
            biggest = max(biggest, max(ds))
            k = (x // 8, y // 8)
            blocks[k] = blocks.get(k, 0) + sum(ds)
    return biggest, max(blocks.values(), default=0) / 256.0


def frame_difference(cap, cur, ref, k, tmp):
    worst = (0, 0.0)
    shots = []
    for name, binary in (("cur", cur), ("ref", ref)):
        t, b = os.path.join(tmp, name + "-top.png"), os.path.join(tmp, name + "-bottom.png")
        for p in (t, b):
            if os.path.exists(p):
                os.remove(p)
        rc, out = run(binary, "replay", cap, str(k), t, b)
        if rc != 0 or not (os.path.exists(t) and os.path.exists(b)):
            error("%s: replay to frame %d: exit %d, last line [%s]" %
                  (binary, k, rc, (out.splitlines() or [""])[-1]))
        shots.append((t, b))
    for i in range(2):
        d, m = compare_pngs(shots[0][i], shots[1][i])
        worst = (max(worst[0], d), max(worst[1], m))
    return worst


def main():
    cap, cur, ref = sys.argv[1:4]
    try:
        size = os.path.getsize(os.path.join(cap, "index.bin"))
    except OSError as e:
        error(str(e))
    n = size // 16 - 1
    if size % 16 or n < 1:
        error("index.bin of %d bytes holds no whole frames" % size)
    dc, dr = digests(cur, cap, n), digests(ref, cap, n)
    if sorted(dc) != sorted(dr):
        error("the builds show frames %s and %s" % (sorted(dc)[:6], sorted(dr)[:6]))
    if not dc:
        error("no frame of the recording has both screens loaded: nothing to compare")
    differ = [k for k in sorted(dc) if dc[k] != dr[k]]
    if not differ:
        print("picture: SAME %d frames" % n)
        sys.exit(0)
    rows, above = [], []
    with tempfile.TemporaryDirectory(prefix="replay-same.") as tmp:
        for k in differ:
            d, m = frame_difference(cap, cur, ref, k, tmp)
            rows.append((k, d, m))
            if d > EQUIVALENT_MAX or m > EQUIVALENT_BLOCK:
                above.append(k)
                if len(above) >= MAX_ABOVE:
                    break
    rest = "" if len(rows) == len(differ) else ", checked %d of them" % len(rows)
    head = "%d of %d frames differ%s, max %d, block %.2f (threshold max %d, block %.1f)" % (
        len(differ), n, rest, max(r[1] for r in rows), max(r[2] for r in rows),
        EQUIVALENT_MAX, EQUIVALENT_BLOCK)
    if not above:
        print("picture: EQUIVALENT " + head)
        sys.exit(1)
    worst = sorted((r for r in rows if r[0] in above), key=lambda r: (-r[1], -r[2]))[:5]
    print("picture: DIFFERENT %s, above it: %s%s; worst %s" % (
        head, " ".join(map(str, above)),
        " (stopped after %d)" % MAX_ABOVE if len(above) >= MAX_ABOVE else "",
        ", ".join("frame %d max %d block %.2f" % r for r in worst)))
    sys.exit(2)


main()
