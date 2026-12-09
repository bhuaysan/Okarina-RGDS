#!/usr/bin/env python3
"""Find addresses of one code.elf in another build of the game (spike S37, ROADMAP item 145).

usage: region-match.py <ref.elf> <target.elf> [--facts] [ADDR[:code|:data|:ptr] ...]

Read-only analysis; prints addresses and counts, never image bytes. For each address of the
reference image it prints where the same place is in the target image:

  code  an instruction: the words around it (W before, W after) are compared after masking what
        moves when code moves - the offset of a B/BL/BLX, and any word that points into the
        reference's executable segment (a literal of a code address). Every other word, a
        literal of a data address included, must be equal. W grows from 1 to 32 until exactly one
        place in the target's executable segment matches.
  data  a table: the words from the address on (up to 32), masked the same way but without the
        branch mask, searched in the target's whole image.
  ptr   an address with no file bytes (.bss) or a table whose place is better shown by its users:
        every literal word in the reference's executable segment that equals the address is
        matched as `code` with that word itself free, and the target's word at each match is the
        target's address.

Output, one line each:
  <name> <ref> -> <target> delta <+/-n> win <W> hits@8 <n> ref-hits@<W> <n> word <same|differs>
  <name> <ref> -> absent   (hits by window: ...)       no window gives one place
  <name> <ref> -> ptr <target> users <k>/<n> agree      (ptr: the k users that matched agree)
`word` says whether the target's word at the match equals the reference's (a patch site whose
word differs needs its own expected word). `ref-hits` counts the window in the reference itself:
more than 1 there means the pattern is not unique in the reference either.
`--facts` adds the US-only facts named in ROADMAP item 145 (runtime/guest/main.cpp,
runtime/pica/replay/shaderlist.cpp, tools/scene-sweep.py, tests/rom/checks/gyro-aim.sh and
gravity-aim.sh) with their names.
"""
import struct
import sys

# ARM ARM A5.1 / A8.8.18, A8.8.25, A8.8.26: bits 27-25 = 101 is B, BL (any condition) and BLX
# (immediate, cond 1111); the low 24 bits are the offset, which changes when code moves.
BRANCH_MASK = 0xFF000000
MAX_WIN = 32
CODE_PTR = 1 << 32          # token of a word that points into the reference's executable segment

