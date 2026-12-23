"""Validate the two-screen replay before comparing the timing series."""
from math import ceil
from pathlib import Path
from statistics import mean, median
import sys

root = Path(sys.argv[1])
frames = list(range(9900, 10080))
series = ("reuse", "preload", "sync", "dma")
prefix = next((p for p in series if (root / f"{p}-progress.log").exists()), "live")
sharing = prefix != "live"


def rows(name, kind="live", screen=None):
    lines = (root / f"{prefix}-{name}.log").read_text().splitlines()
    data = [s.split() for s in lines if s.startswith(kind + " ")]
    if screen is not None:
        data = [r for r in data if int(r[2]) == screen]
    if [int(r[2 if kind == "live" else 1]) for r in data] != frames:
        raise ValueError(f"{name} incomplete or out of order")
    if kind == "live":
        mode = name.removeprefix("verify-").removeprefix("diag-").rstrip("1234")
        if any(s.startswith("cpu ") for s in lines) != name.startswith("diag-"):
            raise ValueError(f"{name} unexpected profiling mode")
        if sharing and mode in series:
            if not any(s.startswith("DMA-BUF linear RGBA8 ") for s in lines):
                raise ValueError(f"{name} missing DMA-BUF export")
            if any(float(r[6]) or float(r[7]) for r in data):
                raise ValueError(f"{name} unexpected readback or upload")
        setup = [s.split() for s in lines if s.startswith("catalogue ")]
        if len(setup) != int(mode in ("preload", "reuse")):
            raise ValueError(f"{name} unexpected catalogue setup")
        if setup:
            print(name, "setup files, bytes, ms", *setup[0][1:])
        if any(r[1] != ("vk" if mode == "direct" else mode) for r in data):
            raise ValueError(f"{name} unexpected renderer")
    return data


progress = [root / f"{prefix}-progress.log"]
if not sharing:
    progress += [*root.glob("stage-progress.log"), *root.glob("cached-progress.log")]
for path in progress:
    log = path.read_text()
    if not log.endswith("finished\n"):
        raise ValueError(f"{path} incomplete")
    if sharing:
        endpoints = [r.split() for r in log.splitlines() if "MemAvailable" in r]
        count = {"dma": 18, "sync": 14, "preload": 22, "reuse": 22}[prefix]
        if len(endpoints) != count or any(r[1:3] != ["performance", "800000000"]
                                          for r in endpoints):
            raise ValueError("unexpected governor or clock at a timing endpoint")
paths = {
    "live": ("gl", "vk", "direct", "staged", "cached"),
    "dma": ("gl", "cached", "dma"),
    "sync": ("gl", "dma", "sync"),
    "preload": ("gl", "sync", "preload"),
    "reuse": ("gl", "preload", "reuse"),
}[prefix]
runs = {path: [rows(path + str(i)) for i in (1, 2)] for path in paths}
expected = [r[8:13] for r in runs[paths[1]][0]]
checks = []
for path, pair in runs.items():
    samples = list(pair)
    if path != "direct" and (prefix in ("live", "dma") or path == prefix):
        name = "verify-" + path
        samples.append(rows(name))
        if path != "gl":
            checks.append(name)
    if path != "gl" and any([r[8:13] for r in run] != expected for run in samples):
        raise ValueError(f"{path} inconsistent geometry or textures")
if not sharing:
    runs["gl-last"] = [rows("gl3"), rows("gl4")]

for path in checks:
    if any(int(r[2]) for r in rows(path, "origin")):
        raise ValueError(f"{path} mismatch with Vulkan draw replay")
    for screen in (0, 1):
        rgb = rows(path, "rgb", screen)
        if rgb != rows(checks[0], "rgb", screen):
            raise ValueError("RGB comparison changed with handoff")
        print(path, "screen", screen, "changed", sum(int(r[3]) for r in rgb),
              "over2", sum(int(r[4]) for r in rgb), "max", max(int(r[5]) for r in rgb))

if prefix in ("sync", "preload", "reuse"):
    print("sync vkDraw ends at sync_fd export. glEnd includes the final Vulkan fence wait.")
for start, stop in ((9960, 10038), (10038, 10080), (9960, 10080)):
    window = slice(start - 9900, stop - 9900)
    print(f"Frames {start}..{stop-1} (ms)")
    print("path      mean median    p95  pass1  pass2 vkDraw  copy upload  stage  glEnd   >30fps-budget")
    for path, pair in runs.items():
        data = pair[0][window] + pair[1][window]
        total = [float(r[3]) for r in data]
        half = len(total) // 2
        times = [mean(total), median(total), sorted(total)[ceil(.95 * len(total)) - 1],
                 mean(total[:half]), mean(total[half:])]
        # Upload includes the optional sequential copy (stage).
        times += [mean(float(r[i]) if len(r) > i else 0 for r in data)
                  for i in (5, 6, 7, 13, 4)]
        print(f"{path:7}", " ".join(f"{v:6.3f}" for v in times),
              sum(t > 1000 / 30 for t in total), "/", len(total))
    print("draws calls expanded vertices texture-decodes",
          *[sum(map(int, col)) for col in zip(*expected[window])])

if prefix in ("preload", "reuse"):
    # Decode is part of textures. The frame includes work outside the markers.
    print("frame total_ms (unprofiled), then diagnostic thread CPU ms")
    print("path frame total cpu geometry configVS textures texGLSL fragment catalogue pack decode submit pairs reads bytes")
    reference = None
    for path in paths[1:]:
        profiles = []
        overhead = []
        for i, control in enumerate(runs[path], 1):
            name = f"diag-{path}{i}"
            sample = rows(name)
            if [r[8:13] for r in sample] != expected:
                raise ValueError(f"{name} draw counters changed")
            cpu = rows(name, "cpu")
            wall = rows(name, "wall")
            if any(len(r) != 15 or r[12:] != w[12:] for r, w in zip(cpu, wall)):
                raise ValueError(f"{name} inconsistent markers")
            if path in ("preload", "reuse") and any(int(r[13]) for r in cpu):
                raise ValueError(f"{name} read a shader file inside the replay")
            profiles.append(cpu)
            overhead += [float(r[3]) - float(c[3]) for r, c in zip(sample[60:], control[60:])]
        if [r[12:] for r in profiles[0]] != [r[12:] for r in profiles[1]]:
            raise ValueError(f"{path} inconsistent shader or decode counts")
        decisions = [(r[12], r[14]) for r in profiles[0]]
        if reference is not None and decisions != reference:
            raise ValueError(f"{path} new shader pairs or decoded bytes changed")
        reference = decisions
        for frame in (9964, 9966, 9968, 9970, 9972):
            j = frame - frames[0]
            total = mean(float(run[j][3]) for run in runs[path])
            phases = [mean(float(run[j][k]) for run in profiles) for k in range(2, 12)]
            print(path, frame, f"{total:.3f}", *(f"{v:.3f}" for v in phases), *profiles[0][j][12:])
        measured = [r for run in runs[path] for r in run[60:]]
        print(path, "unprofiled max ms", max(float(r[3]) for r in measured),
              "over budget frames", [r[2] for r in measured if float(r[3]) > 1000 / 30])
        print(path, "mean profiling overhead ms", round(mean(overhead), 3))
