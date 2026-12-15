#!/usr/bin/env python3
"""tools/material-sweep.py and build/material-judge on synthetic models (no ROM bytes).

  python3 tests/tools/material-sweep-check.py <work dir>

One CMB model with eight materials we made up, wrapped three ways: loose (.cmb), in a ZAR archive
beside a file of another type, and in a room .zsi (mesh kinds 0 and 2). Each material's words are
checked against values worked out by hand from the layout in the tool's docstring, and each
verdict against the renderer's: a plain modulate is OK; a read of the lighting's output with
lighting on stops at its stage's SOURCE; with lighting off it is (0, 0, 0, 0) since round 238
(docs/oracle/combiner-sources-disabled.md), so an alpha made of it is OK even where the blend reads
the source alpha, and under the renderer's override (blend from code) too; a
minimum blend with factors One, Zero stops at BLEND_FUNC, a reverse-subtract blend of source alpha,
One is OK; an enum in no table is UNDECODED with the table named.
MATERIAL_SWEEP names the tool (default tools/material-sweep.py), BUILD the judge's directory.
Last line: `MATERIAL SWEEP CHECK: PASS <n> cases` or FAIL.
"""
import importlib.util
import os
import struct
import subprocess
import sys

TOOL = os.environ.get("MATERIAL_SWEEP", "tools/material-sweep.py")
BUILD = os.environ.get("BUILD", "build")
cases = 0
fails = []


def check(name, ok, detail=""):
    global cases
    cases += 1
    if not ok:
        fails.append(name + (": " + detail if detail else ""))


# GL-style enums the game's tables map (see the tool's docstring).
PRIMARY, FRAG_PRIMARY, TEX0, CONST, PREV, NO_BUF = 0x8577, 0x6210, 0x84C0, 0x8576, 0x8578, 0x8579
REPLACE, MODULATE = 0x1E01, 0x2100
SRC_COLOR, SRC_ALPHA = 0x300, 0x302
ALWAYS, GREATER = 0x207, 0x204


def record(comb=(MODULATE, MODULATE), scale=(1, 1), buf=(NO_BUF, NO_BUF),
           src=(PRIMARY, TEX0, CONST), src_a=(PRIMARY, TEX0, CONST),
           op=(SRC_COLOR,) * 3, op_a=(SRC_ALPHA,) * 3):
    r = struct.pack("<6H", comb[0], comb[1], scale[0], scale[1], buf[0], buf[1])
    r += struct.pack("<12H", *src, *op, *src_a, *op_a)
    return r + struct.pack("<HH", 0, 0)


def material(light=0, stages=(0,), alpha=(0, 0, ALWAYS), blend=None):
    m = bytearray(0x15C)
    m[0] = light
    struct.pack_into("<HH", m, 0xDC, 0x84C0, 0x62C8)   # its lighting: no normal map, no table
    struct.pack_into("<i", m, 0x120, len(stages))
    for k, s in enumerate(stages):
        struct.pack_into("<h", m, 0x124 + 2 * k, s)
    m[0x130], m[0x131] = alpha[0] & 0xFF, alpha[1]
    struct.pack_into("<H", m, 0x132, alpha[2])
    if blend is not None:
        m[0x138] = 1
        src, dst, eq, colour = blend
        struct.pack_into("<HHH", m, 0x13C, src, dst, eq)
        struct.pack_into("<HHH", m, 0x144, src, dst, eq)
        struct.pack_into("<4f", m, 0x14C, *colour)
    return bytes(m)


RECORDS = [record(),                                                       # 0 plain
           record(src=(FRAG_PRIMARY, TEX0, CONST)),                       # 1 reads source 1
           record(comb=(REPLACE, MODULATE), src=(PREV, TEX0, CONST),      # 2 alpha: prev x src 1
                  src_a=(PREV, FRAG_PRIMARY, CONST), buf=(NO_BUF, PREV)),
           record(src=(0x1234, TEX0, CONST))]                             # 3 an enum in no table
