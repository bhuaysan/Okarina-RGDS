#!/usr/bin/env python3
"""The material sweep (ROADMAP item 132, sweep c): every material of every model in the RomFS,
turned into the PICA register words the game writes for it, judged by the renderer's own code.

  python3 tools/material-sweep.py run <work> [--only <substring>]
  python3 tools/material-sweep.py report <work>
  python3 tools/material-sweep.py file <archive-or-model> [<name>]   (one file, rows to stdout)
  python3 tools/material-sweep.py words <out>   (every row's words, for tools/shader-list.cpp)

`run` walks the RomFS (docs/rom-layout.md: the level-3 tables), takes every model the game's
loaders reach (below), decodes each material into register words, runs them through
BUILD/material-judge (tools/material-judge.cpp: pica::combiner_config, pica::fragment_ops and
pica::lighting_off_shown in the order pipeline::Pipeline::draw calls them) and writes
<work>/materials.tsv, one row per material:
  archive  model  material  verdict  override
where the verdict is `OK`, `OK-AMBIENT-ONLY lights set by code` (a lit material that reads the
lighting's colour, judged under the judge's own ambient-only lights, not the scene's),
`pica: STOP <register> ...` as the renderer prints it (without the
frame), `MAYBE pica: STOP <register> with lighting off reaches a colour` (a draw the renderer
stops only if one of its fragments passes: decided by pixels, not by the material) or
`UNDECODED <reason>` (a material or model this tool cannot turn into words; never dropped);
`override` is the verdict of the same material under the renderer's override flag (below).
`report` groups the rows by verdict: count of materials, of archives, three examples. `file`
decodes one archive or model file (a .zar, a room .zsi or a .cmb) the same way. Nothing here
writes outside <work>; the ROM range is ROM (as tools/scene-sweep.py), the judge BUILD.

Every format fact below is read from code.elf (USA Rev 1; REA on Ghidra 12.2, llvm-objdump with
--triple=armv6k --mattr=+vfp2; addresses, never bytes). REA Evidence: ev_3b0ac124495d7bff (the
materials' parse, sub_004C34AC), ev_8000700a4797c9df (CmbRes, sub_0031FF64), ev_df50d837f8a8d15d
(a stage's words, sub_003146E4), ev_6fda07d83afe3f5b (the combiner's enum tables),
ev_1c3c841d33dca3a3 (the material bind, sub_003F9B5C), ev_971ee9bd3e8a4f2b (the fragment state,
sub_003FAD68).

ZAR archive (ObjectBankArchive, sub_0031b124 0x0031B124-0x0031B1F8; the cmb model getter
sub_00358EF8): the header's u16 at +0x8 is the number of types, the u32 at +0xC, +0x10 and +0x14
the offsets of the type table, the file table and the data-offset table (each added to the file's
start). A type is 16 bytes: +0x0 its file count, +0x4 the offset of its u32 index list, +0x8 the
offset of its name, which the loader compares with the names of the table at 0x0050BBA0
("cmb" is entry 0). Model k of the archive is at start + data[list[k]] (0x00358F5C-0x00358F84).
ASSUMPTION: the file table's entry i (8 bytes) holds at +0x4 the offset of file i's name, the
index the type lists use; only names rows; flips if a cmb's name in the table does not end in
".cmb" (tests/rom/checks/material-sweep.sh counts them).

Room .zsi (the room mesh command, sub_003A590C): the mesh header is at base + the command's u32
at +0x4; its byte +0x0 is the kind (0: entries of 8 bytes, two u32 model offsets each,
0x003A5968-0x003A59D4; 2: entries of 16 bytes, s16 x, y, z, then two u32 offsets at +0x8 and
+0xC, 0x003A59FC-0x003A5A6C; any other kind loads no model), +0x1 the entry count, the u32 at
+0x4 the entries' offset; an offset 0 is no model; each is relative to base (sub_00317E30 hands
base + offset to CmbRes). ASSUMPTION: base is the file's start + 0x10, where its commands begin,
8 bytes each with the code in byte 0, ending at code 0x14, the mesh command being code 0x0A;
flips if a room's mesh offsets lead to no model the parser below accepts (the ROM check counts
room models).

CMB model (CmbRes, sub_0031FF64): the u32 at +0x28 is the offset of the materials' chunk
(sub_004C34AC with model + it). The chunk: u32 count at +0x8, the materials from +0xC, 0x15C
bytes each, then the combiner records, 0x28 bytes each (0x004C34AC: material i at +0xC + i*0x15C,
records at +0xC + count*0x15C).

A material's words (CmbRenderer, the material bind sub_003F9B5C and the fragment state
sub_003FAD68, called through the vtable at 0x004EBD98):
- LIGHTING_ENABLE0 (0x08F), LIGHTING_ENABLE1 (0x1C6): byte +0x0 zero: the block at 0x004E2F54
  (0x08F := 0, 0x1C6 := 1), else the one at 0x004E2F44 (1, 0) (sub_003FA34C, 0x003FA368).
- A lit material's LIGHTING_CONFIG0 (0x1C3), CONFIG1 (0x1C4), LUTINPUT_SELECT (0x1D1) and
  LUTINPUT_SCALE (0x1D2): the fields at +0xDC-+0xF4, which runtime/pica/replay/shaderlist.cpp's
  light_words() lists with where they were read; another value than it names is UNDECODED.
- Stages 0-5 (sub_003F9B5C 0x003F9CA0-0x003F9CF0): stage i < the s32 at +0x120 takes record
  s16[+0x124 + 2i]; sub_003146E4 writes SOURCE, OPERAND, COMBINER (three consecutive) and SCALE:
  SOURCE = rgb sources | alpha sources << 16 (4 bits each), OPERAND = rgb operands (4 bits) |
  alpha operands << 12, COMBINER = rgb | alpha << 16, SCALE = rgb | alpha << 16. A record holds
  u16 GL-style enums: +0x0/+0x2 the combine modes (tables of sub_00409640, sub_004096C0),
  +0x4/+0x6 the scales (sub_00307B20: 1, 2, 4 -> 0, 1, 2, else 0), +0x8/+0xA the buffer inputs,
  +0xC the three RGB sources and +0x18 the alpha ones (sub_00307B50), +0x12/+0x1E the operands
  (sub_00409740, sub_004097C8). Each table is searched for the first equal entry; a value in no
  entry makes the game read past the table (undefined): such a material is UNDECODED, named.
  Stage i >= the count: sub_0031466C, SOURCE 0x0FFF0FFF (stage 0: 0), OPERAND 0, COMBINER 0,
  COLOR 0xFFFFFFFF, SCALE 0.
- TEXENV_UPDATE_BUFFER (0x0E0) bits 8-11 (12-15): stage k's (1-4) RGB (alpha) buffer input is
  not 0x8579 (sub_003146D0), stage k >= the count 0 (sub_00409428, mask byte 1 only).
- COLOR_OPERATION (0x100) 0x00E40100: byte 1 = 1 (sub_003141CC 0x003141F0), bytes 0, 2, 3 from
  the mode 0x6030 (sub_00314034: 0, 0xE4, 0).
- BLEND_FUNC (0x101), BLEND_COLOR (0x103): byte +0x138 == 1 (sub_004C34AC 0x004C358C): equations
  +0x140 (RGB), +0x148 (alpha) through the table at 0x004EA360, sources +0x13C, +0x144 (0x004EA320),
  destinations +0x13E, +0x146 (0x004EA340), BLEND_FUNC = eq | eq_a << 8 | src << 16 | dst << 20 |
  src_a << 24 | dst_a << 28 (sub_003141CC), BLEND_COLOR bytes the f32 at +0x14C..+0x158 times 255,
  vcvt.u32 (toward zero, negative 0), low byte. Else BLEND_FUNC 0x01010000, BLEND_COLOR 0.
- FRAGOP_ALPHA_TEST (0x104): (s8 +0x130) | func(u16 +0x132, table 0x004EA36C) << 4 | ref << 8,
  ref = vcvt.u32(0.5 + (u8 +0x131 * f32 at 0x003FAF54) * 255) (sub_003FAD68 0x003FAEEC,
  sub_00313EE4).
- COLORBUFFER_READ (0x112): 0xF when the blend is on, else 0 (sub_00313D6C with the mode 0x6030
  and a full colour mask).
Not from the material (code sets them per draw or per scene; the judge sees them as 0 unless
said): the fog bits of 0x0E0 (0-7, 16) and the fog registers; TEXENVi_COLOR of a used stage and
TEXENV_BUFFER_COLOR (0x0FD; values, never a stop of the judged checks); the texture units
(0x080, 0x081-0x0AF: the combiner's texture reads are not judged); STENCIL_TEST (0x105),
FRAGOP_CLIP (0x047), EARLYDEPTH (0x062, 0x118), SCISSORTEST (0x065); DEPTH_COLOR_MASK (0x107)
and the colour mask: ASSUMPTION the mask is full (0xF); flips if a draw writes a partial mask
(then COLORBUFFER_READ is 0xF for a blend-off draw too, which only allows more). The renderer's
override flag (renderer +0x10, byte +0xB: blend, alpha test and depth write from code instead,
sub_003FAD68): the verdict column assumes it off, the override column on (alpha test enable 0;
a blend-off material gets BLEND_FUNC 0x01760000, BLEND_COLOR 0xFFFFFFFF, the literal at
0x003FAF34 used at 0x003FADD0). Which draws set it is code, not material. The texture-0
projection (+0x1B5, sub_003FA198): ASSUMPTION off; flips for the draws of a model drawn with it
(a list, not a proof, as sweep b). Models built by other
renderers (the board models of sub_003FB9AC, 0x28-byte records after a 0x28-byte header) are
not in this sweep.
"""
import collections
import os
import re
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
USAGE = __doc__.split("\n\n")[1]