FACTS = [
    # runtime/guest/main.cpp: the D48 poll yield, the frame divider (item 111), the D46 panel
    ("main.poll-site", 0x00494BE4, "code"), ("main.poll-resume", 0x004946D8, "code"),
    ("main.divider-frame", 0x0041AF74, "code"), ("main.divider-present", 0x003FD3C4, "code"),
    ("main.panel-1", 0x00478F30, "code"), ("main.panel-2", 0x00478FD8, "code"),
    ("main.panel-3", 0x0047905C, "code"),
    # runtime/pica/replay/shaderlist.cpp: the 11 reads, the tables' sites and the f32
    ("shader.record-0", 0x004FA528, "data"), ("shader.record-1", 0x004FA550, "data"),
    ("shader.record-2", 0x004FA578, "data"), ("shader.record-3", 0x004FA5A0, "data"),
    ("shader.record-4", 0x004FA5C8, "data"), ("shader.record-5", 0x004FA5F0, "data"),
    ("shader.record-6", 0x004FA618, "data"), ("shader.template-table", 0x004FA640, "data"),
    ("shader.template-next", 0x004FA77C, "data"),
    ("shader.template-a", 0x0051D10C, "data"), ("shader.template-b", 0x0051D224, "data"),
    ("shader.template-c", 0x005246E0, "data"),
    ("shader.blend-factors", 0x004EA320, "data"), ("shader.blend-factors-2", 0x004EA340, "data"),
    ("shader.blend-eqs", 0x004EA360, "data"), ("shader.compares", 0x004EA36C, "data"),
    ("shader.inv255", 0x003FAF54, "code"),
    ("shader.sub-sources", 0x00307B50, "code"), ("shader.sub-ops-rgb", 0x00409740, "code"),
    ("shader.sub-ops-alpha", 0x004097C8, "code"), ("shader.sub-comb-rgb", 0x00409640, "code"),
    ("shader.sub-comb-alpha", 0x004096C0, "code"), ("shader.sub-nobuffer", 0x003146D0, "code"),
    # tools/scene-sweep.py: tables, the literal pools it checks, the play state's signature,
    # the sites of its play-state offsets, the actor table and the spawn verdicts' pcs
    ("sweep.ENTRANCES", 0x00543BB8, "data"), ("sweep.SCENES", 0x00545484, "ptr"),
    ("sweep.SCENES_END", 0x00549138, "ptr"), ("sweep.SAVE", 0x00587958, "ptr"),
    ("sweep.SETUP_BASE", 0x00588958, "ptr"),
    ("sweep.DUNGEONS", 0x004DC400, "data"), ("sweep.DUNGEONS_MQ", 0x004DCBA8, "data"),
    ("sweep.HANDLERS", 0x0053CC84, "data"), ("sweep.ACTOR_TABLE", 0x0050CD84, "data"),
    ("sweep.pool-entrances", 0x00448FA4, "code"), ("sweep.pool-scenes", 0x00448FA8, "code"),
    ("sweep.pool-save", 0x00448F9C, "code"), ("sweep.pool-save1500", 0x004487CC, "code"),
    ("sweep.pool-setup", 0x004487D8, "code"), ("sweep.pool-dayspan", 0x004487D4, "code"),
    ("sweep.pool-save2", 0x00449A0C, "code"),
    ("sweep.spool-dungeons", 0x002EAFE4, "code"), ("sweep.spool-dungeons-mq", 0x002EAFE8, "code"),
    ("sweep.spool-size", 0x002EAFEC, "code"), ("sweep.spool-scenes", 0x002EAFF0, "code"),
    ("sweep.spool-save", 0x002EAFE0, "code"), ("sweep.spool-handlers", 0x002E4E8C, "code"),
    ("sweep.alt-handler", 0x00378FF8, "code"), ("sweep.spool-setup", 0x00379170, "code"),
    ("sweep.spool-ffef", 0x004487D0, "code"), ("sweep.spool-fff0", 0x004487DC, "code"),
    ("sweep.play-main", 0x0045238C, "code"), ("sweep.play-setup", 0x0044E290, "code"),
    ("sweep.play-update", 0x002E2E60, "code"), ("sweep.init", 0x004484C0, "code"),
    ("sweep.trigger-site", 0x002E2F20, "code"), ("sweep.next-site", 0x002E3084, "code"),
    ("sweep.age-site", 0x001927E0, "code"), ("sweep.setup-add", 0x00448F28, "code"),
    ("sweep.spawn", 0x003738D0, "code"), ("sweep.spawn-call", 0x002E4054, "code"),
    ("sweep.v103", 0x0016BF0C, "code"), ("sweep.v162", 0x0020A79C, "code"),
    ("sweep.v163", 0x0024A0A0, "code"), ("sweep.v186", 0x0031CBD8, "code"),
    ("sweep.v226", 0x001A2514, "code"), ("sweep.v350", 0x002A40C4, "code"),
    ("sweep.v367", 0x0029293C, "code"), ("sweep.v446", 0x003E70D4, "code"),
    ("sweep.v341", 0x00179658, "code"), ("sweep.v403-130", 0x00358F04, "code"),
    ("sweep.v59", 0x002A5B0C, "code"), ("sweep.v105", 0x002478F8, "code"),
    ("sweep.v233", 0x0011A3BC, "code"), ("sweep.v171", 0x003AB160, "code"),
    ("sweep.v53", 0x0024E2CC, "code"), ("sweep.v369", 0x003480BC, "code"),
    # tests/rom/checks/gyro-aim.sh, gravity-aim.sh
    ("gyro.manager", 0x0055B240, "ptr"), ("gyro.accel-correction", 0x004367DC, "code"),
    ("gyro.reference", 0x00416368, "code"), ("gyro.reference-callee", 0x00301A30, "code"),
]


