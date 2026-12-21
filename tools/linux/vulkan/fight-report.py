"""KMS intervals and complete-run audio from the Plus encounter, game.sh."""
from bisect import bisect_right
from collections import namedtuple
from pathlib import Path
from statistics import mean
import re
import sys


def require(test, where):
    if not test:
        raise ValueError(f"Incomplete or inconsistent trace: {where}")


def intervals(panel):
    return [(k, t - prev) for (_, prev), (k, t) in zip(panel, panel[1:])]


def window(panel, lo, hi):
    gaps = [dt for k, dt in intervals(panel) if lo <= k < hi]
    require(gaps, (lo, hi))
    ticks = [0]
    for gap in gaps:
        ticks.append(ticks[-1] + round(gap * 60 / 1e9))
    # Count incoming flips in every complete sliding 60-refresh interval,
    # including windows beginning between flips.
    worst = min(bisect_right(ticks, t+60) - bisect_right(ticks, t)
                for t in range(ticks[-1]-59))
    return (f"{1e9/mean(gaps):5.2f} fps, {len(gaps)}/{hi-lo} flips, slowest {worst}, "
            f"2/3+ refreshes {sum(25e6 <= t < 41_666_667 for t in gaps)}/"
            f"{sum(t >= 41_666_667 for t in gaps)}, max {max(gaps)/1e6:.2f} ms")


