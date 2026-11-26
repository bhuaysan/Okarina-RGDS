#!/usr/bin/env python3
"""Write a synthetic --capture recording (docs/pica-capture.md, version 1) for pica-replay's
tests, and print what `pica-replay replay` must print for it.

  make-capture.py DIR KIND

KIND is one of the recordings below. Every byte is made up here (command lists we wrote, memory
filled with a counter), never taken from the game (AGENTS.md section 1). The expected output is
computed here, apart from runtime/pica/replay: the memory line from our own image of VRAM and the
linear heap after applying every MEMORY record in order, then the last line.

  end        4 frames that replay to "pica: END after 4 frames"
  draw       the same, and frame 2's list flushes and invalidates the framebuffer, then draws
             (DRAWELEMENTS)
  transfer   the same, and frame 1 sends a DisplayTransfer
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


def frames(kind):
    """The frames, each a list of (type, payload) records, before any breakage."""
    L, V = LINEAR, VRAM
    list_a = words(0x00000001, 0x000F0080, *FIN)  # TEXUNIT_CONFIG = 1, then FINALIZE
    # VIEWPORT_WIDTH .. VIEWPORT_INVH (0x041-0x044) consecutively, then FINALIZE.
    list_b = words(0x11, 0x803F0041, 0x22, 0x33, 0x44, 0, *FIN)
    if kind == 'draw':  # FRAMEBUFFER_FLUSH, _INVALIDATE, DRAWELEMENTS (0x111, 0x110, 0x22F)
        list_b = words(0x11, 0x000F0041, 0x1, 0x000F0111, 0x1, 0x000F0110, 0x1, 0x000F022F, *FIN)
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
        f1 = [gx(0x01000103, V, L + 0x1000, 16 << 16 | 64, 16 << 16 | 64, 0x1000), (FBINFO, fb), (FBINFO, fb)]
    if kind == 'outside':
        f1 = [ranged(MEMORY, 0x08000000, counter(8, 5)), (FBINFO, fb)]
    f2 = [ranged(MEMORY, L + 0x80, counter(0x10, 6)),               # overwrites part of frame 0's
          gx(0x01000105, L + 0x200, len(list_b)),
          ranged(MEMORY, L + 0x200, list_b),
          gx(0x01000101, L + 0x200, len(list_b)),
          ranged(LIST, L + 0x200, list_b),
          ranged(MEMORY, L + LINEAR_SIZE - 4, counter(4, 7)),       # the heap's last word
          (FBINFO, fb)]
    f3 = [(FBINFO, fb)]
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


def expected(fr, kind):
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
    last = 'pica: END after %d frames' % len(fr)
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
                last = 'pica: STOP GX DisplayTransfer frame %d' % k
            elif t == LIST and kind == 'draw' and k == 2:
                last = 'pica: STOP DRAWELEMENTS (0x22F) frame 2'
            if last.startswith('pica: STOP'):
                break
        if last.startswith('pica: STOP'):
            break
    return 'pica-replay: memory VRAM crc32 %08X linear heap crc32 %08X\n%s\n' % (
        zlib.crc32(vram), zlib.crc32(linear), last)


def main(argv):
    kinds = ('end', 'draw', 'transfer', 'outside', 'bad-header', 'bad-offset', 'bad-type', 'cut',
             'bad-list', 'missing')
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
    sys.stdout.write(expected(fr, kind))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