class Image:
    def __init__(self, path):
        with open(path, "rb") as f:
            d = f.read()
        if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
            sys.exit("region-match: %s is not a little-endian ELF32 file" % path)
        phoff, = struct.unpack_from("<I", d, 0x1C)
        phnum, = struct.unpack_from("<H", d, 0x2C)
        self.segs = []          # (vaddr, bytes, executable)
        for i in range(phnum):
            p_type, off, va, _, filesz, _, flags, _ = struct.unpack_from("<8I", d, phoff + 32 * i)
            if p_type == 1:
                self.segs.append((va, d[off:off + filesz], bool(flags & 1)))
        ex = [s for s in self.segs if s[2]]
        if not ex:
            sys.exit("region-match: %s has no executable segment" % path)
        self.text_va, self.text = ex[0][0], ex[0][1]

    def word(self, va):
        for base, b, _ in self.segs:
            if base <= va and va + 4 <= base + len(b):
                return struct.unpack_from("<I", b, va - base)[0]
        return None

    def words(self, base, b):
        return list(struct.unpack_from("<%dI" % (len(b) // 4), b))


def token(w, code_lo, code_hi, branch):
    if code_lo <= w < code_hi:
        return CODE_PTR
    if branch and (w >> 25) & 7 == 5:
        return w & BRANCH_MASK
    return w


class Space:
    """One image's segments as tokens, with an index from token to word positions."""

    def __init__(self, img, code_lo, code_hi, branch, text_only):
        self.parts = []         # (vaddr, tokens, {token: [index]})
        for base, b, ex in img.segs:
            if text_only and not ex:
                continue
            toks = [token(w, code_lo, code_hi, branch) for w in img.words(base, b)]
            idx = {}
            for i, t in enumerate(toks):
                idx.setdefault(t, []).append(i)
            self.parts.append((base, toks, idx))

    def window(self, va, before, after):
        for base, toks, _ in self.parts:
            i = (va - base) // 4
            if 0 <= i < len(toks) and (va - base) % 4 == 0:
                if i - before < 0 or i + after >= len(toks):
                    return None
                return toks[i - before:i + after + 1]
        return None

    def find(self, pat, before):
        """Addresses of word `before` of every place whose tokens equal pat (None: any word)."""
        hits = []
        j = next(k for k, t in enumerate(pat) if t is not None)
        for base, toks, idx in self.parts:
            for i in idx.get(pat[j], ()):
                s = i - j
                if s >= 0 and s + len(pat) <= len(toks) and all(
                        t is None or toks[s + k] == t for k, t in enumerate(pat)):
                    hits.append(base + 4 * (s + before))
        return hits


def match(ref_sp, tgt_sp, va, kind, any_centre=False):
    """(target address or None, window, hits at window 8, ref hits at the window, trend).
    any_centre: the word at va itself may differ (a literal whose value is what is looked for)."""
    trend = []
    for w in range(1, MAX_WIN + 1):
        before, after = (w, w) if kind == "code" else (0, w)
        pat = ref_sp.window(va, before, after)
        if pat is None:
            break
        if any_centre:
            pat[before] = None
        hits = tgt_sp.find(pat, before)
        trend.append(len(hits))
        if len(hits) == 1:
            p8 = ref_sp.window(va, *((8, 8) if kind == "code" else (0, 8)))
            if p8 and any_centre:
                p8[8] = None
            h8 = len(tgt_sp.find(p8, 8 if kind == "code" else 0)) if p8 else -1
            return hits[0], w, h8, len(ref_sp.find(pat, before)), trend
        if not hits:
            break
    return None, None, None, None, trend


def main(argv):
    if len(argv) < 3:
        sys.exit(__doc__.split("\n\n")[1])
    ref, tgt = Image(argv[1]), Image(argv[2])
    lo, hi = ref.text_va, ref.text_va + len(ref.text)
    tlo, thi = tgt.text_va, tgt.text_va + len(tgt.text)
    spaces = {
        "code": (Space(ref, lo, hi, True, True), Space(tgt, tlo, thi, True, True)),
        "data": (Space(ref, lo, hi, False, False), Space(tgt, tlo, thi, False, False)),
    }
    items = []
    for a in argv[3:]:
        if a == "--facts":
            items += FACTS
            continue
        addr, _, kind = a.partition(":")
        kind = kind or "code"
        if kind not in ("code", "data", "ptr"):
            sys.exit("region-match: kind %r is not code, data or ptr" % kind)
        items.append((addr, int(addr, 16), kind))
    for name, va, kind in items:
        if kind == "ptr":
            users = [lo + 4 * i for i, w in enumerate(ref.words(lo, ref.text)) if w == va]
            got = {}
            for u in users:
                at = match(*spaces["code"], u, "code", any_centre=True)[0]
                if at is not None:
                    got.setdefault(tgt.word(at), []).append(u)
            if not got:
                print("%s 0x%08x -> absent (users %d, none matched)" % (name, va, len(users)))
                continue
            best = max(got, key=lambda k: len(got[k]))
            other = " others %s" % ",".join("0x%08x" % k for k in got if k != best) if len(got) > 1 else ""
            print("%s 0x%08x -> ptr 0x%08x delta %+d users %d/%d agree%s" % (
                name, va, best, best - va, len(got[best]), len(users), other))
            continue
        at, w, h8, rh, trend = match(*spaces[kind], va, kind)
        if at is None:
            print("%s 0x%08x -> absent (hits by window: %s)" % (name, va, " ".join(map(str, trend))))
            continue
        same = "same" if tgt.word(at) == ref.word(va) else "differs"
        print("%s 0x%08x -> 0x%08x delta %+d win %d hits@8 %d ref-hits@%d %d word %s" % (
            name, va, at, at - va, w, h8, w, rh, same))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
