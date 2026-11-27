#!/usr/bin/env python3
"""The picture comparison of tools/route-compare.sh (ROADMAP item 81, D19, D20).

  route-compare.py <route> <checkpoints-file> <our-frames-dir> <reference-root>

Reads the route's checkpoint list, compares each of our frames (<dir>/<screen>-<frame>.png, as
pica-replay writes them) with its reference screenshot (<reference-root>/<path>), prints one
line per checkpoint and, last, exactly one line:

  picture: END                                         every checkpoint within its tolerance
  picture: DIFF <route> <checkpoint> max <n> at <x,y>  the checkpoint furthest over its tolerance
  picture: ERROR <what>                                it could not compare (exit 2)

Exit 0 END, 1 DIFF, 2 ERROR. Needs Python 3 with PIL and numpy.

Checkpoint list, one per line, '#' comments, fields separated by spaces:
  <name> <our-frame> <top|bottom> <reference path> <tolerance>

THE METRIC (a design decision, measured; no game pixel is in this file). Our renderer and
Azahar differ in scaling, filtering and, above all, in time: an Azahar shot is wall-clock, so
it shows the same scene as our frame but a moment off (animation, a blinking line). So the
difference is taken per 8x8 block: the block's mean of the per-pixel max channel difference
(0..255). A pixel-exact metric fails every accepted pair; a block mean forgives single-pixel
filtering and edge noise and still reports a region that is wrong. "max n at x,y" is the
largest block mean and the block's top-left pixel (the last block row/column of a size that
is not a multiple of 8 is averaged over its real pixels).
THE TOLERANCE is per checkpoint, because the references are not frame-exact: it is the largest
block mean of a pair the owner accepted by eye (D14, D20) plus a margin, so the accepted pair
passes and anything worse than what the owner looked at does not. A checkpoint with a
frame-exact reference (a save state's shot) takes a small tolerance. No single global number
separates the title's accepted pairs from a real difference: one accepted pair has a block of
118 (a moment's offset of an animation) while a plainly wrong region is of the same size.
Measured values are in docs/input/title.checkpoints. Limit: a pair accepted with a high
tolerance hides a difference below that; the cure is a reference of the same instant, not a
cleverer metric.
"""
import sys

BLOCK = 8


def load(path):
    from PIL import Image
    import numpy as np
    return np.asarray(Image.open(path).convert('RGB')).astype(np.int16)


def block_max(a, b):
    """(largest block mean of the max-channel difference, x, y of that block's corner)."""
    import numpy as np
    d = np.abs(a - b).max(axis=2).astype(np.float64)
    h, w = d.shape
    hb, wb = -(-h // BLOCK), -(-w // BLOCK)
    pad = np.zeros((hb * BLOCK, wb * BLOCK))
    cnt = np.zeros_like(pad)
    pad[:h, :w] = d
    cnt[:h, :w] = 1
    s = pad.reshape(hb, BLOCK, wb, BLOCK).sum((1, 3)) / cnt.reshape(hb, BLOCK, wb, BLOCK).sum((1, 3))
    by, bx = np.unravel_index(int(s.argmax()), s.shape)
    return float(s[by, bx]), int(bx * BLOCK), int(by * BLOCK)


def main(argv):
    if len(argv) != 5:
        print('picture: ERROR usage: route-compare.py <route> <checkpoints> <our-dir> <reference-root>')
        return 2
    route, cps, ours, ref = argv[1:]
    try:
        import numpy  # noqa: F401
        import PIL  # noqa: F401
    except ImportError as e:
        print('picture: ERROR needs PIL and numpy (%s)' % e)
        return 2
    rows = []
    try:
        for n, line in enumerate(open(cps), 1):
            line = line.split('#', 1)[0].split()
            if not line:
                continue
            if len(line) != 5 or line[2] not in ('top', 'bottom'):
                print('picture: ERROR %s:%d: want <name> <frame> <top|bottom> <reference> <tolerance>' % (cps, n))
                return 2
            rows.append((line[0], int(line[1]), line[2], line[3], float(line[4])))
    except (OSError, ValueError) as e:
        print('picture: ERROR %s: %s' % (cps, e))
        return 2
    if not rows:
        print('picture: ERROR %s lists no checkpoint' % cps)
        return 2
    worst = None  # (excess, name, max, x, y)
    for name, frame, screen, rpath, tol in rows:
        a_path = '%s/%s-%d.png' % (ours, screen, frame)
        b_path = '%s/%s' % (ref, rpath)
        try:
            a, b = load(a_path), load(b_path)
        except (OSError, ValueError) as e:
            print('picture: ERROR checkpoint %s: %s' % (name, e))
            return 2
        if a.shape != b.shape:
            print('picture: ERROR checkpoint %s: our frame is %dx%d, the reference %dx%d' % (
                name, a.shape[1], a.shape[0], b.shape[1], b.shape[0]))
            return 2
        m, x, y = block_max(a, b)
        verdict = 'ok' if m <= tol else 'OVER'
        print('route %s checkpoint %s frame %d %s: max %.1f at %d,%d tolerance %g %s' % (
            route, name, frame, screen, m, x, y, tol, verdict))
        if m > tol and (worst is None or m - tol > worst[0]):
            worst = (m - tol, name, m, x, y)
    if worst is None:
        print('picture: END')
        return 0
    print('picture: DIFF %s %s max %d at %d,%d' % (route, worst[1], round(worst[2]), worst[3], worst[4]))
    return 1


if __name__ == '__main__':
    sys.exit(main(sys.argv))
