"""Summarize paired device runs from sequence.sh or instances.sh."""
from math import ceil
from pathlib import Path
from statistics import mean, median
import sys

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path.cwd()


instanced = (root / "inst-progress.log").exists()
stem = "inst-" if instanced else ""
paths = ("gl", "cache", "vk-inst", "gl-inst") if instanced else ("gl", "stream", "cache")


def read(name, prefix):
    rows = [line.split() for line in (root / f"{stem}{name}.log").read_text().splitlines()
            if line.startswith(prefix + " ")]
    column = 2 if prefix == "frame" else 1
    if [int(r[column]) for r in rows] != list(range(9900, 10080)):
        raise ValueError(f"{name} incomplete or out of order")
    return rows


if not (root / f"{stem}progress.log").read_text().endswith("finished\n"):
    raise ValueError("device run incomplete")
runs = {path: [read(path + str(n), "frame") for n in (1, 2)]
        for path in paths}
draws = [r[3] for r in runs["gl"][0]]
for path, pair in runs.items():
    for rows in [*pair, read("verify-" + path, "frame")]:
        if [r[3] for r in rows] != draws or any(r[1] != path for r in rows):
            raise ValueError(f"{path} draw sequence mismatch")

        if instanced:
            expected = runs["vk-inst"][0] if path.endswith("-inst") else None
            if [r[13] for r in rows] != ([r[13] for r in expected] if expected else draws):
                raise ValueError(f"{path} API draw count mismatch")
            if path in ("cache", "vk-inst") and any(
                a[7:13] != b[7:13] for a, b in zip(rows, runs["cache"][0])
            ):
                raise ValueError(f"{path} cache mismatch")

for start, stop in ((9960, 10038), (10038, 10080), (9960, 10080)):
    window = slice(start - 9900, stop - 9900)
    print(f"Frames {start}..{stop-1} (ms)")
    if instanced:
        before = sum(map(int, draws[window]))
        after = sum(int(r[13]) for r in runs["vk-inst"][0][window])
        print(f"Draw calls {before} -> {after} ({1-after/before:.1%} fewer)")
    print("path      mean median    p95   prep  upload   total   total-p95    pass1   pass2")
    for path, pair in runs.items():
        samples = pair[0][window] + pair[1][window]
        render = [float(r[4]) for r in samples]
        upload = [float(r[5]) for r in samples]
        prep = [float(r[6]) for r in samples]
        total = [a+b for a, b in zip(render, upload)]
        p95 = ceil(.95 * len(total)) - 1
        half = len(total) // 2
        print(f"{path:7} {mean(render):6.3f} {median(render):6.3f} "
              f"{sorted(render)[p95]:6.3f} {mean(prep):6.3f} "
              f"{mean(upload):7.3f} {mean(total):7.3f} {sorted(total)[p95]:10.3f} "
              f"{mean(total[:half]):8.3f} {mean(total[half:]):7.3f}")
    rows = runs["cache"][0][window]
    rebuilt = sum(int(r[9]) for r in rows)
    vertices = sum(int(r[10]) for r in rows)
    print(f"Expanded {rebuilt}/{vertices}, reused {1-rebuilt/vertices:.3%}")

a, b = runs["cache"]
if [r[7:] for r in a] != [r[7:] for r in b]:
    raise ValueError("inconsistent cache decisions")
print("Resets", sum(int(r[11]) for r in a), "peak expanded bytes", max(int(r[12]) for r in a))
rgb = read("verify-gl", "rgb")
print("RGB pixels over 2", sum(int(r[3]) for r in rgb), "max delta", max(int(r[5]) for r in rgb))
