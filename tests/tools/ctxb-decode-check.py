"""Checks build/ctxb-decode and tools/extract-ui-assets.py on synthetic `.ctxb` files (no ROM).

  python3 tests/tools/ctxb-decode-check.py <work dir>

The container layout and the (GL format, type) map are the ones tools/ctxb-decode.cpp cites (the
measured header, code.elf 0x30807c). Cases: an RGBA4 and an IA8 texture decode to the texel values
of texture.h's rules and to the tiled order (memory texel 1 is pixel x=1, y=0; memory texel 2 is
x=0, y=1); a pair the game's map does not list, a data size that is not one level, two textures and
a missing magic are refused with exit 1; the driver refuses an --out outside build/. Prints
`CTXB DECODE CHECK: PASS <n> cases` last, or FAIL lines.
"""
import os
import struct
import subprocess
import sys

BUILD = os.environ.get('BUILD', 'build')
DECODE = os.path.join(BUILD, 'ctxb-decode')


def ctxb(w, h, fmt, typ, data, count=1, magic=b'ctxb', size=None):
    entry = struct.pack('<IIHHHH', len(data) if size is None else size, 1, w, h, fmt, typ) + bytes(20)
    chunk = b'tex ' + struct.pack('<II', 0x30, count) + entry
    head = magic + struct.pack('<IIIII', 0x48 + len(data), 1, 0, 0x18, 0x48)
    return head + chunk + data


def run(work, name, blob):
    src, out = os.path.join(work, name + '.ctxb'), os.path.join(work, name + '.rgba')
    with open(src, 'wb') as f:
        f.write(blob)
    p = subprocess.run([DECODE, src, out], capture_output=True, text=True)
    pixels = open(out, 'rb').read() if p.returncode == 0 else b''
    return p.returncode, p.stdout.strip(), pixels


def main():
    work = sys.argv[1]
    os.makedirs(work, exist_ok=True)
    fails, cases = [], 0

    def check(ok, what):
        nonlocal cases
        cases += 1
        if not ok:
            fails.append(what)

    # RGBA4 (0x6752, 0x8033 -> 4): every texel 0xF00F (R F, A F), memory texels 1 and 2 0x0F0F.
    texels = [0xF00F] * 64
    texels[1] = texels[2] = 0x0F0F
    rc, line, px = run(work, 'rgba4', ctxb(8, 8, 0x6752, 0x8033, struct.pack('<64H', *texels)))
    check(rc == 0 and line == '8 8 RGBA4', f'rgba4: rc {rc}, line [{line}]')
    at = lambda x, y: tuple(px[(y * 8 + x) * 4:(y * 8 + x) * 4 + 4])  # noqa: E731
    if rc == 0:
        check(at(0, 0) == (255, 0, 0, 255), f'rgba4 (0,0) {at(0, 0)}')
        check(at(1, 0) == (0, 255, 0, 255), f'rgba4 memory texel 1 at (1,0): {at(1, 0)}')
        check(at(0, 1) == (0, 255, 0, 255), f'rgba4 memory texel 2 at (0,1): {at(0, 1)}')
        check(at(7, 7) == (255, 0, 0, 255), f'rgba4 (7,7) {at(7, 7)}')

    # IA8 (0x6758, 0x1401 -> 5): bytes A 0x40, I 0xC0.
    rc, line, px = run(work, 'ia8', ctxb(8, 8, 0x6758, 0x1401, bytes([0x40, 0xC0]) * 64))
    check(rc == 0 and line == '8 8 IA8' and px[:4] == bytes([0xC0, 0xC0, 0xC0, 0x40]),
          f'ia8: rc {rc}, line [{line}], first pixel {px[:4].hex()}')

    refused = {
        'unlisted pair': ctxb(8, 8, 0x6752, 0x6760, bytes(128)),
        'RGBA4 data as RGBA8': ctxb(8, 8, 0x6752, 0x1401, bytes(128)),
        'two textures': ctxb(8, 8, 0x6752, 0x8033, bytes(128), count=2),
        'no magic': ctxb(8, 8, 0x6752, 0x8033, bytes(128), magic=b'xxxx'),
    }
    for name, blob in refused.items():
        rc, line, _ = run(work, name.replace(' ', '_'), blob)
        check(rc == 1, f'{name}: rc {rc} (want 1), line [{line}]')

    p = subprocess.run([sys.executable, 'tools/extract-ui-assets.py', 'no.cci', '--out', '/tmp/x',
                        '--build', BUILD], capture_output=True, text=True)
    check(p.returncode != 0 and 'must lie under' in p.stderr,
          f'driver --out /tmp: rc {p.returncode}, [{p.stderr.strip()}]')

    for f in fails:
        print('FAIL:', f)
    print(f'CTXB DECODE CHECK: {"FAIL" if fails else "PASS"} {cases} cases')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