BLEND_ALPHA = (SRC_ALPHA, 0x303, 0x8006, (1.0, 0.5, 0.0, 2.0))  # src alpha, 1 - src alpha, Add
MATERIALS = [
    material(),                                                  # A OK
    material(light=1, stages=(1,)),                              # B lighting on, source 1
    material(stages=(0, 0, 2), blend=BLEND_ALPHA),               # C alpha from source 1 (0), blend reads it
    material(blend=(1, 0, 0x8007, (0, 0, 0, 0))),                # D minimum, One, Zero
    material(stages=(3,)),                                       # E undecodable source
    material(stages=(0, 0, 2)),                                  # F OK; under the override too (round 238)
    material(stages=(0,), alpha=(1, 0x80, GREATER)),             # G alpha test on, OK
    material(blend=(SRC_ALPHA, 1, 0x800B, (0, 0, 0, 0))),        # H reverse subtract, OK
]


def cmb():
    mats = struct.pack("<4sII", b"mats", 0, len(MATERIALS)) + b"".join(MATERIALS) + \
        b"".join(RECORDS)
    head = bytearray(0x40)
    head[0:4] = b"cmb "
    struct.pack_into("<I", head, 0x28, len(head))
    return bytes(head) + mats


def zar(model):
    """Types: "csab" (file 0), "cmb" (file 1); the file table names both."""
    names = b"csab\0cmb\0\0\0\0anim.csab\0Model/x.cmb\0"
    tt, lists, nm, ft, dt = 0x20, 0x40, 0x48, 0x70, 0x80
    data = 0x90
    d = bytearray(data)
    d[0:4] = b"ZAR\x01"
    struct.pack_into("<IHHIII", d, 4, 0, 2, 2, tt, ft, dt)
    d[nm:nm + len(names)] = names
    struct.pack_into("<IIII", d, tt, 1, lists, nm, 0xFFFFFFFF)            # csab: file 0
    struct.pack_into("<IIII", d, tt + 16, 1, lists + 4, nm + 5, 0xFFFFFFFF)  # cmb: file 1
    struct.pack_into("<II", d, lists, 0, 1)
    struct.pack_into("<IIII", d, ft, 4, nm + 12, len(model), nm + 22)
    struct.pack_into("<II", d, dt, data, data + 4)
    return bytes(d) + b"\0" * 4 + model


def zsi(model, kind):
    base = 0x10
    d = bytearray(0x80)
    d[0:4] = b"ZSI\x01"
    struct.pack_into("<BxxxI", d, base, 0x0A, 0x20)       # mesh command: header at base + 0x20
    struct.pack_into("<BxxxI", d, base + 8, 0x14, 0)      # end
    struct.pack_into("<BBxxI", d, base + 0x20, kind, 1, 0x30)
    if kind == 0:
        struct.pack_into("<II", d, base + 0x30, 0x70, 0)
    else:
        struct.pack_into("<hhhxxII", d, base + 0x30, 1, 2, 3, 0, 0x70)
    return bytes(d) + model


def run_file(path, name):
    out = subprocess.run([sys.executable, TOOL, "file", path, name], capture_output=True,
                         text=True, env=dict(os.environ, BUILD=BUILD))
    return out.returncode, [l.split("\t") for l in out.stdout.splitlines()], out.stderr


