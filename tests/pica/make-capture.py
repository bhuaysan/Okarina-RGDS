#!/usr/bin/env python3
"""Write a synthetic --capture recording (docs/pica-capture.md, version 1) for pica-replay's
tests, and print what `pica-replay replay` must print for it.

  make-capture.py DIR KIND

KIND is one of the recordings below. Every byte is made up here (command lists we wrote, memory
filled with a counter), never taken from the game (AGENTS.md section 1). The expected output is
computed here, apart from runtime/pica/replay: the memory line from our own image of VRAM and the
linear heap after applying every MEMORY record in order, then the last line.

  end        4 frames that replay to "pica: END after 4 frames"
  draw       the same, and frame 2's list flushes and invalidates the framebuffer, then sets up
             and draws one triangle of a vertex array in VRAM with 16-bit indices in the linear
             heap (DRAWELEMENTS, card 068-b) with a vertex program we wrote (card 070-b), whose
             combiner (stages of zeros) reads no texture (frame 0 enabled unit 0) and which stops
             at COLOR_OPERATION, zero: a logic op (card 072-b)
  triangle   the same as end, and frame 2 draws two triangles into the bottom screen's buffer
             (card 072-b): one in the vertices' colours, one in a combiner constant, over a
             background we filled; frame 3 transfers it and loads the framebuffer info; also
             writes DIR/want-bottom.png, the bottom screen at the end of frame 3 as computed here
             (each pixel centre inside or outside, the colours interpolated), for `pica-replay
             replay DIR 3 DIR/top.png DIR/bottom.png`. The memory line is not computed: GL's
             interpolation is compared through the PNG, with a tolerance
  fragment   the same as triangle, with seven overlapping triangles in constant colours that
             exercise the fragment operations (card 075): the depth test and write, blending
             with the game's kinds of factors and BLEND_COLOR, the alpha test keeping and
             discarding a triangle, the colour write mask; DIR/want-bottom.png as computed here
  transfer   the same, and frame 1 sends a DisplayTransfer of a kind not implemented (flipped)
  screens    the same, and frame 1 sends the game's three kinds of DisplayTransfer (2x1 downscale,
             crop, plain) from tiled buffers we filled, with framebuffer info for both screens;
             also writes DIR/want-top.png and DIR/want-bottom.png, the screens at the end of
             frame 1, for `pica-replay replay DIR 1 DIR/top.png DIR/bottom.png`
  fbinfo     the same as screens, with a top-screen format that is not implemented
  outside    the same, and frame 1 flushes memory outside VRAM and the linear heap
  bad-header, bad-offset, bad-type, cut, bad-list, missing
             malformed recordings, each refused with the named FAIL line printed
"""
import os
import struct
import sys
import zlib

GX, LIST, MEMORY, FBINFO = 1, 2, 3, 4
VRAM, VRAM_SIZE = 0x1F000000, 0x600000
LINEAR, LINEAR_SIZE = 0x14000000, 0x08000000
FIN = (0x12345678, 0x000F0010)  # GPUREG_FINALIZE, mask 0xF


def words(*w):
    return struct.pack('<%dI' % len(w), *w)


def counter(n, seed):
    return bytes((i * 13 + seed) & 0xFF for i in range(n))


def gx(*w):
    return (GX, words(*(list(w) + [0] * (8 - len(w)))))


def record(kind, body):
    return struct.pack('<II', kind, 8 + len(body)) + body


def ranged(kind, addr, data):
    pad = (4 - len(data) % 4) % 4
    return (kind, struct.pack('<II', addr, len(data)) + data + bytes(pad))


TOP_IN, BOTTOM_IN = VRAM + 0x10000, VRAM + 0x100000
TOP_OUT, CROP_OUT, BOTTOM_OUT = LINEAR + 0x100000, LINEAR + 0x200000, LINEAR + 0x300000