# The enum tables, in the code's order (first equal entry wins).
SOURCES = [0x8577, 0x6210, 0x6211, 0x84C0, 0x84C1, 0x84C2, 0x84C3, 0x8577, 0x8577, 0x8577,
           0x8577, 0x8577, 0x8577, 0x8579, 0x8576, 0x8578]                    # sub_00307B50
OPS_RGB = [0x300, 0x301, 0x302, 0x303, 0x8580, 0x8583, 0x300, 0x300, 0x8581, 0x8584, 0x300,
           0x300, 0x8582, 0x8585]                                            # sub_00409740
OPS_ALPHA = [0x302, 0x303, 0x8580, 0x8583, 0x8581, 0x8584, 0x8582, 0x8585]   # sub_004097C8
COMBINE_RGB = [0x1E01, 0x2100, 0x104, 0x8574, 0x8575, 0x84E7, 0x86AE, 0x86AF, 0x6401,
               0x6402]                                                       # sub_00409640
COMBINE_ALPHA = [0x1E01, 0x2100, 0x104, 0x8574, 0x8575, 0x84E7, 0x1E01, 0x86AF, 0x6401,
                 0x6402]                                                     # sub_004096C0
BLEND_FACTORS = [0x0, 0x1, 0x300, 0x301, 0x306, 0x307, 0x302, 0x303, 0x304, 0x305, 0x8001,
                 0x8002, 0x8003, 0x8004, 0x308, 0x0]               # 0x004EA320 = 0x004EA340
