"""The light stone behind the app's own screens on the RG DS (the import and the settings screen,
docs/builder.md "The look on the device"): builder/oot3d_builder/stone.jpg, generated for this
project (owner 2026-12-05), turned light. Each pixel's grey level g (0.299 R + 0.587 G + 0.114 B)
becomes 206 + 1.5 (g - 22), clamped to 0..255 (the dark stone's mean is about 22: it lands on 206),
then tinted a little cool (x 0.98, 0.985, 1.0). Same size, JPEG quality 88 like stone.jpg.

The result is committed as app/ui/stone-light.jpg; this script only remakes it.
Needs PySide6 (the builder's optional dependency, pip install .[gui]).
Usage: python3 tools/make-stone-light.py [<stone.jpg> <out.jpg>]
"""
import sys
from pathlib import Path

from PySide6.QtGui import QColor, QImage

ROOT = Path(__file__).resolve().parent.parent
src = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "builder/oot3d_builder/stone.jpg"
out = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "app/ui/stone-light.jpg"
TINT = (0.98, 0.985, 1.0)

img = QImage(str(src))
if img.isNull():
    sys.exit(f"make-stone-light: cannot read {src}")
img = img.convertToFormat(QImage.Format.Format_RGB32)
light = QImage(img.width(), img.height(), QImage.Format.Format_RGB32)
for y in range(img.height()):
    for x in range(img.width()):
        c = img.pixelColor(x, y)
        g = 0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue()
        v = max(0, min(255, int(206 + (g - 22) * 1.5)))
        light.setPixelColor(x, y, QColor(*(min(255, int(v * t)) for t in TINT)))
out.parent.mkdir(parents=True, exist_ok=True)
if not light.save(str(out), "JPG", 88):
    sys.exit(f"make-stone-light: cannot write {out}")
print(f"STONE LIGHT: {out} {light.width()}x{light.height()}")