def tiled_index(x, y, w):
    """8x8 tiles along the first axis, x and y bits interleaved inside a tile, x first (gbatek
    "3DS Video Texture Swizzling"); written here apart from runtime/pica."""
    m = 0
    for bit in range(3):
        m |= ((x >> bit) & 1) << (2 * bit) | ((y >> bit) & 1) << (2 * bit + 1)
    return ((y // 8) * (w // 8) + x // 8) * 64 + m


def tiled(w, h, pixel):
    """A tiled RGBA8 buffer: pixel(x, y) gives R, G, B, stored as the bytes A, B, G, R."""
    out = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            r, g, b = pixel(x, y)
            i = 4 * tiled_index(x, y, w)
            out[i:i + 4] = bytes((0x77, b, g, r))
    return bytes(out)


def screens_frame(kind):
    """Frame 1 of 'screens' and 'fbinfo'. In each pair of top pixels along the first axis every
    channel has two values of the same parity, so that the downscale's mean needs no rounding."""
    top = tiled(480, 400, lambda x, y: ((x - (x & 1) + 2 * (x & 1)) & 0xFF, (3 * y) & 0xFF,
                                        (4 * x + y) & 0xFF))
    bottom = tiled(240, 320, lambda x, y: (x & 0xFF, y & 0xFF, (x ^ y) & 0xFF))
    top_format = 0x122 if kind == 'fbinfo' else 0x121
    info = words(0x100, 0, TOP_OUT, TOP_OUT, 0x2D0, top_format, 0, 0, *[0] * 8,
                 0x100, 0, BOTTOM_OUT, 0, 0x2D0, 0x101, 0, 0, *[0] * 8)
    return [ranged(MEMORY, TOP_IN, top), ranged(MEMORY, BOTTOM_IN, bottom),
            gx(0x01000103, TOP_IN, TOP_OUT, 400 << 16 | 480, 400 << 16 | 480, 0x01001000),
            (FBINFO, info),
            gx(0x01000103, TOP_IN, CROP_OUT, 400 << 16 | 480, 400 << 16 | 240, 0x1004),
            (FBINFO, info),
            gx(0x01000103, BOTTOM_IN, BOTTOM_OUT, 320 << 16 | 240, 320 << 16 | 240, 0x1000),
            (FBINFO, info), (FBINFO, info)]


# The draw of 'draw' (card 068-b), as (register, value) writes with mask 0xF: a 16x16 RGBA8 and
# D24S8 framebuffer at physical 0x18001000 and 0x18002000; a triangle list (PRIMITIVE_CONFIG
# 0x306, GEOSTAGE bit 8) of 3 16-bit indices at physical 0x20000400 (the linear heap's 0x400:
# base 0x18000000 plus 0x08000400); attribute 0 float x3 and 1 unsigned byte x4 in buffer 0 at
# 0x18003000 (stride 16), attribute 2 fixed (1.0, -2.0, 0.5, 0.0 in float24, three DATA words);
# v0-v2 in order; no culling; a 16x16 viewport; the depth map scale -1; DEPTH_COLOR_MASK 0x1F41;
# the vertex program MOV o0, v0; MOV o1, v1; END (operand descriptor 0: mask xyzw, selector
# .xyzw), entry 0, o0 the position and o1 the colour (card 070-b);
# FLUSH and INVALIDATE, RESTART_PRIMITIVE, then DRAWELEMENTS, VTX_FUNC and FLUSH.
DRAW = [(0x117, 0x2), (0x116, 0x3), (0x11B, 0), (0x11E, 0x0100F010), (0x06E, 0x0100F010),
        (0x11D, 0x18001000 >> 3), (0x11C, 0x18002000 >> 3), (0x112, 0xF), (0x113, 0xF),
        (0x114, 0x2), (0x115, 0x2), (0x25E, 0x306), (0x229, 0x100), (0x253, 0x100),
        (0x227, 0x88000400), (0x228, 3), (0x200, 0x18000000 >> 3), (0x201, 0xDB),
        (0x202, 0x20040000), (0x242, 2), (0x2B9, 0xA0000002), (0x203, 0x3000), (0x204, 0x10),
        (0x205, 0x20100000), (0x2BB, 0x210), (0x232, 2), (0x233, 0x3E), (0x234, 0xC000),
        (0x235, 0x3F0000), (0x041, 0x420000), (0x043, 0x420000), (0x04C, 1), (0x04D, 0xBF0000),
        (0x06D, 1), (0x107, 0x1F41), (0x2CB, 0), (0x2CC, 0x4C000000), (0x2CC, 0x4C201000),
        (0x2CC, 0x88000000), (0x2D5, 0), (0x2D6, 0x36F), (0x2BA, 0x7FFF0000), (0x2B0, 0x7FFF0000),
        (0x04F, 2), (0x050, 0x03020100), (0x051, 0x0B0A0908), (0x2BD, 3), (0x111, 1), (0x110, 1),
        (0x25F, 1), (0x22F, 1), (0x231, 1), (0x111, 1)]


def f24(v):
    """A float as float1.7.16 (pica.h f24: sign 23, exponent 16-22 biased by 63, mantissa 0-15)."""
    if v == 0:
        return 0
    s, v = (1 << 23 if v < 0 else 0), abs(v)
    e = 0
    while v >= 2 ** (e + 1):
        e += 1
    while v < 2 ** e:
        e -= 1
    m = round((v / 2 ** e - 1) * 65536)
    assert m < 65536 and (1 + m / 65536) * 2 ** e == v, v
    return s | (e + 63) << 16 | m


# The draws of 'triangle', into the bottom screen's 240x320 buffer at BOTTOM_IN (physical
# 0x18100000; depth at 0x18200000, neither tested nor written): two triangle lists of 3 16-bit
# indices each in the linear heap's 0x500 and 0x506; vertices in VRAM's 0x4000, float x4 position
# (v0) and float x4 colour (v1), stride 32; the vertex program MOV o0, v0; MOV o1, v1; END with
# o0 the position and o1 the colour; a 240x320 viewport; the colour operation a blend of One and
# Zero (the source unchanged), no alpha test, no fog; stages 1-5 passing the previous on. The
# first draw's stage 0 replaces with the primary colour, the second's with its constant.
# The vertices in window coordinates, on the 1/8 grid, and the colours of the first triangle's.
TRI_VERTICES = [(24.125, 16.125, 1, 0, 0), (204.125, 64.125, 0, 1, 0), (84.125, 296.125, 0, 0, 1),
                (132.125, 128.125, 1, 1, 1), (228.125, 208.125, 1, 1, 1), (144.125, 312.125, 1, 1, 1)]
TRI_CONSTANT = 0xFF2080E0  # R 0xE0, G 0x80, B 0x20, A 0xFF
TRI_SETUP = [(0x117, 0x2), (0x116, 0x3), (0x11B, 0), (0x11E, 0x0113F0F0), (0x06E, 0x0113F0F0),
             (0x11D, 0x18100000 >> 3), (0x11C, 0x18200000 >> 3), (0x112, 0xF), (0x113, 0xF),
             (0x114, 0), (0x115, 0), (0x25E, 0x306), (0x229, 0x100), (0x253, 0x100),
             (0x228, 3), (0x200, 0x18000000 >> 3), (0x201, 0xFF), (0x202, 0x10000000),
             (0x242, 1), (0x2B9, 0xA0000001), (0x203, 0x4000), (0x204, 0x10), (0x205, 0x20200000),
             (0x2BB, 0x10), (0x041, f24(120)), (0x043, f24(160)), (0x04C, 0), (0x06D, 1),
             (0x107, 0x0F00), (0x100, 0x00E40100), (0x101, 0x01010000), (0x2CB, 0),
             (0x2CC, 0x4C000000), (0x2CC, 0x4C201000), (0x2CC, 0x88000000), (0x2D5, 0),
             (0x2D6, 0x36F), (0x2BA, 0x7FFF0000), (0x2B0, 0x7FFF0000), (0x04F, 2),
             (0x050, 0x03020100), (0x051, 0x0B0A0908), (0x2BD, 3)] + \
            [(0x0C0 + 8 * i if i < 4 else 0x0F0 + 8 * (i - 4), 0x0FFF0FFF) for i in range(1, 6)] + \
            [(0x0C0, 0x0EE00EE0), (0x227, 0x88000500), (0x25F, 1), (0x22F, 1), (0x231, 1),
             (0x0C0, 0x0EEE0EEE), (0x0C3, TRI_CONSTANT), (0x227, 0x88000506), (0x25F, 1),
             (0x22F, 1), (0x231, 1), (0x111, 1)]


def rasterize(vram):
    """The two triangles of 'triangle' into the bottom buffer in vram, apart from runtime/pica:
    pixel (x, y) is covered when its centre (x + 0.5, y + 0.5) is inside. The vertices lie on the
    1/8 grid, which a rasterizer's subpixel grid (1/256 on llvmpipe) holds exactly, and no centre
    lies on an edge (checked here in eighths, as integers), so no rule for edges is needed.
    The colour is the vertices' interpolated linearly (w is 1), or the constant; stored A, B, G, R."""
    const = [(TRI_CONSTANT >> s & 0xFF) / 255 for s in (0, 8, 16, 24)]
    for t in range(2):
        v = [(int(8 * x), int(8 * y), (r, g, b, 1.0)) for x, y, r, g, b in TRI_VERTICES[3 * t:3 * t + 3]]
        area = (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) - (v[2][0] - v[0][0]) * (v[1][1] - v[0][1])
        for y in range(320):
            for x in range(240):
                px, py = 8 * x + 4, 8 * y + 4
                w = []
                for i in range(3):
                    a, b = v[(i + 1) % 3], v[(i + 2) % 3]
                    e = (b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0])
                    assert e != 0, (t, x, y)
                    w.append(e / area)
                if min(w) < 0:
                    continue
                c = const if t == 1 else [sum(w[i] * v[i][2][k] for i in range(3)) for k in range(4)]
                o = BOTTOM_IN - VRAM + 4 * tiled_index(x, y, 240)
                vram[o:o + 4] = bytes(min(255, int(c[k] * 255 + 0.5)) for k in (3, 2, 1, 0))


# The draws of 'fragment' (card 075), into the same buffers as 'triangle' with the depth buffer
# read and written (D24S8 at 0x18200000, all zero: depth 0) and the depth map off (depth = -z / w,
# A135). Stage 0 replaces with its constant, stages 1-5 pass it on. Each draw: its three
# vertices (window coordinates on the 1/8 grid), z, the constant (R, G, B, A bytes),
# DEPTH_COLOR_MASK, BLEND_FUNC, BLEND_COLOR and FRAGOP_ALPHA_TEST:
#   1 red, depth test Greater with write (0.5 over 0)
#   2 green behind it, at depth 0.25: hidden where 1 lies
#   3 blue, alpha 0x40, blended source alpha, one minus source alpha (One, Zero on alpha), no
#     depth test or write
#   4 grey, alpha 0x66, the alpha test Greater than 0x65 (kept), blended destination colour,
#     Zero (a multiply), only red and alpha written
#   5 yellow, alpha 0x66, the alpha test Greater than 0x66 (discarded), depth written at 0.9
#   6 white at depth 0.1, Greater with write, over 5: drawn where 5 would have left 0.9 only
#     because 5 was discarded; hidden where 1 or 2 lie
#   7 source colour, constant alpha (BLEND_COLOR alpha 0x40) on RGB, source alpha, One on alpha
FRAG_DRAWS = [
    (((16.125, 24.125), (200.125, 40.125), (60.125, 280.125)), -0.5, (0xE0, 0x20, 0x20, 0xFF),
     0x1F61, 0x01010000, 0, 0),
    (((100.125, 8.125), (232.125, 150.125), (120.125, 300.125)), -0.25, (0x20, 0xE0, 0x20, 0xFF),
     0x1F61, 0x01010000, 0, 0),
    (((8.125, 160.125), (180.125, 120.125), (140.125, 316.125)), -0.5, (0x20, 0x20, 0xE0, 0x40),
     0x0F00, 0x01760000, 0, 0),
    (((30.125, 100.125), (220.125, 90.125), (110.125, 210.125)), -0.5, (0xC0, 0xC0, 0xC0, 0x66),
     0x0900, 0x01040000, 0, 0x6561),
    (((150.125, 200.125), (236.125, 230.125), (170.125, 318.125)), -0.9, (0xE0, 0xE0, 0x20, 0x66),
     0x1F00, 0x01010000, 0, 0x6661),
    (((130.125, 180.125), (238.125, 190.125), (200.125, 319.125)), -0.1, (0xF0, 0xF0, 0xF0, 0xFF),
     0x1F61, 0x01010000, 0, 0),
    (((4.125, 4.125), (90.125, 12.125), (20.125, 90.125)), -0.5, (0x80, 0x40, 0xC0, 0xFF),
     0x0F00, 0x16C20000, 0x40FFFFFF, 0),
]
FRAG_SETUP = [(r, 2 if r in (0x114, 0x115) else v) for r, v in TRI_SETUP[:TRI_SETUP.index((0x2BD, 3)) + 6]] + \
             [(0x0C0, 0x0EEE0EEE)] + \
             [w for t, (_, _, c, mask, blend, colour, alpha) in enumerate(FRAG_DRAWS)
              for w in ((0x0C3, c[3] << 24 | c[2] << 16 | c[1] << 8 | c[0]), (0x107, mask),
                        (0x101, blend), (0x103, colour), (0x104, alpha),
                        (0x227, 0x88000500 + 6 * t), (0x25F, 1), (0x22F, 1), (0x231, 1))] + \
             [(0x111, 1)]


def blend_factor(fn, src, dst, const):
    """BLEND_FUNC's function values 0-13 by their names (3dbrew), per channel of R, G, B, A."""
    return [[0] * 4, [1] * 4, src, [1 - x for x in src], dst, [1 - x for x in dst], [src[3]] * 4,
            [1 - src[3]] * 4, [dst[3]] * 4, [1 - dst[3]] * 4, const, [1 - x for x in const],
            [const[3]] * 4, [1 - const[3]] * 4][fn]


def compare(fn, a, b):
    """The functions of DEPTH_COLOR_MASK and FRAGOP_ALPHA_TEST: 0 never ... 7 greater or equal."""
    return [False, True, a == b, a != b, a < b, a <= b, a > b, a >= b][fn]


def fragment_raster(vram):
    """The draws of 'fragment' into the bottom buffer in vram, apart from runtime/pica: per pixel
    centre inside a triangle (as rasterize()), the alpha test on the constant's alpha byte, the
    depth test against the depth the earlier draws wrote (exact here: every depth is a multiple of
    1/20 and no two compare equal), the depth write, the blend in 0..1 with the destination as
    its byte / 255, rounded to a byte, and the colour write mask."""
    depth = [[0.0] * 240 for _ in range(320)]
    for t, (verts, z, c, mask, blend, colour, alpha) in enumerate(FRAG_DRAWS):
        v = [(int(8 * x), int(8 * y)) for x, y in verts]
        area = (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) - (v[2][0] - v[0][0]) * (v[1][1] - v[0][1])
        src = [x / 255 for x in c]
        const = [(colour >> s & 0xFF) / 255 for s in (0, 8, 16, 24)]
        if alpha & 1 and not compare(alpha >> 4 & 7, c[3], alpha >> 8 & 0xFF):
            continue  # the alpha test fails at every pixel of a constant colour
        for y in range(320):
            for x in range(240):
                px, py = 8 * x + 4, 8 * y + 4
                inside = True
                for i in range(3):
                    a, b = v[(i + 1) % 3], v[(i + 2) % 3]
                    e = (b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0])
                    assert e != 0, (t, x, y)
                    inside = inside and e / area > 0
                if not inside:
                    continue
                d = -z
                if mask & 1 and not compare(mask >> 4 & 7, d, depth[y][x]):
                    continue
                if mask >> 12 & 1:
                    depth[y][x] = d
                o = BOTTOM_IN - VRAM + 4 * tiled_index(x, y, 240)
                dst = [vram[o + 3] / 255, vram[o + 2] / 255, vram[o + 1] / 255, vram[o] / 255]
                out = list(src)
                if blend != 0x01010000:
                    fs = [blend_factor(blend >> 16 & 0xF, src, dst, const),
                          blend_factor(blend >> 24 & 0xF, src, dst, const)]
                    fd = [blend_factor(blend >> 20 & 0xF, src, dst, const),
                          blend_factor(blend >> 28 & 0xF, src, dst, const)]
                    out = [min(1, src[k] * fs[k // 3][k] + dst[k] * fd[k // 3][k]) for k in range(4)]
                for k in range(4):
                    if mask >> (8 + k) & 1:
                        vram[o + 3 - k] = min(255, int(out[k] * 255 + 0.5))


def frames(kind):
    """The frames, each a list of (type, payload) records, before any breakage."""
    L, V = LINEAR, VRAM
    list_a = words(0x00000001, 0x000F0080, *FIN)  # TEXUNIT_CONFIG = 1, then FINALIZE
    # VIEWPORT_WIDTH .. VIEWPORT_INVH (0x041-0x044) consecutively, then FINALIZE.
    list_b = words(0x11, 0x803F0041, 0x22, 0x33, 0x44, 0, *FIN)
    if kind == 'draw':
        list_b = words(*[w for reg, value in DRAW for w in (value, 0x000F0000 | reg)], *FIN)
    fb = words(*[0xFB000000 | i for i in range(32)])
    f0 = [ranged(MEMORY, L + 0x80, counter(0x21, 1)),               # FlushDataCache, odd size
          gx(0x01000100, L, V + 0x100, 0x40, 0, 0, 0, 1),            # RequestDMA
          ranged(MEMORY, V + 0x100, counter(0x40, 2)),              #   what landed in VRAM
          gx(0x01000105, L + 0x100, 0x10, L + 0x40, 6),              # FlushCacheRegions
          ranged(MEMORY, L + 0x100, list_a),
          ranged(MEMORY, L + 0x40, counter(6, 3)),
          gx(0x01000101, L + 0x100, 0x10),                           # ProcessCommandList
          ranged(MEMORY, V + 0x5FFFF0, counter(0x10, 4)),            #   a record between, in order
          ranged(LIST, L + 0x100, list_a),
          (FBINFO, fb)]
    f1 = [(FBINFO, fb)]
    if kind == 'transfer':
        f1 = [gx(0x01000103, V, L + 0x1000, 16 << 16 | 64, 16 << 16 | 64, 0x1001), (FBINFO, fb), (FBINFO, fb)]
    if kind in ('screens', 'fbinfo'):
        f1 = screens_frame(kind)
    if kind == 'outside':
        f1 = [ranged(MEMORY, 0x08000000, counter(8, 5)), (FBINFO, fb)]
    f2 = [ranged(MEMORY, L + 0x80, counter(0x10, 6)),               # overwrites part of frame 0's
          *([ranged(MEMORY, V + 0x3000, counter(0x80, 8)),          # 'draw': 8 vertices,
             ranged(MEMORY, L + 0x400, words(0x00060005, 0x0007))]  #   indices 5, 6, 7
            if kind == 'draw' else []),
          gx(0x01000105, L + 0x200, len(list_b)),
          ranged(MEMORY, L + 0x200, list_b),
          gx(0x01000101, L + 0x200, len(list_b)),
          ranged(LIST, L + 0x200, list_b),
          ranged(MEMORY, L + LINEAR_SIZE - 4, counter(4, 7)),       # the heap's last word
          (FBINFO, fb)]
    f3 = [(FBINFO, fb)]
    if kind in ('triangle', 'fragment'):
        setup = TRI_SETUP if kind == 'triangle' else FRAG_SETUP
        tri = words(*[w for reg, value in setup for w in (value, 0x000F0000 | reg)], *FIN)
        verts = b''.join(struct.pack('<8f', x / 120 - 1, y / 160 - 1, -0.5, 1, r, g, b, 1)
                         for x, y, r, g, b in TRI_VERTICES)
        indices = words(0x00010000, 0x00030002, 0x00050004, 0)
        if kind == 'fragment':
            verts = b''.join(struct.pack('<8f', x / 120 - 1, y / 160 - 1, z, 1, 0, 0, 0, 1)
                             for vs, z, *_ in FRAG_DRAWS for x, y in vs)
            n = 3 * len(FRAG_DRAWS)
            indices = struct.pack('<%dH' % (n + 1), *range(n), 0)
        f2 = [ranged(MEMORY, BOTTOM_IN, tiled(240, 320, lambda x, y: (0x10, 0x20, 0x30))),
              ranged(MEMORY, V + 0x4000, verts),
              ranged(MEMORY, L + 0x500, indices),
              gx(0x01000105, L + 0x600, len(tri)),
              ranged(MEMORY, L + 0x600, tri),
              gx(0x01000101, L + 0x600, len(tri)),
              ranged(LIST, L + 0x600, tri),
              (FBINFO, fb)]
        info = words(0x100, 0, TOP_OUT, TOP_OUT, 0x2D0, 0x121, 0, 0, *[0] * 8,
                     0x100, 0, BOTTOM_OUT, 0, 0x2D0, 0x101, 0, 0, *[0] * 8)
        f3 = [gx(0x01000103, BOTTOM_IN, BOTTOM_OUT, 320 << 16 | 240, 320 << 16 | 240, 0x1000),
              (FBINFO, info), (FBINFO, info)]
    return [f0, f1, f2, f3]


def write(directory, fr, kind):
    data, index = bytearray(b'PICACAP\0' + words(1, 16)), bytearray(b'PICAIDX\0' + words(1, 16))
    for k, records in enumerate(fr):
        body = b''.join(record(t, p) for t, p in records)
        if kind == 'bad-type' and k == 2:
            body = record(9, b'') + body
        if kind == 'cut' and k == 1:  # the FBINFO's size runs 4 bytes past the frame
            body = struct.pack('<II', FBINFO, 8 + 0x84) + body[8:]
        count = len(records) + (1 if kind == 'bad-type' and k == 2 else 0)
        frame = words(0x4D415246, k, 16 + len(body), count) + body
        offset = len(data) + (4 if kind == 'bad-offset' and k == 3 else 0)
        index += words(k, len(frame), offset & 0xFFFFFFFF, offset >> 32)
        data += frame
    if kind == 'bad-header':
        data[8:12] = words(2)
    os.makedirs(directory, exist_ok=True)
    open(os.path.join(directory, 'capture.bin'), 'wb').write(data)
    open(os.path.join(directory, 'index.bin'), 'wb').write(index)


def transfer(mem, w):
    """A DisplayTransfer of the three kinds the recordings send: tiled RGBA8 to linear RGB8 (bytes
    B, G, R), with crop (the first out_w pixels of each row) or 2x1 downscale (the mean)."""
    in_w, in_h, out_w = w[3] & 0xFFFF, w[3] >> 16, w[4] & 0xFFFF
    half = (w[5] >> 24 & 3) == 1
    ow = out_w // 2 if half else out_w
    src, dst = mem(w[1]), mem(w[2])
    for y in range(in_h):
        for x in range(ow):
            a = src[0][src[1] + 4 * tiled_index(2 * x if half else x, y, in_w):][1:4]
            b = src[0][src[1] + 4 * tiled_index(2 * x + 1, y, in_w):][1:4] if half else a
            o = dst[1] + 3 * (y * ow + x)
            dst[0][o:o + 3] = bytes((p + q) // 2 for p, q in zip(a, b))


def png(path, width, height, rgb, at):
    """An 8-bit RGBA PNG (zlib level 0, as tests/pica/make-png.py) of rows of RGB8 bytes B, G, R."""
    raw = b''.join(b'\0' + b''.join(bytes((rgb[at + 3 * (y * width + x) + 2], rgb[at + 3 * (y * width + x) + 1],
                                            rgb[at + 3 * (y * width + x)], 255)) for x in range(width))
                   for y in range(height))

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))

    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(raw, 0)) + chunk(b'IEND', b''))