BLEND_EQS = [0x8006, 0x800A, 0x800B, 0x8007, 0x8008, 0x0]                   # 0x004EA360
COMPARES = [0x200, 0x207, 0x202, 0x205, 0x201, 0x203, 0x204, 0x206]         # 0x004EA36C
NO_BUFFER = 0x8579          # sub_003146D0: an input equal to it is the previous buffer
F_INV255 = 0x3B808081       # the f32 at 0x003FAF54
MAT_SIZE, REC_SIZE = 0x15C, 0x28


class Undecoded(Exception):
    pass


def die(msg):
    print("material-sweep: " + msg, file=sys.stderr)
    sys.exit(2)


def f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]


def vcvt_u32(x):
    """vcvt.u32.f32: toward zero, NaN and negatives 0, saturating (ARM ARM A8.8.306)."""
    if x != x or x <= 0:
        return 0
    return min(int(x), 0xFFFFFFFF)


def look(table, value, site):
    if value not in table:
        raise Undecoded("enum 0x%04x not in the table of %s" % (value, site))
    return table.index(value)


def u16(d, o):
    if o < 0 or o + 2 > len(d):
        raise Undecoded("read past the model at +0x%x" % o)
    return struct.unpack_from("<H", d, o)[0]


def u32(d, o):
    if o < 0 or o + 4 > len(d):
        raise Undecoded("read past the model at +0x%x" % o)
    return struct.unpack_from("<I", d, o)[0]


