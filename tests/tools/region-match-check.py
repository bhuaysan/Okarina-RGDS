#!/usr/bin/env python3
"""tools/region-match.py on two synthetic ELFs (no ROM bytes).

  python3 tests/tools/region-match-check.py <work dir>

The reference: an executable segment of filler words (none a branch, none a code address), a
read-only segment with a table and a data segment whose memory runs past its file bytes (.bss).
The target is the reference with 8 words inserted in the executable segment before site A, so
every place after it moves by +32; there each B/BL's offset is rewritten as a moved branch's
would be, a literal of a code address is rewritten, and the bss address moves by +0x10. Cases:
site A (a BL and a literal of a code address in its window) found at +32 with its word differing;
site B, whose neighbours at +-1 and +-2 repeat at another place, found only at window 3 with
ref-hits 1; site C, overwritten in the target, absent; the table found at +0 as data; the bss
address found through its two literals as ptr +0x10; a site before the insertion at +0; a
non-ELF file and an unknown kind refused. REGION_MATCH names the tool (default
tools/region-match.py), for the revert experiments.
Last line: `REGION MATCH CHECK: PASS <n> cases` or FAIL.
"""
import os
import struct
import subprocess
import sys

TOOL = os.environ.get("REGION_MATCH", "tools/region-match.py")
TEXT, RODATA, DATA = 0x00100000, 0x00200000, 0x00300000
BSS = DATA + 0x2000             # beyond the data segment's 0x100 file bytes
N = 0x400                       # words in the executable segment

cases = 0
fails = []


def check(name, ok, detail=""):
    global cases
    cases += 1
    if not ok:
        fails.append("%s %s" % (name, detail))


def filler(n, seed):
    """Words with top nibble 0xE and bits 27-25 not 101 (never a branch, never a code address)."""
    out, x = [], seed
    for _ in range(n):
        x = (x * 1103515245 + 12345) & 0xFFFFFFFF
        out.append(0xE0000000 | ((x >> 8) % 6) << 24 | (x & 0x00FFFFFF))
    return out


def elf(path, text, rodata, data, data_mem):
    segs = [(TEXT, text, 5), (RODATA, rodata, 4), (DATA, data, 6)]
    blobs = [struct.pack("<%dI" % len(w), *w) for _, w, _ in segs]
    phoff, off = 0x34, 0x1000
    hdr = bytearray(b"\x7fELF\x01\x01\x01" + bytes(9))
    hdr += struct.pack("<HHIIIIIHHHHHH", 2, 40, 1, TEXT, phoff, 0, 0, 0x34, 32, 3, 40, 0, 0)
    ph = b""
    offs = []
    for (va, _, fl), b in zip(segs, blobs):
        mem = data_mem if va == DATA else len(b)
        ph += struct.pack("<8I", 1, off, va, va, len(b), mem, fl, 0x1000)
        offs.append(off)
        off += (len(b) + 0xFFF) & ~0xFFF
    out = bytearray(off)
    out[:len(hdr)] = hdr
    out[phoff:phoff + len(ph)] = ph
    for o, b in zip(offs, blobs):
        out[o:o + len(b)] = b
    with open(path, "wb") as f:
        f.write(out)


def bl(at, target):
    return 0xEB000000 | (((target - (at + 8)) >> 2) & 0x00FFFFFF)


