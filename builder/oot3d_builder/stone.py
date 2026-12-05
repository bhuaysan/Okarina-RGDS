"""The window's background: a dark slate with pale veins, drawn here from a fixed seed.

It stands in for the mockup's stone picture (2026-12-05), whose source is not known: the
repository takes no picture it cannot license, so the look is made in code instead. The same
seed gives the same stone on every start. Layers: a blue-black base, cloudy light and shade from
soft round patches, the veins as jagged random walks that branch, and a fine relief over all of
it (grain lit from the top left) so the veins look worn into the stone rather than drawn on it.
"""
from __future__ import annotations

import math
import random

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import (QColor, QImage, QPainter, QPainterPath, QPen, QPixmap,
                           QRadialGradient)

SEED = 0x0D3D
WIDTH, HEIGHT = 1600, 1040
BASE = QColor(12, 14, 19)


def _noise(rng: random.Random, w: int, h: int) -> QImage:
    """w x h random grey levels (copied: QImage must not keep pointing at the bytes)."""
    return QImage(rng.randbytes(w * h), w, h, w, QImage.Format_Grayscale8).copy()


def _vein(rng: random.Random, start: QPointF, angle: float, length: float, depth: int,
          paths: list[QPainterPath]) -> None:
    """A jagged walk from start roughly along angle; now and then a shorter branch splits off."""
    path = QPainterPath(start)
    p, a, walked = QPointF(start), angle, 0.0
    while walked < length:
        step = rng.uniform(4, 10)
        a += rng.uniform(-0.9, 0.9)
        a += (angle - a) * 0.35  # pulled back to its course, so it wanders but goes somewhere
        p = QPointF(p.x() + math.cos(a) * step, p.y() + math.sin(a) * step)
        path.lineTo(p)
        walked += step
        if depth < 2 and rng.random() < 0.012:
            side = rng.choice((-1, 1)) * rng.uniform(0.5, 1.1)
            _vein(rng, QPointF(p), angle + side, rng.uniform(120, 380), depth + 1, paths)
    paths.append(path)


def make(width: int = WIDTH, height: int = HEIGHT, seed: int = SEED) -> QPixmap:
    rng = random.Random(seed)
    img = QImage(width, height, QImage.Format_RGB32)
    img.fill(BASE)
    p = QPainter(img)
    p.setRenderHints(QPainter.Antialiasing | QPainter.SmoothPixmapTransform)
    p.setPen(Qt.NoPen)
    # Cloudy light and shade: soft round patches, a little bluer where lighter.
    for _ in range(70):
        c = QPointF(rng.uniform(-200, width + 200), rng.uniform(-200, height + 200))
        r = rng.uniform(140, 520)
        g = QRadialGradient(c, r)
        light = rng.random() < 0.5
        tone = QColor(30, 35, 48) if light else QColor(2, 2, 4)
        tone.setAlpha(int(rng.uniform(40, 110)))
        g.setColorAt(0.0, tone)
        tone.setAlpha(0)
        g.setColorAt(1.0, tone)
        p.setBrush(g)
        p.drawEllipse(c, r, r)
    # The veins: a few long ones across the stone, each with its branches, as worn pale bands.
    paths: list[QPainterPath] = []
    for i in range(4):
        # One start in each quarter of the width, so the veins spread over the whole stone.
        start = QPointF(rng.uniform(i * width / 4 - 250, (i + 1) * width / 4 - 250),
                        rng.uniform(-150, height * 0.35))
        _vein(rng, start, rng.uniform(0.45, 1.0), rng.uniform(900, 1600), 0, paths)
    p.setBrush(Qt.NoBrush)
    # Each vein a dull band with rough edges: drawn a few times, each a pixel or two off.
    for color, width_px, opacity, copies in ((QColor(34, 39, 51), 10.0, 0.5, 2),
                                             (QColor(42, 48, 62), 6.0, 0.6, 3)):
        p.setOpacity(opacity)
        p.setPen(QPen(color, width_px, Qt.SolidLine, Qt.RoundCap, Qt.RoundJoin))
        for path in paths:
            for _ in range(copies):
                p.drawPath(path.translated(rng.uniform(-1.5, 1.5), rng.uniform(-1.5, 1.5)))
    # Relief: a grain of 2-pixel bumps, lit from the top left (light shifted up-left, shade
    # down-right), which also roughens the veins' edges.
    bumps = QPixmap.fromImage(_noise(rng, 192, 192).scaled(384, 384, Qt.IgnoreAspectRatio,
                                                             Qt.SmoothTransformation))
    p.setOpacity(0.10)
    p.setCompositionMode(QPainter.CompositionMode_Screen)
    p.drawTiledPixmap(img.rect().translated(-1, -1), bumps)
    p.setOpacity(0.35)
    p.setCompositionMode(QPainter.CompositionMode_Multiply)
    p.drawTiledPixmap(QRectF(img.rect()), bumps, QPointF(1, 1))
    p.end()
    return QPixmap.fromImage(img)
