"""Compare Plus engine counters without mixing synchronized and timed runs."""
from collections import defaultdict
from math import ceil
from pathlib import Path
from statistics import mean
import sys

root = Path(sys.argv[1])
series = {"gpu": ["gl", "reuse"], "mixed": ["reuse", "mixed"],
          "packed": ["reuse", "padded", "packed"],
          "vertex": ["packed", "branch", "vary", "address", "math"],
          "commands": ["address", "keep", "pair", "refit"],
          "native": ["packed", "pair", "native"],
          "extra": ["native", "uv", "fold", "both"]}
prefix, = [name for name in series if (root / f"{name}-progress.log").exists()]
modes = series[prefix]
checks = {"gpu": [], "mixed": ["mixed"], "packed": ["packed", "padded"],
          "vertex": modes[1:], "commands": modes[1:], "native": ["native"],
          "extra": modes[1:]}[prefix]
profiles = {"vertex": ("whole-",), "commands": (), "native": (), "extra": ()}.get(
    prefix, ("whole-", "split-"))
trials = 2 * (len(set(["gl", *modes])) + len(modes) * len(profiles)) + len(checks) + (prefix == "native")
progress = (root / f"{prefix}-progress.log").read_text().splitlines()
endpoints = [s.split() for s in progress if "MemAvailable" in s]
if progress[-1] != "finished" or len(endpoints) != 2 * trials:
    raise ValueError("incomplete trials")
if any(r[1:3] != ["performance", "800000000"] or r[4:6] != ["0", "0"] for r in endpoints):
    raise ValueError("unexpected clock or cooling state")

frames = list(range(9900, 10080))
commands = {}
rebuilt = {}
packing = {}
arena = {}
images = {}
draws = {}
decisions = {}
timing = defaultdict(list)
warmup = defaultdict(list)
engines = defaultdict(list)


def trial(kind, mode, run):
    name = f"{prefix}-{kind}{mode}{run}"
    lines = (root / (name + ".log")).read_text().splitlines()

    def rows(tag):
        return [s.split() for s in lines if s.startswith(tag + " ")]

    def require(ok):
        if not ok:
            raise ValueError(f"{name} invalid sample or pass attribution")

    data = rows("live")
    require([int(r[2]) for r in data] == frames and all(r[1] == mode for r in data))
    if mode != "gl":
        require(len(rows("DMA-BUF")) == 1 and len(rows("catalogue")) == 1)
        if prefix in ("packed", "vertex", "commands", "native", "extra"):
            # The two packed variants use the same allocation classes.
            # Recycling slots across formats in the float control can
            # change which frame rebuilds an otherwise identical mesh.
            key = {"reuse": "float", "refit": "refit"}.get(mode, "native")
            counts = [int(r[10]) for r in data]
            require(rebuilt.setdefault(key, counts) == counts)
        for r in data:
            # Number of source draws, API calls, input indices and texture decodes.
            shape = r[8:10] + r[11:13]
            require(draws.setdefault(r[2], shape) == shape and float(r[6]) == float(r[7]) == 0)
    if mode in ("keep", "pair", "refit", "native", "uv", "fold", "both"):
        cache = rows("commands")
        require([int(r[1]) for r in cache] == frames)
        shader = mode if mode in ("uv", "fold", "both") else "address"
        for k, r in enumerate(cache):
            require(r[2] == shader and int(r[3]) in (0, 1))
            require(int(r[4]) == 0 or mode == "refit")
            require(commands.setdefault((mode, k), r[3:]) == r[3:])
    else:
        require(not rows("commands"))
    if mode in ("padded", "packed") or (prefix in ("vertex", "commands", "native", "extra") and mode != "gl"):
        records = rows("packing")
        require([int(r[1]) for r in records] == frames)
        for sample, record in zip(data, records):
            k, count, vertices, stride, used = map(int, record[1:])
            require(0 < count <= int(sample[8]) and 0 < vertices <= int(sample[11]))
            require(stride == (128 if mode == "padded" else 36))
            require(packing.setdefault(k, (count, vertices)) == (count, vertices))
            require(arena.setdefault((mode, k), used) == used)
    else:
        require(not rows("packing"))
    if mode == "mixed":
        indices = rows("indices")
        require([int(r[1]) for r in indices] == frames)
        for r in indices:
            require(decisions.setdefault(int(r[1]), r[2:]) == r[2:])
    if kind == "verify-":
        origin = rows("origin")
        require([int(r[1]) for r in origin] == frames and all(int(r[2]) == 0 for r in origin))
        for panel in ("0", "1"):
            rgb = [r for r in rows("rgb") if r[2] == panel]
            require([int(r[1]) for r in rgb] == frames)
            require(images.setdefault(panel, rgb) == rgb)
            print("RGB", panel, "changed", sum(int(r[3]) for r in rgb),
                  "over2", sum(int(r[4]) for r in rgb), "max", max(int(r[5]) for r in rgb))
        return
    if kind == "check-":
        require(not rows("engine") and not rows("origin"))
        return
    if not kind:
        require(not rows("engine") and not rows("origin"))
        warmup[mode].extend(data[:60])
        timing[mode].extend(data[60:])
        return

    # Both queues are idle at split boundaries. Check the actual draw mask,
    # client and transfer order before assigning any time to a pass.
    samples = iter(rows("engine"))
    clients = ["gl"] if mode == "gl" else ["gl", "vk"]
    for frame in frames:
        passes = []
        if kind == "split-":
            passes += [("draw", 400, 1), ("copy", 400, 0)]
            if frame % 2:
                passes += [("draw", 320, 2), ("copy", 320, 0)]
        passes.append(("end", 0, 0))
        v = f = 0
        for phase, height, mask in passes:
            for client in clients:
                r = next(samples, None)
                require(r and r[1:6] == [str(frame), phase, str(height), str(mask), client])
                vertex, fragment = map(int, r[6:])
                v += vertex
                f += fragment
                if prefix == "vertex" and client == "vk" and frame >= 9960:
                    require(vertex > 0 and fragment > 0)
                    engines[mode, "vulkan"].append((frame, vertex, fragment))
                if kind == "whole-" or frame < 9960:
                    continue
                owner = clients[-1] if (phase, height) == ("draw", 400) else "gl"
                if phase == "end" or client != owner:
                    require(vertex == fragment == 0)
                else:
                    require(vertex > 0 and fragment > 0)
                    engines[mode, f"{phase}{height}"].append((frame, vertex, fragment))
        if frame >= 9960:
            require(v > 0 and f > 0)
            engines[mode, kind[:-1]].append((frame, v, f))
    require(next(samples, None) is None)