def render_cost(path, app, first, end, steps):
    rows = [s.split() for s in app.splitlines() if s.startswith("DRAWCPU ")]
    parts = [s.split() for s in app.splitlines() if s.startswith("PASSES ")]
    require([int(r[1]) for r in rows] == list(range(first, end)), path)
    require(bool(parts) == ("timed" in path.name), path)
    if parts:
        require([int(r[1]) for r in parts] == list(range(first, end)), path)
    state = re.search(r"^REUSE_STATE 1 hits (\d+) of (\d+)$", app, re.M)
    require(state and 0 <= int(state[1]) <= int(state[2]) and int(state[2]), path)
    print(f"  state hits {int(state[1])/int(state[2]):.2%}, "
          f"render CPU at least 90% on {sum(s[3] >= 90 for s in steps)} steps")
    scans = re.search(r"^TEXTURE_PAGES ([01]) skipped (\d+) of (\d+)$", app, re.M)
    if scans or "pages" in path.name:
        require(scans and int(scans[1]) == ("pages" in path.name)
                and 0 <= int(scans[2]) <= int(scans[3]) and int(scans[3]), path)
        require(bool(int(scans[2])) == bool(int(scans[1])), path)
        print(f"  texture scans avoided {scans[2]}/{scans[3]}")
    regular = {}
    for start, stop in ((first+240, end-10), (14509, 14689), (16065, 16245)):
        if start < first:
            continue
        # Regular records have both passes. Comparing all active records
        # would give a different mix when fewer extra poses were generated.
        ids = range(start-first, stop-first, 2)
        require(all(int(rows[i][3]) and int(rows[i][4]) for i in ids), path)
        cpu = [float(rows[i][2]) for i in ids]
        if start == first+240:
            regular = {i+first: (float(rows[i][2]), rows[i][3:5]) for i in ids}
        p95 = sorted(cpu)[(95*len(cpu)-1)//100]
        print(f"  regular {start}..{stop-1} CPU {mean(cpu):.3f} ms, p95 {p95:.3f}, "
              f"upper calls {sum(int(rows[i][3]) for i in ids)}", end="")
        if parts:
            # Alternating wall and CPU columns for each pass boundary.
            record = mean(float(parts[i][7]) for i in ids)
            rest = mean(sum(map(float, parts[i][3::2])) for i in ids)
            print(f", record {record:.3f}, other stages {rest-record:.3f}, "
                  f"outside stages {mean(cpu)-rest:.3f}", end="")
        print()
    return regular


def match_limits(traces):
    # Compare identical records only when the samples bracketing each
    # publication agree across all runs. Limits are not actual clocks.
    common = set.intersection(*(set(t) for t in traces))
    keep = []
    for k in sorted(common):
        require(all(t[k][1] == traces[0][k][1] for t in traces), k)
        if traces[0][k][2] and all(t[k][2] == traces[0][k][2] for t in traces):
            keep.append(k)
    if keep:
        costs = [mean(t[k][0] for k in keep) for t in traces]
        print(f"  same sampled CPU limit in all runs, {len(keep)}/{len(common)} "
              "regular records, ms in run order " + " ".join(f"{c:.3f}" for c in costs))


Flow = namedtuple("Flow", "frame ns backlog written unread")


def flow_report(path, guest, steps):
    events = {"B": {}, "P": {}, "D": {}}
    last = 0
    for line in guest.splitlines():
        if not line.startswith("FLOW "):
            continue
        _, kind, *fields = line.split()
        require(kind in events and len(fields) == 5, path)
        event = Flow(*map(int, fields))
        key = event.written if kind == "D" else event.frame
        require(last <= event.ns and key not in events[kind], path)
        events[kind][key] = event
        last = event.ns
    begins, pubs, audio = events["B"], events["P"], events["D"]
    require(list(begins) == list(pubs) == list(range(15400, 16300)), path)
    require(audio and list(audio) == list(range(min(audio), max(audio)+1)), path)
    require(all(begins[k].ns <= b.ns and begins[k].written == b.written
                for k, b in pubs.items()), path)
    blocked = {int(k): int(t) for k, t in re.findall(r"^BLOCKED (\d+) (\d+) \d+$", guest, re.M)}
    for start in (15510, 15750, 15990):
        stop = start + 240
        require(start+1 in blocked and stop+1 in blocked, path)
        selected = [pubs[k] for k in range(start, stop)]
        require(all(b.written in audio and b.written+1 in audio for b in selected), path)
        lag = [(audio[b.written+1].ns-b.ns)/1e6 for b in selected]
        gaps = [(d.ns-audio[k-1].ns)/1e6 for k, d in audio.items()
                if start <= d.frame < stop and k-1 in audio]
        require(gaps and min(lag) >= 0, path)
        crossings = sum(begins[b.frame].backlog == 2 and
                        begins[b.frame].unread >= 14 > b.unread for b in selected)
        group = [s for s in steps if start <= s[0] < stop]
        low = [s for s in group if not s[5] and not s[4]]
        # An early wake can cost the free slot needed by the next publication.
        require(all(pubs[s[0]-1].ns <= s[6] for s in group), path)
        full = sum(any(begins[s[0]-i].backlog == 3 for i in (2, 1)) for s in group)
        print(f"  flow {start} wait/step {(blocked[stop+1]-blocked[start+1])/120e6:.2f} ms, "
              f"crossings {crossings}, next DSP after publish {mean(lag):.2f} ms, "
              f"max DSP gap {max(gaps):.2f} ms, omitted at low reserve {len(low)}, "
              f"steps after full queue {full}")
        # The decision on an extra pose usually falls between the even
        # publication and the next DSP write. Split by actual reserve.
        for ready, name in ((True, "ready"), (False, "low")):
            subset = [s for s in group if bool(s[4]) == ready]
            if not subset:
                continue
            # Group by the decision itself. The audio thread may read
            # again before the separately sampled STEP block count.
            before = [begins[s[0]-1] for s in subset]
            after = [pubs[s[0]-1] for s in subset]
            duration = mean(b.ns-a.ns for a, b in zip(before, after))/1e6
            decision = mean(s[6]-b.ns for s, b in zip(subset, after))/1e6
            print(f"    decision {start} {name} {len(subset)} steps, "
                  f"publish {duration:.2f} ms, to decision {decision:.2f} ms, "
                  f"mean blocks {mean(a.unread for a in before):.2f} -> "
                  f"{mean(b.unread for b in after):.2f} -> {mean(s[2] for s in subset):.2f}")


Span = namedtuple("Span", "wall cpu compare pages faults guards")


def span_report(path, guest):
    groups = {}
    for line in guest.splitlines():
        if not line.startswith("SPAN "):
            continue
        _, kind, frame, *fields = line.split()
        # The publication ends the previous record. The next DSP frame
        # can arrive before the first interpolation decision.
        k = int(frame) + (kind == "P")
        group = groups.setdefault(k, {})
        require(kind not in group and len(fields) == 6, path)
        group[kind] = Span(*map(int, fields))
    require(list(groups) == list(range(15401, 16301)), path)
    decisions = {int(s[1]): int(s[7]) for s in map(str.split, guest.splitlines())
                 if s and s[0] == "STEP"}
    for k, group in groups.items():
        require("P" in group and "D" in group, path)
        before_write = k in decisions and group["P"].wall <= decisions[k] < group["D"].wall
        require("".join(group) == ("PSMD" if before_write else "PMD"), path)
        events = list(group.values())
        require(all(all(a <= b for a, b in zip(prev, cur))
                    for prev, cur in zip(events, events[1:])), path)
    for start in (15510, 15750, 15990):
        for parity, label in ((1, "odd"), (0, "even")):
            rows = [groups[k] for k in range(start+parity, start+240, 2)]

            def delta(field, before="P", after="D", scale=1e6):
                return mean((getattr(row[after], field)-getattr(row[before], field))/scale
                            for row in rows if before in row and after in row)

            decisions = sum("S" in row for row in rows)
            split = (f", to step {delta('wall', 'P', 'S'):.3f} ms ({decisions} steps)"
                     if decisions else "")
            print(f"  span {start} {label} wall {delta('wall'):.3f} ms, "
                  f"guest CPU {delta('cpu'):.3f} ms, compare {delta('compare'):.3f} ms, "
                  f"mix and write {delta('wall', 'M'):.3f} ms, "
                  f"pages {delta('pages', scale=1):.1f}, faults {delta('faults', scale=1):.1f}, "
                  f"guards {delta('guards', scale=1):.1f}{split}")


def trial(path):
    app = (path / "app.log").read_text()
    guest = (path / "guest.log").read_text()
    load = re.search(r"STATE loaded .*: frame (\d+),", guest)
    require(load and not re.search(r": STOP |^FAIL", app+guest, re.M) and "AUDIO FAIL" not in app, path)
    first, end = int(load[1]), 16936
    late = "latefight" in path.name
    require(first in (7501, 9001, 15301) and late == (first == 15301), path)
    if "guest: quad " in guest or any(k in path.name for k in ("quad", "narrow", "history", "lists")):
        limits = {"lists": 96, "history": 32, "narrow": 3}
        ahead = next((limit for key, limit in limits.items() if key in path.name), 8)
        require(f"guest: quad {int('quad' in path.name)} ahead {ahead}\n"
                in guest, path)
    if "STEP_WAKE " in app or "stepwake" in path.name:
        require(f"STEP_WAKE {int('stepwake' in path.name)}\n" in app, path)
    if "RESERVE_WAKE " in app or "wake" in path.name:
        require(f"RESERVE_WAKE {14 if 'wake' in path.name else 0}\n" in app, path)
    require("fight" in path.name and
            "guest: recovery ready" in guest and "MARGIN_NS 4000000" in app, path)
    for marker, label in (("vector", "vector"), ("inplace", "inplace"),
                          ("init", "initialized busy")):
        require(f"guest: {label} {int(marker in path.name)}" in guest, path)
    pace = 18 if "pacehigh" in path.name else 14 if "pace" in path.name else 0
    require(f"guest: pace {pace}\n" in guest, path)
    floor = 10 if "guardten" in path.name else 9 if "guardnine" in path.name else 0
    require(f"guest: guarded floor {floor}\n" in guest, path)
    require(f"END ok: frames read {end}, published {end}, done {end}," in app and
            "timeouts guest 0 app 0" in app and "guest exit 4" in app and
            "guest audio timeouts 0 dropped 0" in app and
            re.search(r"^AUDIO tail: \d+ blocks, pending 0$", app, re.M), path)
    if path.name.startswith("ov"):
        if "STATE_TABLE " in app or "bank" in path.name:
            require(f"STATE_TABLE {int('bank' in path.name)}\n" in app, path)
        require("renderer: Vulkan dual DMA-BUF, player blit, overlap 1" in app and
                f"renderer: frames {end-first} transfers " in app and
                all(x in app for x in ("RECORD_AHEAD 1", "DIRECT_PANEL 1", "QUICK_STORE 1",
                                       "REUSE_STATE 1", "DEFER_IDLE 1")), path)
    else:
        require(path.name.startswith("gl") and "renderer: GLES" in app, path)
    audio = re.search(r"^END ok: .*audio on: frames read (\d+) of (\d+) written .*"
                      r"underruns (\d+) \((\d+) frames of silence\), xruns (\d+)", app, re.M)
    require(audio and audio[1] == audio[2] and "48000 Hz" in app, path)
    require(int(audio[2]) == {7501: 32162, 9001: 27049, 15301: 5571}[first], path)
    if "flow" in path.name:
        period = 240 if "half" in path.name else 480
        capacity = 30 if "split" in path.name else 40
        require(f"period {period} frames (writes of {period}), "
                f"buffer {capacity*48} frames ({capacity}.0 ms)" in app, path)
    elif "split" in path.name:
        require("buffer 1440 frames (30.0 ms)" in app, path)
    if "prime" in path.name:
        target = 26 if "reserve26" in path.name else 24 if "reserve24" in path.name else 22
        prefill = re.search(r"^PRIME (\d+) (\d+) ([0-9.]+)$", app, re.M)
        require(f"audio on, high-water {target} frames" in app and prefill and
                int(prefill[1]) == target and (int(prefill[2]) == target or float(prefill[3]) >= 200), path)
    panels = [[], []]
    samples = {}
    for line in app.splitlines():
        if line.startswith("PANEL "):
            k, screen, t = map(int, line.split()[1:])
            a = panels[screen]
            require(not a or k > a[-1][0] and t > a[-1][1], path)
            a.append((k, t))
        elif line.startswith("SAMPLE "):
            k, backlog, change, underruns, silent, ns = map(int, line.split()[1:])
            require(k not in samples, path)
            samples[k] = silent
    require(list(samples) == list(range(first, end)), path)
    for a in panels:
        require(a and first <= a[0][0] < first+20 and end-12 <= a[-1][0] < end, path)
    # The last swaps can still be queued at process exit. End the common
    # warm window ten records before the limit and show actual edges too.
    top, bottom = panels
    lo, hi = first+240, end-10
    print(path.name)
    if "inplace" in path.name and "flow" in path.name:
        direct = re.search(r"^guest: inplace 1 frames (\d+)$", guest, re.M)
        require(direct and 0 <= int(direct[1]) <= end-first, path)
        print(f"  direct frame records {direct[1]}/{end-first}, "
              f"local copies {end-first-int(direct[1])}")
    if "prime" in path.name:
        print(f"  prefill {prefill[2]}/{target} blocks in {prefill[3]} ms")
    print("  all observed", top[0][0], top[-1][0], window(top, top[0][0]+1, top[-1][0]+1))
    print("  warm", lo, hi, window(top, lo, hi))
    if first == 7501:
        # 8303 is the first flip after a camera cut. Exclude its incoming
        # interval and stop before the end-of-battle cut at 16371.
        print("  battle", 8304, 16371, window(top, 8304, 16371))
    lower = [t for k, t in intervals(bottom) if lo <= k < hi]
    print(f"  lower {1e9/mean(lower):.2f} fps, {len(lower)} flips, "
          f"{sum(t >= 41_666_667 for t in lower)} intervals over two refreshes")
    pub = {int(k): int(t) for k, t in re.findall(r"^PUBLISHED (\d+) (\d+)$", app, re.M)}
    require(list(pub) == list(range(first, end)), path)
    latency = [(t-pub[k])/1e6 for k, t in top if lo <= k < hi]
    require(min(latency) > 0, path)
    print(f"  mean publication to upper flip {mean(latency):.2f} ms")
    limits = []
    system = path / "system.log"
    if system.exists():
        records = [line.split() for line in system.read_text().splitlines()]
        require(len(records) >= (end-first)//64 and all(r[1] == "performance" for r in records), path)
        print(f"  device peak {max(int(r[3]) for r in records)/1000:.2f} C, "
              f"CPU cooling {sum(r[4] != '0' for r in records)}/{len(records)}, "
              f"GPU cooling {sum(r[5] != '0' for r in records)}/{len(records)}")
        if "cpu_limit_khz" in records[0]:
            require(all(r[-2] == "cpu_limit_khz" and int(r[-1]) > 0 for r in records), path)
            limits = [int(r[-1])/1000 for r in records]
            print(f"  CPU limit {min(limits):.0f}–{max(limits):.0f} MHz")
    for k in (9896, 11570, 14509, 16065, 16214):
        if k >= first:
            print(" ", k, window(top, k, k+180))
    steps = [list(map(int, x.split()[1:])) for x in guest.splitlines() if x.startswith("STEP ")]
    require([s[0] for s in steps] == list(range(first, end, 2)), path)
    warm = [s for s in steps if lo <= s[0] < hi]
    totals = re.search(r"^guest: interp (\d+) steps, 0 switched off, (\d+) in between, "
                       r"(\d+) late, (\d+) without .*?, (\d+) behind", guest, re.M)
    require(totals and int(totals[1]) == len(steps) == sum(map(int, totals.groups()[1:]))
            and int(totals[2]) == sum(s[5] for s in steps), path)
    if path.name.startswith("ov"):
        # This recording has an odd number of records. There is one lower
        # transfer per step and one regular upper transfer per complete pair.
        transfers = re.search(r"^renderer: frames \d+ transfers (\d+) (\d+) calls ", app, re.M)
        regular = render_cost(path, app, first, end, steps)
        require(transfers and int(transfers[1]) == len(steps)-1+int(totals[2])
                and int(transfers[2]) == len(steps), path)
    print(f"  all {len(steps)} steps, {totals[2]} extra, {totals[3]} late, "
          f"{totals[4]} cut/no camera, {totals[5]} behind")
    reason = re.search(r"(\d+) steps behind by the share alone, (\d+) low audio signals", guest)
    require(reason, path)
    print(f"  CPU alone {reason[1]}, low reserve alone {reason[2]} signals")
    print(f"  extra poses {sum(s[5] for s in warm)}/{len(warm)}, min blocks {min(s[2] for s in warm)}")
    if "flow" in path.name:
        flow_report(path, guest, steps)
    if "span" in path.name:
        span_report(path, guest)
    if first == 7501 and "flow" in path.name:
        # Exploratory window. Chosen after the first full span5 control
        # lost poses before the third attack, then held fixed.
        group = [s for s in steps if 13401 <= s[0] < 14509]
        elapsed = [s[6]-pub[s[0]-1] for s in group]
        require(min(elapsed) > 0, path)
        print(f"  pre-attack 13401..14508 mean blocks {mean(s[2] for s in group):.2f}, "
              f"extra poses {sum(s[5] for s in group)}/{len(group)}, "
              f"mean to decision {mean(elapsed)/1e6:.2f} ms, " + window(top, 13401, 14509))
    for start in (13400, 15510, 15750, 15990):
        if start < first:
            continue
        group = [s for s in steps if start <= s[0] < start+240]
        print(f"  {start} min blocks {min(s[2] for s in group)}, "
              f"extra poses {sum(s[5] for s in group)}/{len(group)}, "
              + window(top, start, start+240))
    print(f"  DSP {audio[1]}/{audio[2]} underruns {audio[3]} xruns {audio[5]} "
          f"silence total {int(audio[4])/48:.2f} ms warm {(samples[hi-1]-samples[lo-1])/48:.2f} ms")
    print("  longest gaps", sorted(((round(t/1e6, 2), k) for k, t in intervals(top)), reverse=True)[:6])
    print("  silence changes", [k for k in samples if samples[k] > samples.get(k-1, 0)][:20])

    if limits and path.name.startswith("ov"):
        times = [float(r[0]) for r in records]
        require(all(a < b for a, b in zip(times, times[1:])), path)
        trace = {}
        for k, (cpu, calls) in regular.items():
            i = bisect_right(times, pub[k]/1e9)
            require(0 < i < len(times), path)
            limit = limits[i] if limits[i-1] == limits[i] else None
            trace[k] = (cpu, calls, limit)
        return trace


def match_guest(paths):
    # Compare identical steps with both poses. The process clock covers
    # guest threads only, including the DSP and frame recording.
    traces = []
    for path in paths:
        guest = (path / "guest.log").read_text()
        cpu = {int(k): int(t) for k, t in re.findall(r"^GAMECPU (\d+) (\d+)$", guest, re.M)}
        steps = [s.split() for s in guest.splitlines() if s.startswith("STEP ")]
        require(list(cpu) == [int(s[1]) for s in steps], path)
        lo = int(steps[0][1])+240
        trace = {k: (cpu[k+2]-cpu[k])/1e6 for s in steps if s[6] == "1"
                 and lo <= (k := int(s[1])) < 16926}
        require(trace and min(trace.values()) > 0, path)
        traces.append(trace)
    common = sorted(set.intersection(*(set(t) for t in traces)))
    require(common, paths)
    print(f"  matched guest steps with both poses {len(common)}")
    for path, trace in zip(paths, traces):
        print(f"    {path.name} guest CPU {mean(trace[k] for k in common):.3f} ms/step")


def report(root):
    progress = (root / "progress.log").read_text()
    names = [line.split()[0] for line in progress.splitlines() if "MemAvailable:" in line]
    require(progress.endswith("finished\n") and names and len(names) % 2 == 0 and
            names[1::2] == ["end"] * (len(names) // 2), root)
    paths = [root / name for name in names[::2]]
    traces = [trial(path) for path in paths]
    if all("flow" in path.name for path in paths):
        match_guest(paths)
    if len(traces) > 1 and all(traces):
        match_limits(traces)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("Usage: fight-report.py TAG_DIRECTORY ...")
    for directory in sys.argv[1:]:
        report(Path(directory))
