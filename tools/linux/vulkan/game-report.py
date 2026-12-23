"""Summarise the Plus player trials from game.sh. Run on complete trial folders."""
from collections import defaultdict
from math import ceil
from pathlib import Path
import re
from statistics import mean
import sys


def require(ok, path):
    if not ok:
        raise ValueError(f"Unexpected or incomplete trial in {path}")


def cache_hits(path, app):
    for flag, marker in (("RECORD_AHEAD", "ahead"), ("STABLE_MESH", "stable"),
                         ("ANCHOR_MESH", "anchor"), ("QUICK_STORE", "quick"),
                         ("REUSE_STATE", "state"), ("STAGE_MESH", "stage")):
        if marker in path.name or flag in app:
            require(f"{flag} {int(marker in path.name)}" in app, path)
    if "state" in path.name or "REUSE_STATE " in app:
        state = re.search(r"^REUSE_STATE ([01]) hits (\d+) of (\d+)$", app, re.M)
        require(state and 0 <= int(state[2]) < int(state[3]) and
                (int(state[2]) > 0) == ("state" in path.name), path)
    if "parts" in path.name or "PARTS " in app:
        parts = re.search(r"^PARTS ([01]) hits (\d+) of (\d+)$", app, re.M)
        require(parts and int(parts[1]) == ("parts" in path.name) and
                0 <= int(parts[2]) <= int(parts[3]), path)
        if "parts" in path.name:
            require(int(parts[2]) > 0, path)
    match = re.search(r"^LOWER_CACHE ([01]) hits (\d+) of (\d+)$", app, re.M)
    if "retain" in path.name:
        require(match and match[1] == "1" and int(match[3]) == 90, path)
        hits = int(match[2])
        require(0 < hits < 90 and
                re.search(rf"renderer: frames 179 transfers \d+ {90-hits} calls \d+ {(90-hits)*9}\b", app), path)
        return hits
    require(not match or match[0] == "LOWER_CACHE 0 hits 0 of 0", path)
    return 0


def read(path):
    app = (path / "app.log").read_text()
    guest = (path / "guest.log").read_text()
    base = "base" in path.name
    require(("pin" in path.name) == ("guest: cpu 2" in guest) == ("render: cpu 3" in app), path)
    if "light" in path.name or "std" in path.name or app.startswith("PLAYER "):
        player = "base-linux" if "std" in path.name else "okarina-linux"
        require(app.startswith(f"PLAYER {player} {15 if 'light' in path.name else 5}\n") or
                ("light" not in path.name and app.startswith(f"PLAYER {player}\n")), path)
    require("STATE loaded" in guest and "frame 9901," in guest and
            f"guest: interp 90 steps, {90 if base else 0} switched off," in guest and
            "END ok: frames read 10080, published 10080, done 10080" in app and
            "guest exit 4" in app and "guest audio timeouts 0 dropped 0" in app and
            "audio on," in app and "shot:" not in app and
            "xrun" in app and "AUDIO FAIL" not in app and not re.search(r"xruns [1-9]|: STOP |^FAIL", app + guest, re.M), path)
    if "room" in path.name or "split" in path.name or "PLAYER " in app:
        high_water = next((v for marker, v in (("room", 18), ("twenty", 20), ("deep", 22),
                                               ("tank", 20), ("lake", 22))
                           if marker in path.name), 16)
        buffer_frames = 1440 if "split" in path.name else 1920
        period = 240 if "half" in path.name else 480
        require(f"audio on, high-water {high_water} frames" in app and
                f"period {period} frames (writes of {period}), buffer {buffer_frames} frames" in app, path)
    if "prime" in path.name or "PRIME " in app:
        prefill = re.search(r"^PRIME (\d+) (\d+) ([0-9.]+)$", app, re.M)
        require("prime" in path.name and prefill and
                0 < int(prefill[2]) <= int(prefill[1]) == high_water and
                (prefill[1] == prefill[2] or float(prefill[3]) >= 200), path)
    if path.name.startswith("gl"):
        require("renderer: GLES" in app, path)
    else:
        require("renderer: Vulkan" in app and "renderer: frames 179 transfers " in app, path)
        if "overlap " in app:
            require(f"player blit, overlap {int(path.name.startswith('ov'))}" in app, path)
        if base and "retain" not in path.name:
            require("transfers 90 90 calls 18564 810" in app, path)
    for flag, marker in (("RELEASE_EARLY", "copy"), ("DEFER_IDLE", "idle")):
        if marker in path.name or flag in app:
            require(f"{flag} {int(marker in path.name)}" in app, path)
    if "sharp" in path.name or "SHARP_ONLY" in app:
        require(f"SHARP_ONLY {int('sharp' in path.name)}\n" in app, path)
    if "MARGIN_NS" in app:
        ms = next((v for marker, v in (("near", 2), ("margin", 4), ("medium", 6), ("wide", 8))
                   if marker in path.name), 11)
        require(f"MARGIN_NS {ms * 1000000}\n" in app, path)
    if "direct" in path.name or "DIRECT_PANEL" in app:
        require(f"DIRECT_PANEL {int('direct' in path.name)}\n" in app, path)
    panels = [[], []]
    samples = {}
    for line in app.splitlines():
        if line.startswith("PANEL "):
            k, screen, t = map(int, line.split()[1:])
            a = panels[screen]
            require(not a or (k > a[-1][0] and t > a[-1][1]), path)
            a.append((k, t))
        if line.startswith("SAMPLE "):
            k, backlog, change, underruns, silent, ns = map(int, line.split()[1:])
            samples[k] = (backlog, change, underruns, silent, ns)
    if "fixed" in path.name or "FIXED_SPACING" in app:
        require(f"FIXED_SPACING {int('fixed' in path.name)}" in app, path)
    if samples:
        require(f"KEEP_CHANGED {int('keep' in path.name)}" in app and
                set(range(9959, 10070)) <= samples.keys(), path)
    for a in panels:
        require(a[0][0] < 9959 and a[-1][0] >= 10070, path)
    silence = re.search(r"^MEASURE audio over .* silence (\d+) of ", app, re.M)
    return panels, samples, int(silence[1])