for run in (1, 2):
    for mode in dict.fromkeys(["gl", *modes]):
        trial("", mode, run)
    for mode in modes:
        for kind in profiles:
            trial(kind, mode, run)
for mode in checks:
    if prefix in ("vertex", "commands", "native", "extra"):
        print("Checking", mode)
    trial("verify-", mode, "")
if prefix == "mixed":
    print("Mean indexed draws and reduction in vertex span per frame",
          *[mean(int(decisions[k][i]) for k in frames[60:]) for i in (0, 1)])

if prefix == "packed":
    for mode in ("packed", "padded"):
        print(mode, "peak arena bytes", max(arena[mode, k] for k in frames))
    print("Rebuilt vertices after warm-up", {k: sum(v[60:]) for k, v in rebuilt.items()})
    print("Rebuild differences (frame, float, native)",
          [(k, a, b) for k, a, b in zip(frames, rebuilt["float"], rebuilt["native"]) if a != b])
    selected = sum(packing[k][1] for k in frames[60:])
    total = sum(int(r[11]) for r in timing["reuse"][:120])
    print("Packed draws", sum(packing[k][0] for k in frames[60:]),
          "vertices", selected, "/", total,
          "nominal bytes", total * 128 - selected * (128 - 36), "/", total * 128)
if prefix == "native":
    trial("check-", "native", "")
    if any(commands["pair", i] != commands["native", i] for i in range(len(frames))):
        raise ValueError("command reuse changed with direct shader lookup")
if prefix == "extra":
    if any(commands[mode, i] != commands["native", i]
           for mode in modes[1:] for i in range(len(frames))):
        raise ValueError("command reuse changed with vertex specialization")
    for mode, data in warmup.items():
        total = [float(r[3]) for r in data + timing[mode]]
        print(mode, "including warm-up, mean", round(mean(total), 4),
              "max", max(total), "over budget", sum(t > 1000/30 for t in total),
              "warm-up misses", [int(r[2]) for r in data if float(r[3]) > 1000/30])
if prefix in ("commands", "native", "extra"):
    for mode in modes[1:]:
        hits = [int(commands[mode, k][0]) for k in range(60, 180)]
        print(mode, "command hits", sum(hits), "refreshed slots",
              sum(int(commands[mode, k][1]) for k in range(60, 180)))
        for hit in (0, 1):
            values = [float(r[5]) for h, r in zip(hits * 2, timing[mode]) if h == hit]
            if values:
                print(mode, "hit", hit, "record and submit", round(mean(values), 4))
if prefix in ("packed", "vertex", "commands", "native", "extra"):
    for mode, data in timing.items():
        print(mode, "pass means", *(round(mean(float(r[3]) for r in run), 4)
                                    for run in (data[:120], data[120:])),
              "max", max(float(r[3]) for r in data),
              "record through submit", round(mean(float(r[5]) for r in data), 4))

for lo, hi in ((9960, 10038), (10038, 10080), (9960, 10080)):
    print(f"Frames {lo}..{hi-1}, unprofiled mean, p95, wait, >budget, samples")
    for mode, data in timing.items():
        window = [r for r in data if lo <= int(r[2]) < hi]
        total = sorted(float(r[3]) for r in window)
        print(mode, f"{mean(total):.3f} {total[ceil(.95 * len(total))-1]:.3f}",
              f"{mean(float(r[4]) for r in window):.3f}", sum(t > 1000/30 for t in total), len(total))
    if not profiles:
        continue
    print("Engine ms per occurrence, vertex/tiler and fragment, then last minus first")
    phases = ("draw400", "copy400", "draw320", "copy320", "split", "whole")
    for key in (("vulkan", "whole") if prefix == "vertex" else phases):
        values = []
        for mode in modes:
            window = [r for r in engines[mode, key] if lo <= r[0] < hi]
            values.extend(mean(r[i] for r in window) / 1e6 for i in (1, 2))
        delta = [values[-2] - values[0], values[-1] - values[1]]
        print(key, len(window), *modes, *(f"{v:.3f}" for v in values + delta))
