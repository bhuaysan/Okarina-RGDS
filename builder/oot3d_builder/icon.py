"""The launcher icon: the dump's own large icon (ExeFS "icon", an SMDH) as a 48x48 PNG, and the
placeholder of our own the template carries until the builder replaces it.

SMDH (docs/reference/SMDH - 3dbrew.html): magic 'SMDH' at 0x00; "0x24C0 0x1200 Large - 48x48
icon (the general icon)"; "encoded in RGB565"; "The data is encoded in tiles (starting from size
8x8, continuing recursively)": inside a tile the pixel index interleaves the coordinates, x in
bits 0, 2, 4 and y in bits 1, 3, 5 (the page's table: 0 1 at x 0-1 of row 0, 2 3 in row 1, 4 5 at
x 2-3 of row 0, 16 at x 4).
ASSUMPTION: the 8x8 tiles follow each other row by row (6 tiles a row for 48 pixels), and a
pixel is a little-endian u16 with red in bits 11-15, green 5-10, blue 0-4 (RGB565 "word-order",
the page). Checked by eye on the owner's CTR-P-AQEE dump (a whole, unscrambled picture in its
colours); flips if another dump's icon comes out scrambled in blocks of 8 or with swapped colours.

PNG: RFC 2083 / the PNG specification (signature, IHDR, IDAT with zlib, IEND, each chunk with a
CRC-32 over type and data), colour type 2 (RGB 8-bit), filter 0 per row.
"""
from __future__ import annotations

import struct
import zlib

SMDH_MAGIC = b"SMDH"
LARGE_OFFSET = 0x24C0
SIZE = 48
LARGE_BYTES = SIZE * SIZE * 2  # 0x1200
TILE = 8

Pixels = list[list[tuple[int, int, int]]]  # rows of (r, g, b)


class IconError(ValueError):
    """The dump's icon file is not an SMDH this code reads."""


def _tile_xy(i: int) -> tuple[int, int]:
    x = (i & 1) | ((i >> 1) & 2) | ((i >> 2) & 4)
    y = ((i >> 1) & 1) | ((i >> 2) & 2) | ((i >> 3) & 4)
    return x, y


def decode_large(smdh: bytes) -> Pixels:
    if len(smdh) < LARGE_OFFSET + LARGE_BYTES or smdh[:4] != SMDH_MAGIC:
        raise IconError("the icon file is not an SMDH of 0x36c0 bytes")
    px: Pixels = [[(0, 0, 0)] * SIZE for _ in range(SIZE)]
    tiles_per_row = SIZE // TILE
    for n in range(SIZE * SIZE):
        v = struct.unpack_from("<H", smdh, LARGE_OFFSET + 2 * n)[0]
        tile, i = divmod(n, TILE * TILE)
        tx, ty = _tile_xy(i)
        x = (tile % tiles_per_row) * TILE + tx
        y = (tile // tiles_per_row) * TILE + ty
        r, g, b = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
        px[y][x] = ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))
    return px


def encode_large(px: Pixels) -> bytes:
    """The inverse of decode_large's pixel layout (for synthetic test icons): 0x1200 bytes."""
    out = bytearray(LARGE_BYTES)
    tiles_per_row = SIZE // TILE
    for n in range(SIZE * SIZE):
        tile, i = divmod(n, TILE * TILE)
        tx, ty = _tile_xy(i)
        r, g, b = px[(tile // tiles_per_row) * TILE + ty][(tile % tiles_per_row) * TILE + tx]
        struct.pack_into("<H", out, 2 * n, ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    return bytes(out)


def _chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def png(px: Pixels) -> bytes:
    h, w = len(px), len(px[0])
    raw = b"".join(b"\0" + bytes(c for p in row for c in p) for row in px)
    return (b"\x89PNG\r\n\x1a\n"
            + _chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + _chunk(b"IDAT", zlib.compress(raw, 9))
            + _chunk(b"IEND", b""))


def placeholder() -> Pixels:
    """Our own placeholder: a light ring on dark teal (no game art; the builder replaces it)."""
    px: Pixels = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            d = ((x - 23.5) ** 2 + (y - 23.5) ** 2) ** 0.5
            row.append((230, 240, 235) if 13 <= d <= 18 else (16, 72, 80))
        px.append(row)
    return px


if __name__ == "__main__":
    import sys
    # python3 -m oot3d_builder.icon <out.png>: the template's placeholder (app/build.sh --template).
    with open(sys.argv[1], "wb") as f:
        f.write(png(placeholder()))