def expected(fr, kind, directory):
    fails = {
        'bad-header': 'capture.bin: the header is not "PICACAP", version 1, first frame at 16',
        'bad-offset': 'frame 3: index offset 0x%X, the frame before ends at 0x%X',
        'bad-type': 'frame 2 record 0: unknown type 9',
        'cut': 'frame 1 record 0: size 140',
        'bad-list': 'frame 2 record 4: LIST 0x14000208+0x20, but GX ProcessCommandList names LIST 0x14000200+0x20',
        'missing': 'frame 2 record 2: GX FlushCacheRegions is not followed by the records it causes',
    }
    if kind in fails:
        line = fails[kind]
        if kind == 'bad-offset':
            end = 16 + sum(16 + sum(8 + len(p) for _, p in f) for f in fr[:3])
            line = line % (end + 4, end)
        return 'pica-replay: FAIL %s\n' % line
    vram, linear = bytearray(VRAM_SIZE), bytearray(LINEAR_SIZE)
    mem = lambda a: (vram, a - VRAM) if VRAM <= a < VRAM + VRAM_SIZE else (linear, a - LINEAR)
    last, shots, pending = 'pica: END after %d frames' % len(fr), '', False
    for k, records in enumerate(fr):
        for t, p in records:
            if t == MEMORY:
                addr, n = struct.unpack_from('<II', p)
                if VRAM <= addr and addr + n <= VRAM + VRAM_SIZE:
                    vram[addr - VRAM:addr - VRAM + n] = p[8:8 + n]
                elif LINEAR <= addr and addr + n <= LINEAR + LINEAR_SIZE:
                    linear[addr - LINEAR:addr - LINEAR + n] = p[8:8 + n]
                else:
                    last = 'pica: STOP MEMORY 0x%08X+0x%X outside VRAM and the linear heap frame %d' % (addr, n, k)
            elif t == GX and struct.unpack_from('<I', p)[0] & 0xFF == 3:
                w = struct.unpack_from('<8I', p)
                if w[5] in (0x1000, 0x1004, 0x01001000):
                    transfer(mem, w)
                    pending = True  # the FBINFO that follows loads the screens
                else:
                    last = 'pica: STOP GX DisplayTransfer %dx%d to %dx%d flags 0x%08X frame %d' % (
                        w[3] & 0xFFFF, w[3] >> 16, w[4] & 0xFFFF, w[4] >> 16, w[5], k)
            elif t == FBINFO and pending:
                pending = False
                if struct.unpack_from('<I', p, 20)[0] != 0x121:
                    last = 'pica: STOP FBINFO top format 0x%08X frame %d' % (struct.unpack_from('<I', p, 20)[0], k)
            elif t == LIST and kind == 'draw' and k == 2:
                last = 'pica: STOP COLOR_OPERATION (0x100) frame 2'
            elif t == LIST and kind == 'triangle' and k == 2:
                rasterize(vram)
            elif t == LIST and kind == 'fragment' and k == 2:
                fragment_raster(vram)
            if last.startswith('pica: STOP'):
                break
        if last.startswith('pica: STOP'):
            break
        if (kind, k) in (('screens', 1), ('triangle', 3), ('fragment', 3)):
            for name, at, rows in (('top', TOP_OUT, 400), ('bottom', BOTTOM_OUT, 320)):
                png(os.path.join(directory, 'want-%s.png' % name), 240, rows, linear, at - LINEAR)
                shots += 'pica-replay: wrote %s 240x%d\n' % (os.path.join(directory, name + '.png'), rows)
    if kind in ('triangle', 'fragment'):
        return shots + last + '\n'
    return shots + 'pica-replay: memory VRAM crc32 %08X linear heap crc32 %08X\n%s\n' % (
        zlib.crc32(vram), zlib.crc32(linear), last)


def main(argv):
    kinds = ('end', 'draw', 'triangle', 'fragment', 'transfer', 'screens', 'fbinfo', 'outside', 'bad-header',
             'bad-offset', 'bad-type', 'cut', 'bad-list', 'missing')
    if len(argv) != 3 or argv[2] not in kinds:
        print('usage: make-capture.py DIR {%s}' % ','.join(kinds), file=sys.stderr)
        return 2
    kind = argv[2]
    fr = frames(kind)
    if kind == 'bad-list':  # the LIST of frame 2 at another address than its GX names
        t, p = fr[2][4]
        fr[2][4] = (t, struct.pack('<I', LINEAR + 0x208) + p[4:])
    if kind == 'missing':  # frame 2's FlushCacheRegions without its MEMORY record
        del fr[2][2]
    write(argv[1], fr, kind)
    sys.stdout.write(expected(fr, kind, argv[1]))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