def intervals(rows, screen, lo, hi):
    # Attribute each completed interval to the incoming picture. Both
    # even and odd records may carry a delayed present of the same update.
    return [t - prev for panels, _, _ in rows
            for (_, prev), (k, t) in zip(panels[screen], panels[screen][1:]) if lo <= k < hi]


def fps(ns):
    return len(ns) * 1e9 / sum(ns)


def p95(ns):
    return sorted(ns)[ceil(len(ns) * .95) - 1] / 1e6


def report(key, rows):
    lo, mid, hi = 9960, 10038, 10070
    a, b = [intervals(rows, i, lo, hi) for i in range(2)]
    rates = [fps(intervals([row], 0, lo, hi)) for row in rows]
    # Count completed intervals in each full 60-refresh window. Start
    # immediately after a flip and include the one on the far edge.
    slowest = []
    for panels, _, _ in rows:
        top = panels[0]
        ticks = [0]
        for (_, prev), (k, t) in zip(top, top[1:]):
            if lo <= k < hi:
                ticks.append(ticks[-1] + round((t - prev) * 60 / 1e9))
        require(ticks[-1] >= 60, key)
        slowest.append(min(sum(left < tick <= left + 60 for tick in ticks)
                           for left in ticks if left + 60 <= ticks[-1]))
    print(f"{key:20} {len(rows):2}  {fps(a):5.2f} ({min(rates):5.2f}-{max(rates):5.2f})"
          f"  {fps(b):5.2f}  {fps(intervals(rows, 0, lo, mid)):5.2f}"
          f"  {fps(intervals(rows, 0, mid, hi)):5.2f}  {p95(a):5.2f}"
          f"  {sum(t < 25_000_000 for t in a):3}/{sum(t > 41_666_667 for t in a):3}/{len(a):3}"
          f"  {mean(s for _, _, s in rows)/48:5.2f}", end="")
    if all(s for _, s, _ in rows):
        work, silence, queued, changes = [], 0, 0, 0
        for _, s, _ in rows:
            silence += s[hi-1][3] - s[lo-1][3]
            # A 30 Hz logic step spans two guest records. Count both,
            # including a wait for a fence on an unchanged screen.
            work.extend(s[k][4] + s[k+1][4] for k in range(lo, hi, 2))
            for k in range(lo, hi):
                if s[k][1] != s[k-1][1]:
                    changes += 1
                    queued += s[k][0] >= 2
        print(f"  {silence/48/len(rows):5.2f}  {mean(work)/1e6:5.2f}  {p95(work):5.2f}"
              f"  {queued}/{changes}", end="")
    print(f"  slowest {min(slowest)}")
    exact = sum(len(ns) == hi - lo and all(round(t * 60 / 1e9) == 1 for t in ns)
                for ns in (intervals([row], 0, lo, hi) for row in rows))
    # Also show the full intervals before the comparison window, where
    # a restored guest and a cold display clock may miss refreshes.
    start = intervals(rows, 0, 9901, lo)
    print(f"  startup upper gaps {sum(t >= 25_000_000 for t in start)}/{len(start)}"
          f"  worst {max(start)/1e6:.2f} ms")
    print(f"  upper flips {len(a)}/{(hi-lo)*len(rows)}  all records one refresh apart"
          f" {exact}/{len(rows)}")


