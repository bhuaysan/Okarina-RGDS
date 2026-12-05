#!/usr/bin/env python3
"""Extracts the HUD, menu and map textures of the RomFS (every `.ctxb` file) as PNGs, for
upscaling. Nothing is written outside build/ (AGENTS.md section 1: no ROM-derived data in git).

    python3 tools/extract-ui-assets.py <rom.cci> [--out build/assets/ui] [--lang 01_US_ENGLISH]
                                       [--all-langs] [--build build]

Each `/dir/name.ctxb` becomes `<out>/dir/name.png`, 8-bit RGBA, in the texture's memory row order
(that is the upright picture: text in the atlases reads top to bottom). The pixels come from
runtime/pica's texture decoder through build/ctxb-decode, so they are what the game samples.
`/menu/<NN_LANG>/` holds one copy of the menu atlases per language; by default only --lang is
written, --all-langs writes all of them. `<out>/manifest.json` lists for every PNG its RomFS path,
the sha256 of the source file, width, height and PICA format; the format matters when the upscaled
picture goes back in (ETC1 has no alpha, RGBA4 keeps 16 levels a channel).

Exit 0 when every selected texture came out, 1 when any was refused (named on stderr), 2 on a
usage or tool error.
"""
import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import zlib

LANG_DIR = re.compile(r'^/menu/(\d\d_[A-Z_]+)/')


def write_png(path, w, h, rgba):
    """8-bit RGBA PNG (PNG spec: IHDR colour type 6, filter 0 on every row, zlib-compressed)."""
    def chunk(kind, body):
        return (struct.pack('>I', len(body)) + kind + body +
                struct.pack('>I', zlib.crc32(kind + body) & 0xFFFFFFFF))
    stride = w * 4
    raw = b''.join(b'\x00' + rgba[y * stride:(y + 1) * stride] for y in range(h))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))


def list_ctxb(romtool, rom):
    """Every `.ctxb` path of the RomFS, from `romtool tree` (which verifies the tree first)."""
    out = subprocess.run([romtool, 'tree', rom, '--limit', '100000'], capture_output=True,
                         text=True)
    if out.returncode != 0:
        sys.exit(f'extract-ui-assets: romtool tree failed:\n{out.stderr}{out.stdout}')
    paths = re.findall(r'^\s+(/\S+\.ctxb)\s+\(\d+ B\)$', out.stdout, re.M)
    if not paths:
        sys.exit('extract-ui-assets: romtool tree listed no .ctxb file')
    return paths


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('rom')
    ap.add_argument('--out', default='build/assets/ui')
    ap.add_argument('--build', default='build', help='directory with romtool and ctxb-decode')
    ap.add_argument('--lang', default='01_US_ENGLISH', help='the /menu/<lang>/ copy to write')
    ap.add_argument('--all-langs', action='store_true', help='write every /menu/<lang>/ copy')
    a = ap.parse_args()

    out_root = os.path.realpath(a.out)
    build_root = os.path.realpath('build')
    if os.path.commonpath([out_root, build_root]) != build_root:
        sys.exit(f'extract-ui-assets: --out must lie under {build_root} (ROM data stays in build/)')
    romtool = os.path.join(a.build, 'romtool')
    decode = os.path.join(a.build, 'ctxb-decode')
    for tool in (romtool, decode):
        if not os.access(tool, os.X_OK):
            sys.exit(f'extract-ui-assets: {tool} missing; build it: ninja -C {a.build} '
                     f'{os.path.basename(tool)}')

    paths = list_ctxb(romtool, a.rom)
    langs = sorted({m.group(1) for p in paths if (m := LANG_DIR.match(p))})
    if not a.all_langs:
        if a.lang not in langs:
            sys.exit(f'extract-ui-assets: no /menu/{a.lang}/; the RomFS has {", ".join(langs)}')
        paths = [p for p in paths if not (m := LANG_DIR.match(p)) or m.group(1) == a.lang]

    manifest, refused = [], 0
    with tempfile.TemporaryDirectory(dir=build_root) as tmp:
        src, raw = os.path.join(tmp, 'in.ctxb'), os.path.join(tmp, 'out.rgba')
        for p in paths:
            got = subprocess.run([romtool, 'get', a.rom, p, '--out', src], capture_output=True,
                                 text=True)
            if got.returncode != 0:
                sys.exit(f'extract-ui-assets: romtool get {p} failed:\n{got.stderr}{got.stdout}')
            dec = subprocess.run([decode, src, raw], capture_output=True, text=True)
            if dec.returncode != 0:
                print(f'REFUSED {p}: {dec.stderr.strip()}', file=sys.stderr)
                refused += 1
                if dec.returncode != 1:
                    sys.exit(2)
                continue
            w, h, fmt = dec.stdout.split()
            w, h = int(w), int(h)
            with open(raw, 'rb') as f:
                rgba = f.read()
            png = os.path.join(out_root, p.lstrip('/')[:-len('.ctxb')] + '.png')
            os.makedirs(os.path.dirname(png), exist_ok=True)
            write_png(png, w, h, rgba)
            with open(src, 'rb') as f:
                digest = hashlib.sha256(f.read()).hexdigest()
            manifest.append({'romfs': p, 'png': os.path.relpath(png, out_root), 'width': w,
                             'height': h, 'format': fmt, 'sha256': digest})

    with open(os.path.join(out_root, 'manifest.json'), 'w') as f:
        json.dump(manifest, f, indent=1)
    by_fmt = {}
    for m in manifest:
        by_fmt[m['format']] = by_fmt.get(m['format'], 0) + 1
    print(f'{len(manifest)} PNGs in {out_root} ({", ".join(f"{k} {v}" for k, v in sorted(by_fmt.items()))}); '
          f'{refused} refused')
    return 1 if refused else 0


if __name__ == '__main__':
    sys.exit(main())