# --- containers -----------------------------------------------------------------------------
def zar_models(d):
    """[(name, model bytes)] of the archive's cmb type (sub_0031B124, sub_00358EF8); a model's
    bytes run to the end of the archive (CmbRes reads by offset, no size)."""
    types, = struct.unpack_from("<H", d, 0x8)
    tt, ft, dt = struct.unpack_from("<III", d, 0xC)
    out = []
    for t in range(types):
        count, lst, name = struct.unpack_from("<III", d, tt + 16 * t)
        if d[name:name + 4] != b"cmb\0":
            continue
        for k in range(count):
            i, = struct.unpack_from("<I", d, lst + 4 * k)
            off, = struct.unpack_from("<I", d, dt + 4 * i)
            no, = struct.unpack_from("<I", d, ft + 8 * i + 4)
            fname = d[no:d.index(b"\0", no)].decode("latin-1")
            out.append(("%d:%s" % (k, fname), d[off:]))
    return out


def zsi_models(d):
    """[(name, model bytes)] the room mesh command reaches (sub_003A590C; base +0x10)."""
    base, out = 0x10, []
    for c in range(base, len(d) - 7, 8):
        code = d[c]
        if code == 0x14:
            break
        if code != 0x0A:
            continue
        h = base + struct.unpack_from("<I", d, c + 4)[0]
        kind, count = d[h], d[h + 1]
        entries = base + struct.unpack_from("<I", d, h + 4)[0]
        if kind not in (0, 2):
            continue
        size, first = (8, 0) if kind == 0 else (16, 8)
        for e in range(count):
            for s in range(2):
                off, = struct.unpack_from("<I", d, entries + size * e + first + 4 * s)
                if off != 0:
                    out.append(("mesh %d.%d" % (e, s), d[base + off:]))
    return out


# --- a material's words ---------------------------------------------------------------------
def stage_words(rec, d):
    """SOURCE, OPERAND, COMBINER, SCALE of one combiner record at `rec` (sub_003146E4)."""
    g = lambda k: u16(d, rec + 2 * k)
    src = op = 0
    for j in range(3):
        src |= look(SOURCES, g(6 + j), "sub_00307B50") << (4 * j)
        src |= look(SOURCES, g(12 + j), "sub_00307B50") << (16 + 4 * j)
        op |= look(OPS_RGB, g(9 + j), "sub_00409740") << (4 * j)
        op |= look(OPS_ALPHA, g(15 + j), "sub_004097C8") << (12 + 4 * j)
    comb = look(COMBINE_RGB, g(0), "sub_00409640") | \
        look(COMBINE_ALPHA, g(1), "sub_004096C0") << 16
    scale = {1: 0, 2: 1, 4: 2}.get(g(2), 0) | {1: 0, 2: 1, 4: 2}.get(g(3), 0) << 16
    return src, op, comb, scale


