#!/usr/bin/env python3
"""Round 078-c: does a device screenshot show the image the host renders, where the app says?

  screen-check.py <screencap.png> <host.png> <x> <y> <tolerance> [<edge-pixels>]
                  [--size <w>x<h>] [--filter sharp|smooth]

<screencap.png> is `adb exec-out screencap -p -d <id>` of one display; <host.png> the same
frame's screen as pica-live or pica-replay wrote it; (x, y) the top-left corner the app logged
("present display ... at x=.. y=.."). Every pixel of the host image is compared with the
screenshot's pixel there, R, G and B (the screenshot's alpha is the display's). D15: llvmpipe and
the device's Mali may differ by <tolerance> per channel; up to <edge-pixels> pixels (default 0)
may differ by more — the two rasterizers' rules for pixels a triangle edge cuts are not the same.
Prints "SCREEN CHECK: PASS max <d>, <n> pixels past the tolerance" or "SCREEN CHECK: FAIL ...".
Round 149: since the app draws each screen at its ship size (app/jni/blit.h: on the RG DS top
640x384, bottom 640x480), --size <w>x<h> names the size the app logged ("... size <w>x<h>"),
and the host image is first scaled to it as the app's blit scales it, then compared: --filter
sharp (the default, the app's --ei upscale 0) takes for screenshot pixel (dx, dy) host pixel
(floor((dx + 0.5) * hw / w), floor((dy + 0.5) * hh / h)) - computed in integers, exact; smooth
(--ei upscale 1) the bilinear mix of the four host pixels around that point, edges clamped,
rounded to the nearest integer. ASSUMPTION: a GPU's bilinear weights hit the RG DS's sample
points exactly (at 2.0x quarters, at 1.6x sixteenths of a pixel; llvmpipe differs from this
reference by at most 1), so D15's tolerance 1 holds for smooth too; flips if the device's smooth
screens differ by more than 1. Without --size the host image is compared 1:1 as before.
Reads 8-bit RGB/RGBA PNGs, non-interlaced, with Python's zlib (no outside module); the scanline
unfilter is tools/pngread.py's.
"""
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
import pngread  # noqa: E402  (the one PNG unfilter loop, tools/pngread.py)


def read_png(path):
    data = open(path, 'rb').read()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError(path + ': not a PNG')
    p, idat, w = 8, b'', None
    while p < len(data):
        n, kind = struct.unpack_from('>I4s', data, p)
        body = data[p + 8:p + 8 + n]
        if kind == b'IHDR':
            w, h, depth, colour, _, _, interlace = struct.unpack('>IIBBBBB', body)
            if depth != 8 or colour not in (2, 6) or interlace != 0:
                raise ValueError(path + ': not 8-bit RGB/RGBA non-interlaced')
            bpp = 3 if colour == 2 else 4
        elif kind == b'IDAT':
            idat += body
        p += 12 + n
    raw = zlib.decompress(idat)
    stride = w * bpp
    if len(raw) < h * (stride + 1):
        raise ValueError(path + ': truncated image data')
    rows = [bytes(r) for r in pngread.unfilter(raw, h, stride, bpp, path)]
    return w, h, bpp, rows


def scale(host, w, h, smooth):
    """The host image (w0, h0, bpp, rows) scaled to w x h as the app's blit draws it (blit.h):
    returns (w, h, 3, rows)."""
    hw, hh, hb, hrows = host
    out = []
    for dy in range(h):
        line = bytearray(w * 3)
        if not smooth:
            sy = (2 * dy + 1) * hh // (2 * h)
            for dx in range(w):
                sx = (2 * dx + 1) * hw // (2 * w)
                line[dx * 3:dx * 3 + 3] = hrows[sy][sx * hb:sx * hb + 3]
        else:
            fy = ((2 * dy + 1) * hh - h) / (2 * h)  # the point's position between pixel centres
            y0 = int(fy // 1)
            ay = fy - y0
            ya, yb = min(max(y0, 0), hh - 1), min(max(y0 + 1, 0), hh - 1)
            ra, rb = hrows[ya], hrows[yb]
            for dx in range(w):
                fx = ((2 * dx + 1) * hw - w) / (2 * w)
                x0 = int(fx // 1)
                ax = fx - x0
                xa, xb = min(max(x0, 0), hw - 1) * hb, min(max(x0 + 1, 0), hw - 1) * hb
                for c in range(3):
                    v = ((1 - ay) * ((1 - ax) * ra[xa + c] + ax * ra[xb + c]) +
                         ay * ((1 - ax) * rb[xa + c] + ax * rb[xb + c]))
                    line[dx * 3 + c] = int(v + 0.5)
        out.append(bytes(line))
    return w, h, 3, out


def main():
    args, size, smooth = [], None, False
    argv = sys.argv[1:]
    i = 0
    while i < len(argv):
        if argv[i] == '--size' and i + 1 < len(argv):
            ws, _, hs = argv[i + 1].partition('x')
            if not (ws.isdigit() and hs.isdigit()):
                print('SCREEN CHECK: FAIL --size %s is not <w>x<h>' % argv[i + 1])
                return 1
            size = (int(ws), int(hs))
            i += 2
        elif argv[i] == '--filter' and i + 1 < len(argv) and argv[i + 1] in ('sharp', 'smooth'):
            smooth = argv[i + 1] == 'smooth'
            i += 2
        elif argv[i].startswith('--'):
            print('SCREEN CHECK: FAIL unknown option %s (--size <w>x<h>, --filter sharp|smooth)' % argv[i])
            return 1
        else:
            args.append(argv[i])
            i += 1
    if len(args) not in (5, 6):
        print('usage: screen-check.py <screencap.png> <host.png> <x> <y> <tolerance> [<edge-pixels>] '
              '[--size <w>x<h>] [--filter sharp|smooth]')
        return 2
    shot, host = read_png(args[0]), read_png(args[1])
    x0, y0, tol = int(args[2]), int(args[3]), int(args[4])
    edges = int(args[5]) if len(args) > 5 else 0
    if size is not None:
        if size[0] <= 0 or size[1] <= 0:
            print('SCREEN CHECK: FAIL --size %dx%d is empty' % size)
            return 1
        host = scale(host, size[0], size[1], smooth)
    sw, sh, sb, srows = shot
    hw, hh, hb, hrows = host
    if x0 < 0 or y0 < 0 or x0 + hw > sw or y0 + hh > sh:
        print('SCREEN CHECK: FAIL the host image does not fit the screenshot at %d,%d' % (x0, y0))
        return 1
    worst, past, first = 0, 0, None
    for y in range(hh):
        for x in range(hw):
            d = max(abs(srows[y0 + y][(x0 + x) * sb + c] - hrows[y][x * hb + c]) for c in range(3))
            worst = max(worst, d)
            if d > tol:
                past += 1
                first = first or (x, y)
    ok = past <= edges
    print('SCREEN CHECK: %s max %d, %d pixels past the tolerance %d (allowed %d)%s' %
          ('PASS' if ok else 'FAIL', worst, past, tol, edges,
           '' if first is None else ', first at %d,%d' % first))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
