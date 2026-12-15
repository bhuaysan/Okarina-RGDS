#!/usr/bin/env python3
"""The RG DS Plus's acceptance, judged from what tools/linux/accept.sh left.

Usage: python3 tools/linux/accept.py <out>     (accept.sh report calls it; <out> is PLAY_OUT)

Prints "P<n> <name>: pass|fail|not measured - <numbers>" for P1 to P7, the runs' own lines
indented before them. The criteria: docs/architecture/09-performance.md, "The ship gate on the
RG DS Plus". The newest folder of each kind under <out>/accept counts, and the newest
<out>/*-accept-played. A criterion fails as soon as one measured run fails it; it passes only when
every run it asks for was made. Exit 0 whatever the verdicts, 2 when <out> cannot be read.
"""
import glob
import importlib.util
import os
import re
import sys

FLOOR_KB = 256 * 1024     # P3: MemAvailable never under this
DROP_KB = 32 * 1024       # P3: round 2's lowest under round 1's, by at most this
SCENES = ("kokiri", "hyrule", "boss")
BATTERY_AH = 4.247        # the Plus's charge_full_design (2026-12-15)
STRETCH = 60              # seconds of the worst stretch printed beside a verdict
BAD = re.compile(r"pica: STOP|Killed|MESA: error|player mode: the draw is left out")
# A memory line's names and how many values each has; play.sh's SAMPLER writes them.
FIELDS = {"avail": 1, "free": 1, "shmem": 1, "cmafree": 1, "app-rss": 1, "guest-rss": 1, "temp": 1,
          "gpu": 2, "cpu": 2, "gputemp": 1, "cool": 2, "cpumax": 1, "gpumax": 1, "bat": 4,
          "charger": 1, "light": 2}

_spec = importlib.util.spec_from_file_location(
    "perf_attribute", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "perf-attribute.py"))
perf = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(perf)