def light_words(d, m):
    """A lit material's own lighting words (shaderlist.cpp's light_words(), which names the fields)."""
    unit, mode, sel = u16(d, m + 0xDC) - 0x84C0, u16(d, m + 0xDE) - 0x62C8, u16(d, m + 0xF2)
    d0, scale = d[m + 0xEB] != 0, u32(d, m + 0xF4)
    if unit not in (0, 1, 2) or mode not in (0, 1) or \
            (d0 and (sel not in (0x62A0, 0x62A2) or scale != 0x3F800000)):
        raise Undecoded("lighting: unit 0x%04x, bump mode 0x%04x, D0 %d of input 0x%04x, scale 0x%08x"
                        % (unit + 0x84C0, mode + 0x62C8, d0, sel, scale))
    config0 = 0x80000400 | (d[m + 0xEA] != 0) << 27
    if mode == 1:
        config0 |= 1 << 28 | unit << 22 | (d[m + 0xE0] == 0) << 30
    return [(0x1C3, config0), (0x1C4, 0xFF7EFFFF if d0 else 0xFF7FFFFF),
            (0x1D1, sel - 0x62A0 if d0 else 0), (0x1D2, 0)]


def material_words(d, mats, i, override=False):
    """[(register, value)] for material i of the chunk at `mats` (see the docstring)."""
    count = u32(d, mats + 0x8)
    m = mats + 0xC + MAT_SIZE * i
    recs = mats + 0xC + MAT_SIZE * count
    u32(d, m + MAT_SIZE - 4)
    words = []
    on = d[m] != 0
    words += [(0x08F, 1 if on else 0), (0x1C6, 0 if on else 1)]
    if on:
        words += light_words(d, m)
    stages = struct.unpack_from("<i", d, m + 0x120)[0]
    buf = [0, 0]
    for s in range(6):
        reg = 0x0C0 + 8 * s if s < 4 else 0x0F0 + 8 * (s - 4)
        if s < stages:
            idx = struct.unpack_from("<h", d, m + 0x124 + 2 * s)[0]
            rec = recs + REC_SIZE * idx
            if idx < 0 or rec + REC_SIZE > len(d):
                raise Undecoded("stage %d's record %d is outside the model" % (s, idx))
            src, op, comb, scale = stage_words(rec, d)
            words += [(reg, src), (reg + 1, op), (reg + 2, comb), (reg + 4, scale)]
            if 1 <= s <= 4:
                buf[0] |= (u16(d, rec + 0x8) != NO_BUFFER) << (s - 1)
                buf[1] |= (u16(d, rec + 0xA) != NO_BUFFER) << (s - 1)
        else:
            words += [(reg, 0x0FFF0FFF if s else 0), (reg + 1, 0), (reg + 2, 0),
                      (reg + 3, 0xFFFFFFFF), (reg + 4, 0)]
    words.append((0x0E0, buf[0] << 8 | buf[1] << 12))
    words.append((0x100, 0x00E40100))
    blend = d[m + 0x138] == 1
    if override and d[m + 0x138] == 0:
        # sub_003FAD68 0x003FADD0: the 12 bytes the literal at 0x003FAF34 names, for sub_003141CC
        # enable 1, sources 6, 1, destinations 7, 0, equations 0, colour 0xFFFFFFFF
        words += [(0x101, 0x01760000), (0x103, 0xFFFFFFFF)]
        blend = True
    elif override and not blend:
        raise Undecoded("override with blend byte %d: the parse leaves its record unset"
                        % d[m + 0x138])
    elif blend:
        h = lambda o: u16(d, m + o)
        func = look(BLEND_EQS, h(0x140), "0x004EA360") | \
            look(BLEND_EQS, h(0x148), "0x004EA360") << 8 | \
            look(BLEND_FACTORS, h(0x13C), "0x004EA320") << 16 | \
            look(BLEND_FACTORS, h(0x13E), "0x004EA340") << 20 | \
            look(BLEND_FACTORS, h(0x144), "0x004EA320") << 24 | \
            look(BLEND_FACTORS, h(0x146), "0x004EA340") << 28
        colour = 0
        for k in range(4):
            v = struct.unpack_from("<f", d, m + 0x14C + 4 * k)[0]
            colour |= (vcvt_u32(f32(v * 255.0)) & 0xFF) << (8 * k)
        words += [(0x101, func), (0x103, colour)]
    else:
        words += [(0x101, 0x01010000), (0x103, 0)]
    inv = struct.unpack("<f", struct.pack("<I", F_INV255))[0]
    ref = vcvt_u32(f32(0.5 + f32(f32(d[m + 0x131] * inv) * 255.0)))
    # 0x003FAF10: the s8 at +0x130, or 0 under the override
    enable = 0 if override else struct.unpack_from("<b", d, m + 0x130)[0] & 0xFFFFFFFF
    func = look(COMPARES, u16(d, m + 0x132), "0x004EA36C")
    words.append((0x104, (enable | func << 4 | ref << 8) & 0xFFFFFFFF))
    words.append((0x112, 0xF if blend else 0))
    return words