def main(work):
    os.makedirs(work, exist_ok=True)
    text = filler(N, 7)
    # site A at word 0x100: a BL to word 0x10 two words before, a literal of a code address next
    a = 0x100
    text[a - 2] = bl(TEXT + 4 * (a - 2), TEXT + 0x40)
    text[a + 1] = TEXT + 0x80                      # a literal of a code address
    # site B at word 0x200 and its look-alike at 0x300: words -2..+2 equal, -3/+3 differ
    b, b2 = 0x200, 0x300
    for k in range(-2, 3):
        text[b2 + k] = text[b + k]
    # two literals of the bss address
    text[0x180] = BSS
    text[0x280] = BSS
    # site D before the insertion point
    d = 0x40
    rodata = filler(0x40, 99)
    table = RODATA + 4 * 0x10
    data = filler(0x40, 1234)
    ref = os.path.join(work, "ref.elf")
    elf(ref, text, rodata, data, 0x3000)

    ins = 0x80                                     # 8 words inserted before word 0x80
    tgt_text = text[:ins] + filler(8, 555) + text[ins:-8]
    shift = 32
    for i, w in enumerate(tgt_text):
        if (w >> 25) & 7 == 5 and i >= ins + 8:     # a branch that moved: same target + shift
            src = i - 8
            off = (w & 0x00FFFFFF)
            off = off - (1 << 24) if off & 0x800000 else off
            dst = TEXT + 4 * src + 8 + 4 * off
            tgt_text[i] = bl(TEXT + 4 * i, dst + (shift if dst >= TEXT + 4 * ins else 0))
    tgt_text[a + 8 + 1] = TEXT + 0x80 + shift      # the code literal moved with its code
    tgt_text[0x180 + 8] = BSS + 0x10
    tgt_text[0x280 + 8] = BSS + 0x10
    c = 0x380
    for k in range(-3, 4):                         # site C overwritten
        tgt_text[c + 8 + k] = 0xE5000000 + k
    tgt = os.path.join(work, "tgt.elf")
    elf(tgt, tgt_text, rodata, data, 0x3000)

    def run(*args):
        p = subprocess.run([sys.executable, TOOL, ref, tgt] + list(args), capture_output=True,
                           text=True)
        return p.returncode, p.stdout, p.stderr

    rc, out, err = run("0x%08x" % (TEXT + 4 * a), "0x%08x" % (TEXT + 4 * a - 8),
                       "0x%08x" % (TEXT + 4 * b), "0x%08x:code" % (TEXT + 4 * c),
                       "0x%08x:data" % table, "0x%08x:ptr" % BSS, "0x%08x" % (TEXT + 4 * d))
    lines = out.splitlines()
    check("exit 0", rc == 0, err)
    check("one line each", len(lines) == 7, out)
    if len(lines) == 7:
        la, lbl, lb, lc, lt, lp, ld = lines
        check("site A +32", " -> 0x%08x delta +32 " % (TEXT + 4 * (a + 8)) in la, la)
        check("site A word same", la.endswith("word same"), la)
        check("site A's BL found, word differs",
              " -> 0x%08x delta +32 " % (TEXT + 4 * (a + 6)) in lbl and lbl.endswith("word differs"), lbl)
        check("site B unique at window 3",
              " -> 0x%08x delta +32 win 3 " % (TEXT + 4 * (b + 8)) in lb and "ref-hits@3 1" in lb, lb)
        check("site C absent", "-> absent" in lc, lc)
        check("table +0 as data", " -> 0x%08x delta +0 " % table in lt, lt)
        check("bss via literals", " -> ptr 0x%08x delta +16 users 2/2 agree" % (BSS + 0x10) in lp, lp)
        check("site D +0", " -> 0x%08x delta +0 " % (TEXT + 4 * d) in ld, ld)
    junk = os.path.join(work, "junk.bin")
    with open(junk, "wb") as f:
        f.write(b"not an elf")
    p = subprocess.run([sys.executable, TOOL, junk, tgt, "0x00100000"], capture_output=True, text=True)
    check("non-ELF refused", p.returncode != 0 and "not a little-endian ELF32" in p.stderr, p.stderr)
    rc, out, err = run("0x00100000:table")
    check("unknown kind refused", rc != 0 and "is not code, data or ptr" in err, err)
    for f in fails:
        print("FAIL: " + f)
    print("REGION MATCH CHECK: %s %d cases" % ("FAIL" if fails else "PASS", cases))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