def draw_costs(path, app):
    """Check buffered thread CPU samples against the Vulkan pass totals."""
    if "DRAWCPU " not in app:
        require(not any(m in path.name for m in ("anchor", "state", "quick", "stage")), path)
        return []
    costs = [(int(k), float(ms), int(top), int(low), int(hit))
             for k, ms, top, low, hit in re.findall(
                 r"^DRAWCPU (\d+) ([0-9.]+) (\d+) (\d+) ([01])$", app, re.M)]
    require([c[0] for c in costs] == list(range(9901, 10080)), path)
    totals = re.search(r"renderer: frames 179 transfers (\d+) (\d+) calls (\d+) (\d+)", app)
    require(totals and all(c[1] >= 0 and c[2] >= c[4] for c in costs) and
            tuple(map(int, totals.groups())) ==
            tuple(sum(c[i] > 0 for c in costs) for i in (2, 3)) +
            tuple(sum(c[i] for c in costs) for i in (2, 3)), path)
    reused = re.search(r"^STABLE_MESH [01] hits (\d+) of (\d+)$", app, re.M)
    require(reused and int(reused[1]) == sum(c[4] for c in costs) and
            int(reused[2]) == int(totals[1]), path)
    # The odd records carry the regular upper pass, even when a step
    # omits its extra pose. Compare these fixed records separately.
    require(all(c[2] for c in costs if c[0] % 2), path)
    return [c for c in costs if 9960 <= c[0] < 10070]


def check_capture(path, guest):
    if "init" in path.name or "guest: initialized busy " in guest:
        require(f"guest: initialized busy {int('init' in path.name)}\n" in guest, path)
    if "pace" in path.name or "guest: pace " in guest:
        reserve = 18 if "pacehigh" in path.name else 14 if "pace" in path.name else 0
        require(f"guest: pace {reserve}\n" in guest, path)
    if "inplace" in path.name or "guest: inplace " in guest:
        direct = re.search(r"^guest: inplace ([01]) frames (\d+)$", guest, re.M)
        require(direct and (direct[1] == "1") == ("inplace" in path.name) and
                0 <= int(direct[2]) <= 179 and (direct[1] == "1" or int(direct[2]) == 0), path)
    if "vector" in path.name or "guest: vector " in guest:
        require(f"guest: vector {int('vector' in path.name)}\n" in guest, path)