def model_rows(d):
    """[(material index, words, words under the override)] of one cmb model (CmbRes: +0x28 the
    materials); an Undecoded in place of words that cannot be made."""
    try:
        mats = u32(d, 0x28)
        count = u32(d, mats + 0x8)
        if count > 0x1000 or mats + 0xC + MAT_SIZE * count > len(d):
            raise Undecoded("material count %d does not fit the model" % count)
    except Undecoded as e:
        return [("-", e, e)]
    rows = []
    for i in range(count):
        row = [i]
        for override in (False, True):
            try:
                row.append(material_words(d, mats, i, override))
            except Undecoded as e:
                row.append(e)
        rows.append(tuple(row))
    return rows


def file_models(path, d):
    if path.endswith(".zar"):
        return zar_models(d)
    if path.endswith(".zsi"):
        return zsi_models(d)
    if path.endswith(".cmb"):
        return [("-", d)]
    return []


# --- the RomFS (docs/rom-layout.md, "RomFS": the level-3 image and its four tables) ---------
def romfs_files(rom):
    path, off, size = rom.rsplit(":", 2)
    off, size = int(off, 16), int(size, 16)
    f = open(path, "rb")

    def rd(o, n):
        f.seek(off + o)
        return f.read(n)
    h = struct.unpack("<10I", rd(0, 0x28))
    dm, fm, data = rd(h[3], h[4]), rd(h[7], h[8]), h[9]
    name = lambda b, o, n: b[o:o + n].decode("utf-16le")
    files = []

    def walk(dr, prefix):
        nl, = struct.unpack_from("<I", dm, dr + 0x14)
        full = prefix + name(dm, dr + 0x18, nl) + "/" if dr else "/"
        x, = struct.unpack_from("<I", dm, dr + 0xC)
        while x != 0xFFFFFFFF:
            nx, do, ds = struct.unpack_from("<IQQ", fm, x + 4)
            fl, = struct.unpack_from("<I", fm, x + 0x1C)
            files.append((full + name(fm, x + 0x20, fl), data + do, ds))
            x = nx
        c, = struct.unpack_from("<I", dm, dr + 0x8)
        while c != 0xFFFFFFFF:
            walk(c, full)
            c, = struct.unpack_from("<I", dm, c + 0x4)
    walk(0, "")
    return files, rd


