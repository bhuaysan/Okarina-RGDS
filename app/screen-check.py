#!/usr/bin/env python3
"""Round 078-c: does a device screenshot show the image the host renders, where the app says?

  screen-check.py <screencap.png> <host.png> <x> <y> <tolerance> [<edge-pixels>]

<screencap.png> is `adb exec-out screencap -p -d <id>` of one display; <host.png> the same
frame's screen as pica-live or pica-replay wrote it; (x, y) the top-left corner the app logged
("present display ... at x=.. y=.."). Every pixel of the host image is compared with the
screenshot's pixel there, R, G and B (the screenshot's alpha is the display's). D15: llvmpipe and
the device's Mali may differ by <tolerance> per channel; up to <edge-pixels> pixels (default 0)
may differ by more — the two rasterizers' rules for pixels a triangle edge cuts are not the same.
Prints "SCREEN CHECK: PASS max <d>, <n> pixels past the tolerance" or "SCREEN CHECK: FAIL ...".
Reads 8-bit RGB/RGBA PNGs, non-interlaced, with Python's zlib (no outside module).
"""
import struct
import sys
import zlib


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
    rows, prev = [], bytearray(stride)
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                line[i] = (line[i] + a) & 0xFF
            elif f == 2:
                line[i] = (line[i] + b) & 0xFF
            elif f == 3:
                line[i] = (line[i] + (a + b) // 2) & 0xFF
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 0xFF
        rows.append(bytes(line))
        prev = line
    return w, h, bpp, rows


def main():
    shot, host = read_png(sys.argv[1]), read_png(sys.argv[2])
    x0, y0, tol = int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5])
    edges = int(sys.argv[6]) if len(sys.argv) > 6 else 0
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