def playback(paths, rows):
    """Include startup and shutdown as well as the warm attack."""
    silence, prefill, blocked, holds, guest_cpu = [], [], [], [], []
    prefills_ready = underruns = 0
    for path, (_, samples, _) in zip(paths, rows):
        app = (path / "app.log").read_text()
        end = re.search(r"^END ok: .*audio on: frames read (\d+) of (\d+) written .*"
                        r"underruns (\d+) \((\d+) frames of silence\), xruns (\d+)", app, re.M)
        require(end and int(end[5]) == 0 and int(end[2]) >= int(end[1]) > 0, path)
        if "AUDIO tail:" in app:
            require(int(end[2]) == int(end[1]) and "AUDIO FAIL" not in app and
                    re.search(r"^AUDIO tail: \d+ blocks, pending 0$", app, re.M), path)
        require((int(end[3]) == 0) == (int(end[4]) == 0), path)
        underruns += int(end[3])
        silence.append(int(end[4]))
        holds.append(int(end[2]) - int(end[1]))
        if "prime" in path.name:
            target, got, ms = re.search(r"^PRIME (\d+) (\d+) ([0-9.]+)$", app, re.M).groups()
            prefills_ready += target == got
            prefill.append(float(ms))
        guest = (path / "guest.log").read_text()
        check_capture(path, guest)
        if "guest: inplace " in guest:
            require("AUDIO tail:" in app and int(end[1]) == 606, path)
        worker = next((v for marker, v in (("solo", "2"), ("single", "1"), ("duo", "12"))
                       if marker in path.name), "")
        require(("fast" in path.name) == ("guest: tuned\n" in guest), path)
        require(not worker or f"guest: worker cores {worker}\n" in guest, path)
        times = [tuple(map(int, line.split()[1:])) for line in guest.splitlines()
                 if line.startswith("GAMECPU ")]
        if times:
            require([t[0] for t in times] == list(range(9901, 10080, 2)), path)
            guest_cpu.extend(nxt[1]-t[1] for t, nxt in zip(times, times[1:]) if 9960 <= t[0] < 10038)
        waits = [tuple(map(int, line.split()[1:])) for line in guest.splitlines()
                 if line.startswith("BLOCKED ")]
        if waits:
            require([w[0] for w in waits] == list(range(9901, 10080, 2)), path)
            for s, nxt in zip(waits, waits[1:]):
                require(nxt[1] >= s[1] and nxt[2] >= s[2], path)
                if 9960 <= s[0] < 10070:
                    blocked.append((nxt[1] - s[1], nxt[2] - s[2]))
    print(f"  complete run silence mean/max ms {mean(silence)/48:.2f}/{max(silence)/48:.2f}"
          f"  clean {silence.count(0)}/{len(paths)}  unread at exit max {max(holds)}", end="")
    print(f"  underruns {underruns}", end="")
    if prefill:
        print(f"  prime ms {mean(prefill):.2f} full {prefills_ready}/{len(prefill)}", end="")
    if guest_cpu:
        print(f"  flash guest process ms/step {mean(guest_cpu)/1e6:.2f}", end="")
    if blocked:
        print(f"  guest waits frame/audio ms per step {mean(b[0] for b in blocked)/1e6:.2f}/"
              f"{mean(b[1] for b in blocked)/1e6:.2f}", end="")
    print()