# --- judging ----------------------------------------------------------------------------------
def judge(build, keyed):
    """[(key, words)] -> {key: verdict} through material-judge (one line per material)."""
    exe = os.path.join(build, "material-judge")
    if not os.path.exists(exe):
        die("missing " + exe + " (cmake --build build --target material-judge)")
    text = "".join(" ".join("%03x:%08x" % w for w in words) + "\n" for _, words in keyed)
    out = subprocess.run([exe], input=text, capture_output=True, text=True)
    lines = out.stdout.splitlines()
    if out.returncode != 0 or len(lines) != len(keyed):
        die("material-judge failed (exit %d, %d of %d lines): %s"
            % (out.returncode, len(lines), len(keyed), out.stderr.strip()))
    return {k: v for (k, _), v in zip(keyed, lines)}


def rows_of(build, sources):
    """sources: [(archive, bytes)] -> [(archive, model, material, verdict, override verdict)]."""
    pending, rows = [], []
    for archive, d in sources:
        try:
            models = file_models(archive, d)
        except (struct.error, ValueError, IndexError) as e:
            rows.append([archive, "-", "-", "UNDECODED archive: %s" % e, "-"])
            continue
        for model, md in models:
            for i, *variants in model_rows(md):
                row = [archive, model, str(i)]
                for k, w in enumerate(variants):
                    if isinstance(w, Undecoded):
                        row.append("UNDECODED %s" % w)
                    else:
                        pending.append(((archive, model, str(i), k), w))
                        row.append(None)
                rows.append(row)
    verdicts = judge(build, pending) if pending else {}
    for r in rows:
        for k in range(2):
            if r[3 + k] is None:
                r[3 + k] = verdicts[(r[0], r[1], r[2], k)]
    return [tuple(r) for r in rows]


def env_paths():
    build = os.environ.get("BUILD", os.path.join(ROOT, "build"))
    name = "Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci"
    rom = os.environ.get("ROM", os.path.join(ROOT, name) + ":0x2fd800:0x1c00c3f0")
    have_range = re.search(r":[0-9][0-9a-fA-FxX]*:[0-9][0-9a-fA-FxX]*$", rom) is not None
    path = rom.rsplit(":", 2)[0] if have_range else rom
    if not os.path.isfile(path):
        common = subprocess.run(["git", "-C", ROOT, "rev-parse", "--path-format=absolute",
                                 "--git-common-dir"], capture_output=True, text=True).stdout.strip()
        main = os.path.dirname(common) if common else ROOT
        path = os.path.join(main, os.path.basename(path))
        rom = path + (rom[len(rom.rsplit(":", 2)[0]):] if have_range else "")
    if not os.path.isfile(path):
        die("no ROM at " + path + " (set ROM=<file>[:<offset>:<size>])")
    if not have_range:   # the range of a plain file: romtool romfs-range, as tools/rom-range.sh
        r = subprocess.run(["sh", os.path.join(ROOT, "tools/rom-range.sh"), rom],
                           capture_output=True, text=True,
                           env=dict(os.environ, ROMTOOL=os.path.join(build, "romtool")))
        if r.returncode != 0:
            die(r.stderr.strip())
        rom = r.stdout.strip()
    return build, rom


def cmd_run(work, only):
    build, rom = env_paths()
    files, rd = romfs_files(rom)
    os.makedirs(work, exist_ok=True)
    sources = [(p, rd(o, s)) for p, o, s in files
               if p.endswith((".zar", ".zsi", ".cmb")) and (only is None or only in p)]
    rows = rows_of(build, sources)
    with open(os.path.join(work, "materials.tsv"), "w") as f:
        f.write("archive\tmodel\tmaterial\tverdict\toverride\n")
        for r in rows:
            f.write("\t".join(r) + "\n")
    models = {r[:2] for r in rows if r[2] != "-"}
    magic = sum(1 for archive, d in sources for _, md in file_models(archive, d)
                if md[:4] == b"cmb ")
    print("files %d models %d (%d with the bytes 'cmb ' first) materials %d undecoded %d"
          % (len(files), len(models), magic, len(rows),
             sum(r[3].startswith("UNDECODED") or r[4].startswith("UNDECODED") for r in rows)))


