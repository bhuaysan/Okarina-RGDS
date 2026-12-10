#!/usr/bin/env python3
"""Cut a picture painted on solid magenta (#FF00FF) out to a transparent layer for the download page.

    python3 tools/site-key-magenta.py in.png out.webp

The forest layers in site/images/ (mid and near) were generated on magenta and keyed with this script;
forest-back is used as generated. Output is lossy WebP (quality 88, alpha lossless) when out ends in
.webp, else PNG.

How a pixel is judged: s = (min(R, B) - G) / 255 measures magenta (pure magenta 1; leaves, bark and
white flowers stay at or below ~0.05). s <= 0.10 is opaque, s >= 0.40 transparent, in between partly
transparent; the matte then shrinks by one pixel, because the outermost ring is mostly magenta mixed
with compression noise. A partly transparent pixel has the magenta behind it unmixed. A pixel that is
still pink (magenta spill, or pink the generator painted into the leaves) takes the average colour of
the clean opaque pixels around it, so a leaf becomes leaf green and a bark edge stays bark.
"""
import sys

import numpy as np
from PIL import Image

LO, HI = 0.10, 0.40
K = np.array([255.0, 0.0, 255.0])


def key(C):
    s = (np.minimum(C[..., 0], C[..., 2]) - C[..., 1]) / 255.0
    a = np.clip((HI - s) / (HI - LO), 0, 1)
    pad = np.pad(a, 1, mode="edge")
    a = np.min([pad[1 + dy:pad.shape[0] - 1 + dy, 1 + dx:pad.shape[1] - 1 + dx]
                for dy in (-1, 0, 1) for dx in (-1, 0, 1)], axis=0)
    part = (a > 0) & (a < 1)
    F = C.copy()
    F[part] = (C[part] - (1 - a[part, None]) * K) / a[part, None]
    F = np.clip(F, 0, 255)
    R, G, B = F[..., 0], F[..., 1], F[..., 2]
    pink = (((np.minimum(R, B) - G) > 4)
            | (((R - G) > 14) & ((B - G) > -18) & (G > 40))
            | (((R - G) > 40) & ((B - G) > -40) & (R > 180)))
    m = pink & (a > 0)
    tinted = int(m.sum())
    for _ in range(6):  # each pass fills a tinted patch one ring further in from its clean neighbours
        if not m.any():
            break
        ok = (~m) & (a > 0.99)
        acc = np.zeros_like(F)
        cnt = np.zeros(a.shape)
        for dy in range(-2, 3):
            for dx in range(-2, 3):
                sh_ok = np.roll(np.roll(ok, dy, 0), dx, 1)
                acc += np.roll(np.roll(F, dy, 0), dx, 1) * sh_ok[..., None]
                cnt += sh_ok
        fill = m & (cnt > 0)
        F[fill] = acc[fill] / cnt[fill, None]
        m &= ~fill
    rgba = np.dstack([np.clip(F, 0, 255), a * 255]).astype(np.uint8)
    rgba[a == 0, :3] = 0
    return rgba, a, part, tinted


def main():
    if len(sys.argv) != 3:
        print(__doc__.strip().splitlines()[2].strip(), file=sys.stderr)
        sys.exit(2)
    src, dst = sys.argv[1], sys.argv[2]
    C = np.asarray(Image.open(src).convert("RGB")).astype(float)
    rgba, a, part, tinted = key(C)
    im = Image.fromarray(rgba, "RGBA")
    if dst.endswith(".webp"):
        im.save(dst, quality=88, alpha_quality=100, method=6)
    else:
        im.save(dst, optimize=True)
    print(f"{dst}: transparent {np.mean(a == 0):.1%}, partial {np.mean(part):.1%}, recoloured {tinted} px")


if __name__ == "__main__":
    main()