def decisions(paths, rows):
    """Match the 55 odd-numbered game steps and their next start times."""
    steps, latency, hits, passes = [], [], 0, []
    start_to_flip, direct_frames = [], []
    missed_low = missed_busy = missed_other = 0
    groups_hit = groups_total = 0
    draws = []
    state_hits = state_draws = 0
    for path, (panels, _, _) in zip(paths, rows):
        guest = (path / "guest.log").read_text()
        rule = "alternate" if "trace" in path.name else "short" if "short" in path.name else "ready"
        require(f"guest: recovery {rule}\n" in guest, path)
        if "ceiling" in path.name or "guest: ceiling" in guest:
            require(f"guest: ceiling {int('ceiling' in path.name)}\n" in guest, path)
        if "rolling" in path.name or "guest: rolling" in guest:
            require(f"guest: rolling {int('rolling' in path.name)}\n" in guest, path)
        if "burst" in path.name or "guest: headroom" in guest:
            require(f"guest: headroom {int('burst' in path.name)}\n" in guest, path)
        floor = 10 if "guardten" in path.name else 9 if "guardnine" in path.name else 0
        if floor or "guest: guarded floor" in guest:
            require(f"guest: guarded floor {floor}\n" in guest, path)
        high_water_ok = "twenty" not in path.name and "deep" not in path.name
        records = [tuple(map(int, line.split()[1:])) for line in guest.splitlines()
                   if line.startswith("STEP ")]
        require([r[0] for r in records] == list(range(9901, 10080, 2)), path)
        starts = {s[0]: s[6] for s in records}
        start_to_flip.extend(t - starts[k] for k, t in panels[0] if k in starts and 9960 <= k < 10070)
        if "inplace" in path.name:
            direct_frames.append(int(re.search(r"^guest: inplace 1 frames (\d+)$", guest, re.M)[1]))
        for s, nxt in zip(records, records[1:]):
            k, backlog, unread, share, ready, extra, wall, cpu = s
            require(nxt[6] > wall and nxt[7] > cpu, path)
            if 9960 <= k < 10070:
                steps.append((backlog, unread, ready, extra, nxt[6] - wall, nxt[7] - cpu))
                if not extra:
                    if not ready and unread <= 10 and high_water_ok:
                        missed_low += 1
                    elif share >= 90:
                        missed_busy += 1
                    else:
                        missed_other += 1
        app = (path / "app.log").read_text()
        hits += cache_hits(path, app)
        draws.extend(draw_costs(path, app))
        if "state" in path.name:
            state = re.search(r"^REUSE_STATE 1 hits (\d+) of (\d+)$", app, re.M)
            state_hits += int(state[1])
            state_draws += int(state[2])
        if "parts" in path.name:
            match = re.search(r"^PARTS 1 hits (\d+) of (\d+)$", app, re.M)
            groups_hit += int(match[1])
            groups_total += int(match[2])
        if "timed" in path.name:
            sample = [line.split()[1:] for line in app.splitlines() if line.startswith("PASSES ")]
            require([int(s[0]) for s in sample] == list(range(9901, 10080)) and
                    all(len(s) == 11 for s in sample), path)
            passes.extend(list(map(float, s[1:])) for s in sample if 9960 <= int(s[0]) < 10038)
        pub = {int(k): int(t) for k, t in re.findall(r"^PUBLISHED (\d+) (\d+)$", app, re.M)}
        if "RELEASE_EARLY " in app:
            for k, t in panels[0]:
                if 9960 <= k < 10070:
                    require(k in pub and 0 < pub[k] < t, path)
                    latency.append(t - pub[k])
    if start_to_flip:
        require(min(start_to_flip) > 0, paths[0])
        print(f"  regular step start to upper flip mean/p95 ms {mean(start_to_flip)/1e6:.2f}"
              f"/{p95(start_to_flip):.2f}")
    if direct_frames:
        print(f"  direct records {sum(direct_frames)}/{179*len(direct_frames)} including warmup")
    if hits:
        print(f"  lower passes reused {hits}/{90*len(rows)}")
    if state_draws:
        print(f"  decoded state reused {state_hits}/{state_draws} including warmup")
    if draws:
        print(f"  omitted poses by reserve/busy/other {missed_low}/{missed_busy}/{missed_other}")
        if len(draws) < 110 * len(paths):
            print(f"  CPU samples available for {len(draws)//110}/{len(paths)} trials")
        active = [c for c in draws if c[2]]
        flash = [c for c in active if c[0] < 10038]
        print(f"  replay thread CPU ms/step {2*mean(c[1] for c in draws):.3f}"
              f"  per active record {mean(c[1] for c in active):.3f}"
              f"  flash {mean(c[1] for c in flash):.3f}"
              f"  odd flash {mean(c[1] for c in flash if c[0] % 2):.3f}"
              f"  upper commands reused {sum(c[4] for c in active)}/{len(active)}")
    if groups_total:
        print(f"  secondary buffers reused {groups_hit}/{groups_total}")
    if passes:
        print("  flash wall/cpu ms per record", end="")
        for i, stage in enumerate(("fence", "glFinish", "record", "queue", "key")):
            print(f"  {stage} {mean(s[2*i] for s in passes):.3f}/"
                  f"{mean(s[2*i+1] for s in passes):.3f}", end="")
        print()
    print(f"  steps {len(steps)} full {sum(s[0] == 3 for s in steps)}"
          f" min audio blocks {min(s[1] for s in steps)} ready {sum(s[2] for s in steps)}"
          f" extra {sum(s[3] for s in steps)}", end="")
    for extra in (0, 1):
        times = [s for s in steps if s[3] == extra]
        if times:
            print(f"  extra={extra} wall/cpu ms {mean(s[4] for s in times)/1e6:.2f}"
                  f"/{mean(s[5] for s in times)/1e6:.2f}", end="")
    if latency:
        print(f"  publish to upper flip mean/p95 ms {mean(latency)/1e6:.2f}/{p95(latency):.2f}", end="")
    print()


