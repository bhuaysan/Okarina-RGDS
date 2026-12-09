// The game's launcher icon: the dump's own large Home Menu icon (ExeFS "icon", an SMDH) as a 48x48
// PNG, the same pixels and PNG layout as the PC builder's builder/oot3d_builder/icon.py (owner
// 2026-12-05, docs/builder.md "The launcher icon").
//
// SMDH (docs/reference/SMDH - 3dbrew.html): magic 'SMDH' at 0x00; "0x24C0 0x1200 Large - 48x48
// icon"; "encoded in RGB565"; "The data is encoded in tiles (starting from size 8x8, continuing
// recursively)": inside a tile the pixel index interleaves the coordinates, x in bits 0, 2, 4 and
// y in bits 1, 3, 5.
// ASSUMPTION (icon.py's): the 8x8 tiles follow each other row by row, a pixel is a little-endian
// u16 with red in bits 11-15, green 5-10, blue 0-4; flips if another dump's icon comes out
// scrambled in blocks of 8 or with swapped colours.
// PNG: signature, IHDR (8-bit RGB, colour type 2), one IDAT (zlib, level 9, filter 0 per row),
// IEND, each chunk with a CRC-32 over type and data. The IDAT's deflate bytes may differ from
// Python's zlib (another implementation); the pixels they inflate to do not.
package dev.oot3dnative.builder;

import java.io.ByteArrayOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.zip.CRC32;
import java.util.zip.Deflater;

public final class Icon {
    static final int LARGE_OFFSET = 0x24C0, SIZE = 48, TILE = 8, LARGE_BYTES = SIZE * SIZE * 2;

    private Icon() {}

    /** The PNG of smdh's large icon, or null when smdh is not an SMDH of at least 0x36c0 bytes. */
    public static byte[] png(byte[] smdh) {
        if (smdh == null || smdh.length < LARGE_OFFSET + LARGE_BYTES || smdh[0] != 'S' || smdh[1] != 'M'
                || smdh[2] != 'D' || smdh[3] != 'H') {
            return null;
        }
        // Rows of a filter byte (0) and 48 RGB pixels.
        final byte[] raw = new byte[SIZE * (1 + 3 * SIZE)];
        final int tilesPerRow = SIZE / TILE;
        for (int n = 0; n < SIZE * SIZE; n++) {
            final int v = (smdh[LARGE_OFFSET + 2 * n] & 0xff) | (smdh[LARGE_OFFSET + 2 * n + 1] & 0xff) << 8;
            final int tile = n / (TILE * TILE), i = n % (TILE * TILE);
            final int tx = (i & 1) | ((i >> 1) & 2) | ((i >> 2) & 4);
            final int ty = ((i >> 1) & 1) | ((i >> 2) & 2) | ((i >> 3) & 4);
            final int x = (tile % tilesPerRow) * TILE + tx, y = (tile / tilesPerRow) * TILE + ty;
            final int r = (v >> 11) & 0x1F, g = (v >> 5) & 0x3F, b = v & 0x1F;
            final int at = y * (1 + 3 * SIZE) + 1 + 3 * x;
            raw[at] = (byte) ((r << 3) | (r >> 2));
            raw[at + 1] = (byte) ((g << 2) | (g >> 4));
            raw[at + 2] = (byte) ((b << 3) | (b >> 2));
        }
        final ByteArrayOutputStream out = new ByteArrayOutputStream();
        out.writeBytes(new byte[] {(byte) 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'});
        final byte[] ihdr = {0, 0, 0, SIZE, 0, 0, 0, SIZE, 8, 2, 0, 0, 0};
        chunk(out, "IHDR", ihdr);
        final Deflater d = new Deflater(9);
        d.setInput(raw);
        d.finish();
        final ByteArrayOutputStream z = new ByteArrayOutputStream();
        final byte[] buf = new byte[8192];
        while (!d.finished()) z.write(buf, 0, d.deflate(buf));
        d.end();
        chunk(out, "IDAT", z.toByteArray());
        chunk(out, "IEND", new byte[0]);
        return out.toByteArray();
    }

    private static void chunk(ByteArrayOutputStream out, String kind, byte[] data) {
        final byte[] k = kind.getBytes(StandardCharsets.US_ASCII);
        u32(out, data.length);
        out.writeBytes(k);
        out.writeBytes(data);
        final CRC32 crc = new CRC32();
        crc.update(k);
        crc.update(data);
        u32(out, crc.getValue());
    }

    private static void u32(ByteArrayOutputStream out, long v) {
        for (int s = 24; s >= 0; s -= 8) out.write((int) (v >> s) & 0xff);
    }
}
