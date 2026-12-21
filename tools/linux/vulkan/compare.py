"""Compare the two raw 480x800 RGBA8 targets in the current directory."""
from pathlib import Path
import sys

other = sys.argv[1] if len(sys.argv) > 1 else "vk"
for frame in (9900, 9950, 10000):
    a, b = [Path(f"{frame}.{api}.rgba").read_bytes() for api in ("gl", other)]
    if len(a) != 480 * 800 * 4 or len(a) != len(b):
        raise ValueError(f"{frame}: truncated image")
    delta = [abs(x-y) for x, y in zip(a, b)]
    rgb = [max(delta[i:i+3]) for i in range(0, len(delta), 4)]
    print(frame, "RGB pixels differing", sum(x > 0 for x in rgb),
          "over 2", sum(x > 2 for x in rgb), "over 8", sum(x > 8 for x in rgb),
          "max RGB", max(rgb), "alpha differing", sum(x > 0 for x in delta[3::4]))
    if other == "reference" and a != b:
        raise SystemExit("GLES differs from the original replay")
