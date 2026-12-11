#!/usr/bin/env python3
"""What could differ between two measured runs of okarina-linux on the RG DS under BananaOS
(ROADMAP item 147, spike S39): the device's state before and after one run, as tools/linux-measure.sh
reads it over SSH (its STATE command), summed up in one line.

Usage: python3 tools/linux-state.py <state-start> <state-end>
Prints "linux-state: ..." with: the uptime, the GPU's devfreq governor and frequency and its time by
frequency over the run (trans_stat's time(ms) column, end less start), the CPU's cpufreq governor and
its time by frequency over the run (stats/time_in_state, in 10 ms units: end less start) with the mean
frequency, each thermal zone at the start and the end, and whether banana-ui is parked (a bind mount
over /usr/bin/banana-ui) or running. Exit 2: a file missing or holding none of it.

The files' lines (the STATE command's output): "uptime <s>", "gpu <governor> <Hz>" then
"gpu-trans" and devfreq's trans_stat table, "cpu <governor> <kHz>" then "cpu-time" and cpufreq's
time_in_state ("<kHz> <10 ms>"), "temp <zone type> <milli-C>", "banana-ui parked <n> running <n>".
The trans_stat format is the kernel's devfreq sysfs table (a row per frequency, "<Hz>:" then the
transition counts and the time in ms last, the current row marked "*"); time_in_state is
cpufreq's stats file. Both are read as they show on the device, nothing else assumed.
"""
import sys


def parse(path):
    st = {"gpu_ms": {}, "cpu_t": {}, "temp": {}}
    mode = None
    with open(path, errors="replace") as f:
        for raw in f:
            w = raw.split()
            if not w:
                continue
            if w[0] == "uptime" and len(w) == 2:
                st["uptime"] = float(w[1])
                mode = None
            elif w[0] == "gpu" and len(w) == 3:
                st["gpu"] = (w[1], int(w[2]))
                mode = None
            elif w[0] == "gpu-trans":
                mode = "gpu"
            elif w[0] == "cpu" and len(w) == 3:
                st["cpu"] = (w[1], int(w[2]))
                mode = None
            elif w[0] == "cpu-time":
                mode = "cpu"
            elif w[0] == "temp" and len(w) == 3:
                st["temp"][w[1]] = int(w[2]) / 1000.0
                mode = None
            elif w[0] == "banana-ui" and len(w) == 5:
                st["ui"] = (int(w[2]), int(w[4]))
                mode = None
            elif mode == "gpu":
                s = raw.replace("*", " ").strip()
                head, _, rest = s.partition(":")
                if head.strip().isdigit() and rest.split():
                    st["gpu_ms"][int(head)] = int(rest.split()[-1])
            elif mode == "cpu" and len(w) == 2 and w[0].isdigit() and w[1].isdigit():
                st["cpu_t"][int(w[0])] = int(w[1])
    return st


def shares(a, b):
    d = {k: b.get(k, 0) - a.get(k, 0) for k in b}
    tot = sum(v for v in d.values() if v > 0)
    return d, tot


def main(argv):
    if len(argv) != 3:
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    try:
        a, b = parse(argv[1]), parse(argv[2])
    except OSError as e:
        print(f"linux-state: {e}", file=sys.stderr)
        return 2
    if "uptime" not in a or "uptime" not in b:
        print("linux-state: no state in the files (no uptime line)", file=sys.stderr)
        return 2
    out = [f"uptime {a['uptime']:.0f}-{b['uptime']:.0f} s"]
    if "gpu" in b:
        d, tot = shares(a["gpu_ms"], b["gpu_ms"])
        by = " ".join(f"{k // 1000000} {100.0 * v / tot:.1f} %" for k, v in sorted(d.items(), reverse=True)
                      if v > 0) if tot > 0 else "none"
        out.append(f"gpu {b['gpu'][0]} {b['gpu'][1] // 1000000} MHz at the end, time by MHz {by}")
    if "cpu" in b:
        d, tot = shares(a["cpu_t"], b["cpu_t"])
        if tot > 0:
            by = " ".join(f"{k // 1000} {100.0 * v / tot:.1f} %" for k, v in sorted(d.items(), reverse=True)
                          if v > 0)
            mean = sum(k * v for k, v in d.items() if v > 0) / tot / 1000.0
            out.append(f"cpu {b['cpu'][0]}, time by MHz {by}, mean {mean:.0f} MHz")
        else:
            out.append(f"cpu {b['cpu'][0]}, time by MHz none")
    if b["temp"]:
        out.append("temp " + " ".join(f"{z} {a['temp'].get(z, float('nan')):.1f}->{t:.1f} C"
                                      for z, t in sorted(b["temp"].items())))
    if "ui" in b:
        out.append(f"banana-ui parked {b['ui'][0]} running {b['ui'][1]}")
    print("linux-state: " + "; ".join(out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
