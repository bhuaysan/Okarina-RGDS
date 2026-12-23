"""Check the two-screen boss trials and compare the same guest frames."""
from math import ceil
from pathlib import Path
from statistics import mean
import sys

root = Path(sys.argv[1])
prefix, = [p for p in ("dual", "early") if (root / f"{p}-progress.log").exists()]
a, b = ("both", "dual") if prefix == "dual" else ("dual", "early")
stages = ["gl1", a+"1", b+"1", b+"2", a+"2", "gl2", "verify-"+b, "verify-"+a]
progress = (root / f"{prefix}-progress.log").read_text().splitlines()
endpoints = [s.split() for s in progress if "MemAvailable" in s]
if (progress[-1] != "finished" or
        [r[0] for r in endpoints] != [v for tag in stages for v in (tag, "end")] or
        any(r[1:3] != ["performance", "800000000"] or r[4:6] != ["0", "0"] for r in endpoints)):
    raise ValueError("incomplete trial or unexpected clocks or cooling")
frames = list(range(9900, 10080))
shapes, images, upper, timings = {}, {}, {}, {}


def trial(mode, run):
    name = f"{prefix}-" + (mode + str(run) if run else "verify-" + mode)
    lines = (root / (name + ".log")).read_text().splitlines()

    def require(ok):
        if not ok:
            raise ValueError(f"{name} unexpected sample, GPU, draw count or image comparison")

    def rows(tag):
        return [s.split() for s in lines if s.startswith(tag + " ")]

    live = rows("live")
    require([int(r[2]) for r in live] == frames and all(r[1] == mode for r in live))
    require(not rows("engine") and not rows("wall"))
    require(bool(rows("GL")) == (mode in ("gl", "both")))
    require(bool(rows("DMA-BUF")) == (mode == "both"))
    if mode != "gl":
        require(len(rows("catalogue")) == 1 and any(s.startswith("boss: Mali-G52") for s in lines))
        dual = mode != "both"
        screens = rows("screens")
        require([int(r[1]) for r in screens] == (frames if dual else []))
        require(rows("submitted") == ([["submitted", str(k), "0" if k % 2 else "-1"]
                                       for k in frames] if mode == "early" else []))
        identity = ([r[8:13] for r in live], rows("packing"), rows("commands"), screens)
        require(shapes.setdefault(dual, identity) == identity)
        for i, r in enumerate(live):
            require(float(r[6]) == float(r[7]) == 0)
            n = 9 if dual and frames[i] % 2 else 0
            key = int(r[8]) - n, int(r[9]) - n
            require(upper.setdefault(i, key) == key)
            if dual:
                require([int(x) for x in screens[i][2:4]] == [key[1], n])
        if dual and run == 1:
            print(mode, "upper/lower calls and cache hits after warm-up",
                  *[sum(int(r[j]) for r in screens[60:]) for j in range(2, 6)])
    if run:
        require(not rows("rgb") and not rows("origin"))
        timings.setdefault(mode, []).extend(live)
        return
    require(rows("origin") == [["origin", str(k), "0", "0", "0"] for k in frames])
    for panel in ("0", "1"):
        rgb = [r for r in rows("rgb") if r[2] == panel]
        require([int(r[1]) for r in rgb] == frames)
        if panel == "0" or mode != "both":
            require(images.setdefault(panel, rgb) == rgb)
        changed = sum(int(r[3]) for r in rgb)
        maximum = max(int(r[5]) for r in rgb)
        print(mode, "RGB", panel, "changed", changed,
              "above 2", sum(int(r[4]) for r in rgb), "max", maximum)
        if panel == "1":
            require(maximum <= int(mode != "both"))


for mode in ("gl", a, b):
    for run in (1, 2):
        trial(mode, run)
    if mode != "gl":
        trial(mode, 0)
    data = timings[mode]
    print(mode, "pass means", *(round(mean(float(r[3]) for r in data[i+60:i+180]), 4)
                               for i in (0, 180)))

for label, select in (("lightning", lambda k: 9960 <= k < 10038),
                      ("recovery", lambda k: k >= 10038),
                      ("upper only", lambda k: k >= 9960 and not k % 2),
                      ("both screens", lambda k: k >= 9960 and k % 2),
                      ("warm", lambda k: k >= 9960),
                      ("all", lambda k: True)):
    print(label, "mean p95 max wait misses samples")
    for mode, data in timings.items():
        window = [r for r in data if select(int(r[2]))]
        total = sorted(float(r[3]) for r in window)
        print(mode, f"{mean(total):.3f} {total[ceil(.95 * len(total))-1]:.3f} {total[-1]:.3f}",
              f"{mean(float(r[4]) for r in window):.3f}", sum(t > 1000/30 for t in total), len(total))