def main():
    work = sys.argv[1]
    os.makedirs(work, exist_ok=True)
    model = cmb()
    want = {
        "0": ("OK", "OK"),
        # lit, stage 0 reads source 1: never plain OK, the judge's own lights decided it
        "1": ("OK-AMBIENT-ONLY lights set by code",) * 2,
        "2": ("OK", "OK"),  # round 238: source 1 with lighting off is (0, 0, 0, 0)
        "3": ("pica: STOP BLEND_FUNC (0x101)",) * 2,
        "4": ("UNDECODED enum 0x1234 not in the table of sub_00307B50",) * 2,
        "5": ("OK", "OK"),  # the same under the override
        "6": ("OK", "OK"),
        "7": ("OK", "OK"),
    }
    for kind, data, name, model_name in (
            ("loose", model, "x.cmb", "-"), ("zar", zar(model), "a.zar", "0:Model/x.cmb"),
            ("room0", zsi(model, 0), "r_0_info.zsi", "mesh 0.0"),
            ("room2", zsi(model, 2), "r_1_info.zsi", "mesh 0.1")):
        path = os.path.join(work, name)
        with open(path, "wb") as f:
            f.write(data)
        code, rows, err = run_file(path, name)
        check(kind + " exit", code == 0, err.strip())
        check(kind + " rows", len(rows) == len(MATERIALS), str(rows))
        for r in rows:
            check(kind + " model name", r[0] == name and r[1] == model_name, str(r))
            got, exp = tuple(r[3:5]), want.get(r[2])
            check("%s material %s" % (kind, r[2]), got == exp, "%s != %s" % (got, exp))

    # The words of material C, by hand: stage 2 SOURCE = rgb (F, 3, E) | alpha (F, 1, E) << 16,
    # OPERAND rgb 0 | alpha operands 0 (src alpha), COMBINER Replace | Modulate << 16, SCALE 0;
    # the buffer: stage 1, 2 inputs "previous buffer" except stage 2's alpha (bit 13);
    # BLEND_FUNC Add, Add, src alpha (6), 1 - src alpha (7) on both halves; BLEND_COLOR
    # 255, 127 (0.5 * 255 toward zero), 0, 510 & 0xFF = 0xFE; alpha test off, Always (1 << 4),
    # reference 0; COLORBUFFER_READ 0xF (blend on); lighting off.
    spec = importlib.util.spec_from_file_location("ms", TOOL)
    ms = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ms)
    w = dict(ms.material_words(model, 0x40, 2))
    for reg, val in ((0x08F, 0), (0x1C6, 1), (0x0D0, 0x0E1F0E3F), (0x0D1, 0), (0x0D2, 0x00010000),
                     (0x0D4, 0), (0x0E0, 0x2000), (0x100, 0x00E40100), (0x101, 0x76760000),
                     (0x103, 0xFE007FFF), (0x104, 0x10), (0x112, 0xF), (0x0D8, 0x0FFF0FFF),
                     (0x0DB, 0xFFFFFFFF)):
        check("words 0x%03X" % reg, w.get(reg) == val, "0x%08X != 0x%08X" % (w.get(reg, -1), val))
    # G: alpha test on, Greater (6), reference 0x80 -> 1 | 6 << 4 | 0x80 << 8.
    g = dict(ms.material_words(model, 0x40, 6))
    check("words alpha test", g[0x104] == 0x8061, "0x%08X" % g[0x104])
    # D: Minimum (3) on both halves, One, Zero; H: Reverse subtract (2), source alpha (6), One.
    d = dict(ms.material_words(model, 0x40, 3))
    check("words minimum", d[0x101] == 0x01010303, "0x%08X" % d[0x101])
    h = dict(ms.material_words(model, 0x40, 7))
    check("words reverse subtract", h[0x101] == 0x16160202, "0x%08X" % h[0x101])
    # The override: alpha test off, a blend-off material gets the fixed alpha blend.
    go = dict(ms.material_words(model, 0x40, 6, True))
    check("override words", go[0x104] == 0x8060 and go[0x101] == 0x01760000 and
          go[0x103] == 0xFFFFFFFF and go[0x112] == 0xF, str(go))

    if fails:
        for f in fails:
            print("FAIL " + f)
        print("MATERIAL SWEEP CHECK: FAIL %d of %d cases" % (len(fails), cases))
        return 1
    print("MATERIAL SWEEP CHECK: PASS %d cases" % cases)
    return 0


if __name__ == "__main__":
    sys.exit(main())