def cmd_words(out):
    """Every row's register words, one line per variant (n: the material's own state, o: under
    the override flag), in the walk's order:
      <archive> TAB <model> TAB <material or -> TAB <n|o> TAB <id>:<value> ... | UNDECODED <why>
    then `walk: files .. archives .. models .. materials .. undecoded .. (variants ..)`, the
    format of tools/shader-list.cpp --words, which tests/rom/checks/shader-list.sh compares with
    this. ROM-derived: <out> belongs under build/."""
    build, rom = env_paths()
    files, rd = romfs_files(rom)
    archives = models = rows = undecoded = variants = 0
    with open(out, "w") as f:
        def put(archive, model, i, k, w):
            text = "UNDECODED %s" % w if isinstance(w, Undecoded) else \
                " ".join("%03x:%08x" % x for x in w)
            f.write("%s\t%s\t%s\t%s\t%s\n" % (archive, model, i, k, text))
        for p, o, s in files:
            if not p.endswith((".zar", ".zsi", ".cmb")):
                continue
            archives += 1
            d = rd(o, s)
            try:
                found = file_models(p, d)
            except (struct.error, ValueError, IndexError) as e:
                found = None
                rows, undecoded, variants = rows + 1, undecoded + 1, variants + 2
                for k in "no":
                    put(p, "-", "-", k, Undecoded("archive: %s" % e))
            for model, md in found or []:
                mrows = model_rows(md)
                models += any(r[0] != "-" for r in mrows)
                for i, *ws in mrows:
                    rows += 1
                    bad = sum(isinstance(w, Undecoded) for w in ws)
                    undecoded, variants = undecoded + (bad > 0), variants + bad
                    for k, w in zip("no", ws):
                        put(p, model, i, k, w)
    print("walk: files %d archives %d models %d materials %d undecoded %d (variants %d)"
          % (len(files), archives, models, rows, undecoded, variants))


def cmd_report(work):
    path = os.path.join(work, "materials.tsv")
    if not os.path.exists(path):
        die("no " + path)
    rows = []
    with open(path) as f:
        next(f)
        for line in f:
            rows.append(line.rstrip("\n").split("\t"))
    for title, col in (("material", 3), ("override", 4)):
        groups = {}
        for r in rows:
            groups.setdefault(r[col], []).append(r)
        print("# %s (%d materials)" % (title, len(rows)))
        for v, rs in sorted(groups.items(), key=lambda kv: (kv[0] == "OK", -len(kv[1]), kv[0])):
            ex = "; ".join("%s %s #%s" % tuple(r[:3]) for r in rs[:3])
            print("%s\tmaterials %d\tarchives %d\t%s" % (v, len(rs), len({r[0] for r in rs}), ex))


def main():
    a = sys.argv[1:]
    if len(a) >= 2 and a[0] == "run":
        only = a[3] if len(a) == 4 and a[2] == "--only" else None
        if len(a) not in (2, 4) or (len(a) == 4 and only is None):
            die(USAGE)
        return cmd_run(a[1], only)
    if len(a) == 2 and a[0] == "report":
        return cmd_report(a[1])
    if len(a) == 2 and a[0] == "words":
        return cmd_words(a[1])
    if len(a) in (2, 3) and a[0] == "file":
        with open(a[1], "rb") as f:
            d = f.read()
        build = os.environ.get("BUILD", os.path.join(ROOT, "build"))
        name = a[2] if len(a) == 3 else a[1]
        for r in rows_of(build, [(name, d)]):
            print("\t".join(r))
        return 0
    die(USAGE)


if __name__ == "__main__":
    sys.exit(main())