def cadence(paths, rows):
    """Count missed targets and intervals longer than the guest spacing."""
    targets = []
    for path in paths:
        app = (path / "app.log").read_text()
        targets.append({(int(k), int(i)): int(t) for k, i, t in
                        re.findall(r"^TARGET (\d+) ([01]) (-?\d+)$", app, re.M)})
    if not all(targets):
        return
    for screen in range(2):
        late = timed = longer = shorter = total = gaps = 0
        for path, target, (panels, _, _) in zip(paths, targets, rows):
            panel = panels[screen]
            for (prev, start), (k, t) in zip(panel, panel[1:]):
                if not 9960 <= k < 10070:
                    continue
                require((k, screen) in target, path)
                goal = target[k, screen]
                if goal > 0:
                    timed += 1
                    late += t - goal > 8_333_333
                ticks = round((t - start) * 60 / 1e9)
                longer += ticks > k - prev
                shorter += ticks < k - prev
                gaps += ticks > 2
                total += 1
        print(f"  panel {screen} late {late}/{timed} shorter/longer {shorter}/{longer}"
              f" over two refreshes {gaps}/{total}")


def compare_images(root, names):
    require(len(names) >= 2 and "ovproofidle" in names and
            all(n.startswith("ovproof") for n in names), root)
    pattern = (root / "decisions.txt").read_text().strip()
    require(re.fullmatch(r"[01]{90}", pattern), root)
    checks, streams = [], []
    for name in sorted(names):
        folder = root / name
        guest = (folder / "guest.log").read_text()
        actual = "".join(line.split()[6] for line in guest.splitlines() if line.startswith("STEP "))
        app = (folder / "app.log").read_text()
        require(actual == pattern and "END ok:" in app and "renderer: frames 179 " in app and
                f"DEFER_IDLE {int('idle' in name)}" in app, folder)
        if "direct" in name or "DIRECT_PANEL" in app:
            require(f"DIRECT_PANEL {int('direct' in name)}" in app, folder)
        cache_hits(folder, app)
        check_capture(folder, guest)
        if "guest: inplace " in guest or "STREAMS " in guest:
            match = re.search(r"^STREAMS 179 ([a-f0-9]{16}) 606 ([a-f0-9]{16})$", guest, re.M)
            require(match and "guest audio timeouts 0 dropped 0" in app, folder)
            streams.append(match.groups())
        images = re.findall(r"^IMAGE (\d+) ([01]) ([a-f0-9]{16})$", app, re.M)
        require([(int(k), int(i)) for k, i, _ in images] ==
                [(k, i) for k in range(9901, 10080) for i in range(2)], folder)
        checks.append(images)
    if streams:
        require(len(streams) == len(names) and len(set(streams)) == 1, root)
        print(f"{root} matching streams of 179 guest records and 606 DSP blocks")
    for name, result in zip(sorted(names), checks):
        for a, b in zip(checks[0], result):
            if a != b:
                raise ValueError(f"{name}: image mismatch at guest record {a[0]} on screen {a[1]}")
    print(f"{root} 358 matching RGBA hashes across {len(checks)} paths, "
          f"90 steps and {pattern.count('1')} extra draws")


def collect(root):
    progress = (root / "progress.log").read_text()
    require(progress.endswith("finished\n"), root)
    groups = defaultdict(list)
    names = set()
    ends = 0
    for line in progress.splitlines():
        if "MemAvailable:" not in line:
            continue
        name, governor, freq, _, cpu, gpu, *_ = line.split()
        require((governor, freq, cpu, gpu) == ("performance", "800000000", "0", "0"), root)
        if name == "end":
            ends += 1
            continue
        require(name not in names, root)
        names.add(name)
        if not name.endswith("shot"):
            groups[name.rstrip("0123456789")].append(root / name)
    require(groups and len(names) == ends, root)
    if any("proof" in name for name in names):
        compare_images(root, names)
        return
    return groups


def main(roots):
    groups = defaultdict(list)
    for root in roots:
        batch = collect(root)
        if batch is not None:
            for key, paths in batch.items():
                groups[key].extend(paths)
    if not groups:
        return
    print(*roots)
    print("path                  n    top (range/run)   lower  flash  after  p95ms   1/>2/total"
          " silence  warm   step    p95  queued")
    for key in sorted(groups):
        rows = [read(path) for path in groups[key]]
        report(key, rows)
        cadence(groups[key], rows)
        if "trace" in key or "ready" in key:
            decisions(groups[key], rows)
            playback(groups[key], rows)


if __name__ == "__main__":
    if sys.argv[1:2] == ["--pool"]:
        main([Path(directory) for directory in sys.argv[2:]])
    else:
        for directory in sys.argv[1:]:
            main([Path(directory)])