def read(path):
    try:
        with open(path, errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def samples(path):
    """mem.txt's lines as {name: [values]}, "up" the uptime; a missing value is left out."""
    out = []
    for line in read(path).splitlines():
        w = line.split()
        if len(w) < 4 or w[0] != "mem":
            continue
        s, i = {"up": [float(w[1])]}, 2
        while i < len(w):
            name, i = w[i], i + 1
            vals = []
            while i < len(w) and w[i] not in FIELDS and len(vals) < FIELDS.get(name, 0):
                vals.append(w[i])
                i += 1
            if len(vals) == FIELDS.get(name):
                s[name] = vals
        out.append(s)
    return out


def nums(mem, name, i=0):
    out = []
    for s in mem:
        try:
            out.append(int(s[name][i]))
        except (KeyError, ValueError):
            pass
    return out


def worst_stretch(log):
    """The lowest on-time share of either panel over STRETCH seconds in a row, the transition
    seconds left out as perf-attribute.py leaves them out; None when the log has no such stretch."""
    try:
        secs = perf.parse_app(log)["seconds"]
    except (SystemExit, OSError):
        return None
    if len(secs) < STRETCH or any(s.display is None for s in secs):
        return None
    own = [any(d["pauses"] for d in s.display) or
           all(d["on"] + d["late"] + d["early"] == 0 for d in s.display) for s in secs]
    low = None
    for a in range(len(secs) - STRETCH + 1):
        for k in (0, 1):
            on = bad = 0
            for i in range(a, a + STRETCH):
                if not any(own[max(0, i - 1):i + 2]):
                    d = secs[i].display[k]
                    on, bad = on + d["on"], bad + d["late"] + d["early"]
            if on + bad and (low is None or 100.0 * on / (on + bad) < low):
                low = 100.0 * on / (on + bad)
    return low


class Run:
    """One replay or the played run: its verdict, memory, stability."""

    def __init__(self, path, kind, scene, number):
        self.path, self.kind, self.scene, self.number = path, kind, scene, number
        self.name = "%s %s %s" % (kind, scene, number)
        self.mem = samples(os.path.join(path, "mem.txt"))
        text = read(os.path.join(path, "verdict.txt"))
        last = text.strip().splitlines()[-1] if text.strip() else ""
        self.locked = {"perf: END": True, "perf: SLOW": False}.get(" ".join(last.split()[:2]))
        self.last = last or "no verdict"
        shares = dict(re.findall(r"^attribute: (top|bottom) on time outside transition seconds "
                                 r"([0-9.]+) %", text, re.M))
        late2 = [int(x) for x in re.findall(r"2\+ late outside transition seconds ([0-9]+)", text)]
        silence = re.search(r"counted \([^)]*\) ([0-9.]+) %", text)
        under = re.search(r"seconds with underruns outside transition seconds ([0-9]+)", text)
        log = os.path.join(path, "okarina.log")
        stretch = worst_stretch(log)
        fps = re.search(r"^MEASURE interval .*? mean ([0-9.]+);", read(log), re.M)
        self.numbers = "top %s %%, bottom %s %% on time, %s late by 2+, silence %s %%, %s s with underruns" % (
            shares.get("top", "?"), shares.get("bottom", "?"), "+".join(map(str, late2)) or "?",
            silence.group(1) if silence else "?", under.group(1) if under else "?")
        if stretch is not None:
            self.numbers += ", worst %d s %.2f %%" % (STRETCH, stretch)
        if fps:
            self.numbers += ", mean %s frames shown a second" % fps.group(1)
        self.faults = []
        lines = read(log).splitlines()
        if not any(x.startswith("END ok") for x in lines):
            self.faults.append("no END ok")
        bad = [x for x in lines if BAD.search(x)]
        if bad:
            self.faults.append("%d lines such as: %s" % (len(bad), bad[0][:100]))
        avail = nums(self.mem, "avail")
        self.low = min(avail) if avail else None
        self.oom = self.killed()

    def killed(self):
        """dmesg's out-of-memory lines of this run: the kernel's log keeps older ones too."""
        start = self.mem[0]["up"][0] - 30 if self.mem else 0.0
        n = 0
        for line in read(os.path.join(self.path, "device.txt")).splitlines():
            if re.search("out of memory|oom-kill", line, re.I):
                t = re.match(r"\[ *([0-9.]+)\]", line)
                n += t is None or float(t.group(1)) >= start
        return n


class Report:
    def __init__(self, out):
        self.out = out

    def folder(self, kind):
        found = sorted(glob.glob(os.path.join(self.out, "accept", "*-" + kind)))
        return found[-1] if found else None

    def runs(self, folder):
        out = []
        for line in read(os.path.join(folder, "runs.txt")).splitlines() if folder else []:
            kind, scene, number, name = line.split()
            out.append(Run(os.path.join(self.out, "replays", name), kind, scene, number))
        return out


def say(n, name, ok, text):
    """ok: True pass, False fail, None not measured."""
    print("P%d %s: %s - %s" % (n, name, {True: "pass", False: "fail", None: "not measured"}[ok], text))


def verdict(bad, complete):
    return False if bad else True if complete else None


def span(values, scale, unit):
    return "%.1f to %.1f %s" % (min(values) / scale, max(values) / scale, unit) if values else "? " + unit


def chain_lines(runs):
    mem = [s for r in runs for s in r.mem]
    cool = nums(mem, "cool", 0) + nums(mem, "cool", 1)
    up = [s["up"][0] for s in mem]
    gaps = [b.mem[0]["up"][0] - a.mem[-1]["up"][0] for a, b in zip(runs, runs[1:]) if a.mem and b.mem]
    return ("  %.1f minutes, at most %.0f s from one run's last sample to the next one's first; CPU %s, GPU %s; "
            "cooling state at most %s; ceilings down to CPU %s, GPU %s MHz" % (
                (up[-1] - up[0]) / 60 if up else 0, max(gaps) if gaps else 0,
                span(nums(mem, "temp"), 1000, "C"), span(nums(mem, "gputemp"), 1000, "C"),
                max(cool) if cool else "?",
                "%d" % (min(nums(mem, "cpumax")) / 1000) if nums(mem, "cpumax") else "?",
                "%d" % (min(nums(mem, "gpumax")) / 1e6) if nums(mem, "gpumax") else "?"))


def power(runs):
    """(mean W, hours from the mean current, charge in % at the start and end, minutes)."""
    mem = [s for r in runs for s in r.mem if s.get("charger") == ["0"] and "bat" in s]
    amp, volt = [abs(x) / 1e6 for x in nums(mem, "bat", 2)], [x / 1e6 for x in nums(mem, "bat", 3)]
    cap, up = nums(mem, "bat", 1), [s["up"][0] for s in mem]
    if len(amp) < 2 or len(amp) != len(volt) or not cap or sum(amp) == 0:
        return None
    return (sum(a * v for a, v in zip(amp, volt)) / len(amp), BATTERY_AH / (sum(amp) / len(amp)),
            cap[0], cap[-1], (up[-1] - up[0]) / 60)


def main(argv):
    if len(argv) != 1 or not os.path.isdir(argv[0]):
        sys.stderr.write("accept: no folder %s\n" % " ".join(argv))
        return 2
    rep = Report(argv[0])
    folders = {k: rep.folder(k) for k in ("rate", "first", "heat-charger", "heat-battery")}
    runs = {k: rep.runs(f) for k, f in folders.items()}
    played_dir = sorted(glob.glob(os.path.join(argv[0], "*-accept-played")))
    played = Run(played_dir[-1], "played", "free", "1") if played_dir else None
    for k, f in folders.items():
        if f is None:
            continue
        print("%s: %s" % (k, f))
        print("  " + "; ".join(read(os.path.join(f, "conditions.txt")).strip().splitlines()))
        for r in runs[k]:
            print("  %s%s: %s; %s; lowest available %s" % (
                r.name, " (not counted)" if r.number == "0" else "", r.last, r.numbers,
                "%d MB" % (r.low // 1024) if r.low is not None else "not read"))
        if k.startswith("heat"):
            print(chain_lines(runs[k]))
    if played:
        print("played: %s" % played.path)

    # P1
    counted = [r for r in runs["rate"] if r.number != "0"]
    slow = [r for r in counted if r.locked is False]
    judged = [r for r in counted if r.locked is not None]
    per = ", ".join("%s %d of %d" % (s, sum(r.locked is True for r in counted if r.scene == s),
                                     sum(r.scene == s for r in counted)) for s in SCENES)
    say(1, "rate", verdict(slow, len(judged) == 9),
        "locked: %s" % per if counted else "no run (accept.sh rate)")

    # P2
    bad, done, text = False, True, []
    for k in ("heat-charger", "heat-battery"):
        rs, f = runs[k], folders[k]
        what = k.split("-")[1]
        if f and os.path.exists(os.path.join(f, "power-changed")):
            rs = []
        last = [r for r in rs if r.number == "2" and r.scene in ("hyrule", "boss")]
        if len(last) < 2 or any(r.locked is None for r in last):
            done = False
            text.append("%s: no whole chain" % what)
            continue
        bad |= any(not r.locked for r in last)
        text.append("%s: %s" % (what, ", ".join("%s 2 %s (%s)" % (
            r.scene, "locked" if r.locked else "not locked", r.numbers) for r in last)))
    say(2, "heat", verdict(bad, done), "; ".join(text))

    # P3 and P4: every run
    every = [r for rs in runs.values() for r in rs] + ([played] if played else [])
    missing = [k for k in folders if not runs[k]] + ([] if played else ["played"])
    short = [k for k, n in (("rate", 12), ("first", 1), ("heat-charger", 6), ("heat-battery", 6))
             if runs[k] and len(runs[k]) < n]
    rest = ("; not made: " + ", ".join(missing + [s + " (cut short)" for s in short])) if missing + short else ""
    bad, text = [], []
    for r in every:
        if r.low is not None and r.low < FLOOR_KB:
            bad.append("%s fell to %d MB" % (r.name, r.low // 1024))
        if r.oom:
            bad.append("%s has %d out-of-memory lines" % (r.name, r.oom))
    unread = [r.name for r in every if r.low is None]
    for k in ("heat-charger", "heat-battery"):
        low = {(r.scene, r.number): r.low for r in runs[k] if r.low is not None}
        for s in SCENES:
            if (s, "1") in low and (s, "2") in low:
                drop = low[s, "1"] - low[s, "2"]
                text.append("%s %s %+.0f MB" % (k.split("-")[1], s, -drop / 1024))
                if drop > DROP_KB:
                    bad.append("%s %s fell by %.0f MB" % (k, s, drop / 1024))
    lows = [r.low for r in every if r.low is not None]
    cma = [x for r in every for x in nums(r.mem, "cmafree")]
    shm = [x for r in every for x in nums(r.mem, "shmem")]
    app = [x for r in every for x in nums(r.mem, "app-rss")]
    guest = [x for r in every for x in nums(r.mem, "guest-rss")]
    say(3, "memory", verdict(bad, every and not rest and not unread),
        ("%slowest available %s over %d runs; round 2 against round 1: %s; not judged: CMA free %s, shmem %s, "
         "app %s, guest %s%s%s" % (
             "; ".join(bad) + "; " if bad else "", "%d MB" % (min(lows) // 1024) if lows else "?",
             len(every), ", ".join(text) or "no chain", span(cma, 1024, "MB"), span(shm, 1024, "MB"),
             span(app, 1024, "MB"), span(guest, 1024, "MB"),
             "; memory not read in " + ", ".join(unread) if unread else "", rest)) if every else "no run")
    bad = ["%s: %s" % (r.name, "; ".join(r.faults)) for r in every if r.faults]
    say(4, "stability", verdict(bad, every and not rest),
        ("%s%d of %d runs clean%s" % ("; ".join(bad) + "; " if bad else "", len(every) - len(bad),
                                      len(every), rest)) if every else "no run")

    # P5
    if not runs["first"]:
        say(5, "first start", None, "no run (accept.sh first)")
    else:
        r, f = runs["first"][0], folders["first"]
        t = dict(re.findall(r"^(game|frame) ([0-9.]+)", read(os.path.join(f, "wait.txt")), re.M))
        wait = "%.0f s" % (float(t["frame"]) - float(t["game"])) if len(t) == 2 else "not read"
        seen = read(os.path.join(f, "text-seen.txt")).strip()
        bad = r.locked is False or r.faults or seen == "no"
        say(5, "first start", verdict(bad, r.locked is not None and seen == "yes"),
            "waited %s, the progress text %s, then %s (%s)%s" % (
                wait, {"yes": "seen", "no": "NOT seen"}.get(seen, "not looked at"),
                "locked" if r.locked else "not locked" if r.locked is False else r.last, r.numbers,
                "; " + "; ".join(r.faults) if r.faults else ""))

    # P6
    if not played:
        say(6, "played run", None, "no run (play.sh start accept-played)")
    else:
        said = read(os.path.join(played.path, "said.txt")).strip()
        up = [s["up"][0] for s in played.mem]
        low = played.low is not None and played.low < FLOOR_KB
        bad = low or played.oom or played.faults or (said and said != "ok")
        say(6, "played run", verdict(bad, said == "ok" and played.low is not None),
            "%.0f minutes, lowest available %s, %s; the maintainer: %s" % (
                (up[-1] - up[0]) / 60 if up else 0,
                "%d MB" % (played.low // 1024) if played.low is not None else "not read",
                "; ".join(played.faults) or "END ok", said or "not asked (report --played)"))

    # P7
    p = power(runs["heat-battery"])
    if p is None:
        say(7, "battery", None, "no chain on battery")
    else:
        fall = p[2] - p[3]
        say(7, "battery", True, "measured, no limit: %.2f W on average, %.1f hours from %d mAh; the charge "
            "fell from %d to %d %% in %.0f minutes%s" % (
                p[0], p[1], BATTERY_AH * 1000, p[2], p[3], p[4],
                ", so %.1f hours" % (p[4] / 60 * 100 / fall) if fall > 0 else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
