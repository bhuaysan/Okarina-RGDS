#!/usr/bin/env python3
"""The verdict of one measured device run (ROADMAP item 106, D31): perf: SLOW, END or ERROR.

Usage: python3 tools/perf-attribute.py <profile> <log> [<guest.log>]
       python3 tools/perf-attribute.py --check <profile> <log> --row <perf.md> [--tol NAME=VALUE ...]
         (the second form is tools/perf-check.sh's; see there)

<log> is the app's logcat of the run (`adb logcat -d -s OOT3D`, or the bare lines), <guest.log>
the guest's log of the same run (`run-as dev.okarina.app cat files/guest.log`), both of a run
with `--ei profile 1` (the WINDOW and MEASURE lines). <profile> is a profile of docs/perf.md's
Profiles table; it names the scene.

The last line on stdout is the verdict, and nothing follows it:
  perf: END <scene>                                   the run meets D31
  perf: SLOW <scene> frames <a>-<b> <side>:<stage> <ms>   it does not, and its worst second is
                                                      guest frames a-b, where <stage> took <ms>
  perf: ERROR <scene> missing <what>                  the log lacks a number the verdict needs:
                                                      no WINDOW lines, a screen's MEASURE pictures
                                                      on the display line or the MEASURE audio
                                                      line's silence (a run without sound), or
                                                      no picture counted on a screen
Before the verdict (END or SLOW) comes, since round 160 (ROADMAP item 117, D37):
  perf: LOAD <scene> guest <ms a VBlank> app <ms a picture>   each side's steady cost: the median
                                                      over the seconds with no load pause and a new
                                                      picture; guest = the MEASURE blocks' busy
                                                      time (game + compare + copy + slot) a guest
                                                      frame, app = the WINDOW stages but the wait
                                                      over the worse screen's new pictures. A log
                                                      lacking either source (before round 151, no
                                                      guest.log) is perf: ERROR ... missing, never
                                                      a LOAD line.
D36 (owner 2026-12-01): a picture 2+ refreshes late in a transition second (one that counts a load
pause or shows no new picture, or the second right before or after one) does not fail the scene;
it still counts in the 99 % share, and that second is never named for a 2+ late picture.
D40 (owner 2026-12-02): the 99 % share is judged outside the transition seconds - each screen's
MEASURE totals less the counts of its transition seconds' WINDOW lines ("attribute: <screen> on
time outside transition seconds ..."); the whole run's share is printed before it for the record.
When that share fails, the second named is one outside them with a late or early picture. A run
with no picture outside them is perf: ERROR ... missing. The stand-in (logs of before round 151)
has no per-second counts and keeps the whole run's share.
The lines before it give the numbers the verdict rests on. Exit 0 for END and SLOW, 2 for ERROR;
an unknown profile exits 2 with no perf: line (no scene to name), stderr says why. A missing
number is never read as a good one (round 151's review: no audio line read as 0 % silence, a
screen with no picture as 100 % on time).

D31 (ROADMAP.md): a run meets it when on each screen's display at least 99 % of the new pictures
are on time and none is 2 or more refreshes late (the load pauses left out), the silence is at
most 0.15 % (D34 (owner 2026-11-30); D31 said 0.1 %), and every second with an underrun holds a load pause. The worse of the two screens
counts (the integrator's decision for round 151). The numbers come from the app's lines (app.cpp,
ontime.h): "MEASURE pictures on the display, top|bottom: ... against the guest's VBlanks: on time
N, late N (by 2 or more refreshes N), early N, load pauses N", "MEASURE audio over the window
silence N of M output frames ..." (N / M, not the rounded "(x %)"), and each second's WINDOW line ("on the display top: on time N, late N (2+ N), early N,
load pauses N; bottom: ..."). A second holds a load pause when it or the second after it counts
one (the pause is counted at the picture that ends it), or when it has no new picture at all.

D35 (owner 2026-12-01): the silence judged against 0.15 % is the output frames of silence in the
seconds WITHOUT a load pause (each WINDOW line's "silence N", the seconds that hold a pause as
below), over the run's output frames (the MEASURE audio line). The whole run's silence is printed
too, next to the counted one, for the record. A WINDOW line without its "underruns N, silence N"
counts is perf: ERROR ... missing the WINDOW lines' per-second silence counts, never a pass.
D41 (owner 2026-12-02): the seconds left out of the silence and of the underrun rule are D36's
transition seconds (a load pause's second, the one before and the one after it), not D35's
(the pause's second and the one before); the underrun the game's restart after a load leaves in
the second after it no longer fails the run. When only the sound fails, the second named is one
outside them.

A log of before round 151 (the round-150 baseline) lacks those fields. Then this says which are
missing and takes D31's stand-in (D31: "until then the share of 2-refresh intervals on the
display stands in"): the share of intervals of 2 refreshes, "queued: ... later N" as the late
count, and as a load pause a second with fewer than 45 guest frames read (STANDIN_FRAMES: why 45)
or one where guest.log shows a load (an input script's anchor: the game opening a file), and the
seconds before and after it; a long interval elsewhere counts against the run.

The worst second (the SLOW line): when the pictures fail, the one with the most late pictures (the
worse screen's count), then the most 2+ late, then the most underruns, then its silence, then the
longest interval (the stand-in has no count per second: from its underruns on); when only the
sound fails, the most underruns outside load pauses, then underruns, then silence, then late, 2+ late, the longest interval. A second
that holds a load pause is ranked by its own late pictures, underruns and silence, never by its
longest interval (the pause's), and one whose only fault is the pause is never chosen; when no
other is left: perf: ERROR ... missing a second without a load pause. When only the silence fails
and no second has an underrun or silence of its own, the stage is audio:silence, its ms the
window's silence. The run's first WINDOW second is never chosen (startup: the shader binaries and
the first textures load in it); its pictures and sound still count toward the run's totals.

Its side and stage (round 152): the side is the busier one in that second - the app's stages of
its WINDOW line summed (parse, draw, flush, load, read-back, transfer, shader, texture, present,
swap; not its wait: the app idle until the guest's next frame is no work) against the guest's
game, compare, copy and slot copy summed over the same guest frames from guest.log's "guest:
MEASURE" blocks (each block's mean per frame times the frames it shares with the second; the dsp
and write-fault times lie inside game and are not added again). Then the largest stage of that
side: one of the app's above, or the guest's game (without the dsp and fault parts the block
names inside it), fault, dsp, compare, copy and slot. Round 151's rule took the largest single
stage of either side, and named the guest's game in seconds where the app was busy the whole
second. <side> is app or guest.

Each late picture by its cause (round 153, ROADMAP item 113 (d) and (e)), printed before the perf:
line, which these lines do not change. The app prints one LATE line per late picture of a measured
run (app.cpp: the times from its frame's receive - the guest's publish, when it was due, the
display's composite-to-present latency - and, over the interval since the screen's picture before,
the app's parse, draw, present, swap and buffer wait, the count path's queries and their wait, and
the run-queue waits of the render thread and the guest's threads). Each is put in the first class
that fits:
  app      parse + draw + present + swap over the interval > APP_MS
  guest    published after the display needed it: publish > due - composite-to-present
  sched    the render thread or the guest's main thread waited for a CPU > SCHED_MS
  query    the count path's queries waited > QUERY_MS
  unknown  none of these
"attribute: late pictures ..." gives each class's share. A guest whose clock runs slow against the
display publishes its frames later and later: such a picture shows up as guest, not as a class of
its own.

The drift is not a class (the integrator's decision after round 153's review: a slip phase fitted
to the late pictures it then classed took pictures nothing explained). Each WINDOW line gives the
displays' refresh periods measured over its second and the guest's VBlanks a real second;
"attribute: drift <ppm>, slip every <s> s, <n> slips predicted in the window" is the guest's
VBlank rate against the top display's refresh rate over the run, (guest / display - 1) x 1e6; one
clock slips one refresh past the other every 1 / |guest - display| seconds, and the window (the
guest's publish-time spans summed) holds <n> of them, from the WINDOW lines only. A guest VBlank
rate or a top display refresh rate outside RATE_HZ (55-65 Hz) is no clock this measures: then
"attribute: drift not measurable (<why>)" and no number (round 153's device run read 119 VBlanks a
second, both screens' counted, and printed +980000 ppm).
"attribute: unknown <u> late pictures against <n> predicted slips" puts the two counts side by
side for a reader; no late picture is matched to a slip.
"""
import re
import sys

KEEP = 99.0          # D31: at least 99 % on time
# D31 as changed by D34 (owner 2026-11-30): at most 0.15 % silence (was 0.1 %) -
# silent * 10000 <= output frames * 15, from the audio line's counts
SILENCE_PER_10000 = 15
REFRESH_MS = 1000.0 / 60.0
# The stand-in's load second: fewer guest frames read in it than this. Round 151's review: the
# round-150 baseline (build/perf/round-150, 10 runs, 3551 seconds) reads 59-62 frames in all but
# 138 seconds; 45-58 in 123 seconds where the guest ran slow with no load (sword-1 seconds 160 and
# 238: 57 and 56 frames, 17 and 15 underruns, 80.7 and 78.8 ms intervals - a cost to count); and
# 12-20 or 41-43 in the other 15: the save load before guest frame 1332 (12-20, one per scripted
# run) and each run's first second (41-43, its start). No second lies between 21 and 40; 45 is
# three quarters of 60 and the lowest count of a slow second seen. A long interval alone is no
# longer a load (it excused 2-refresh-late pictures).
STANDIN_FRAMES = 45

# Round 153: the late pictures' classes.
# Two refreshes at 60 Hz: the time one picture of a game that draws every second VBlank has. An
# interval in which the render thread's own work is longer cannot keep the two-refresh cadence.
APP_MS = 33.3
# app.cpp's kQueueMarginNs: the margin a picture is given between its swap and the composition that
# takes it. A wait for a CPU (or for a query's result) that long can by itself move a picture past
# its refresh.
SCHED_MS = 4.0
QUERY_MS = 4.0
# Round 153: the rates a drift is computed from. The RG DS's panels refresh at about 60 Hz
# (docs/device-rgds.md) and the 3DS's VBlank is about 60 Hz; a rate outside this range is a
# miscount (both screens' VBlanks, a broken period), not a clock.
RATE_HZ = (55.0, 65.0)

NUM = r"([0-9]+(?:\.[0-9]+)?)"


def lines_of(path):
    out = []
    with open(path, "r", errors="replace") as f:
        for raw in f:
            raw = raw.rstrip("\n")
            m = re.search(r"OOT3D\s*: (.*)$", raw)
            out.append(m.group(1) if m else raw)
    return out


def num(pattern, text, cast=float):
    m = re.search(pattern, text)
    return cast(m.group(1)) if m else None


class Second:
    pass


def parse_window(text):
    m = re.match(r"WINDOW ([0-9]+) s: guest frames ([0-9]+)-([0-9]+); audio read ([0-9]+), "
                 r"underruns ([0-9]+)(?:, silence ([0-9]+))?; ms wait " + NUM + r" parse " + NUM +
                 r" draw " + NUM + r" \(([0-9]+) draws", text)
    if not m:
        return None
    s = Second()
    s.label = int(m.group(1))
    s.a, s.b = int(m.group(2)), int(m.group(3))
    s.audio_read = int(m.group(4))
    s.underruns = int(m.group(5))
    # Output frames of silence in this second; None when the line lacks the count (D35: ERROR).
    s.silent = int(m.group(6)) if m.group(6) is not None else None
    s.app = {"wait": float(m.group(7)), "parse": float(m.group(8)), "draw": float(m.group(9))}
    for name, pat in (("flush", r"\) flush " + NUM + r" load"), ("load", r" load " + NUM + r" read-back"),
                      ("read-back", r" read-back " + NUM + r" transfer"),
                      ("transfer", r" transfer " + NUM + r" shader"),
                      ("shader", r" shader " + NUM + r" \("), ("texture", r" texture " + NUM + r" \("),
                      ("present", r" present " + NUM + r" swap"), ("swap", r" swap " + NUM + r";")):
        v = num(pat, text)
        if v is None:
            return None
        s.app[name] = v
    s.longest = num(r"longest interval " + NUM + r" ms", text)
    if s.longest is None:
        return None
    d = re.search(r"; on the display top: on time ([0-9]+), late ([0-9]+) \(2\+ ([0-9]+)\), early "
                  r"([0-9]+), load pauses ([0-9]+); bottom: on time ([0-9]+), late ([0-9]+) \(2\+ "
                  r"([0-9]+)\), early ([0-9]+), load pauses ([0-9]+)", text)
    s.display = None
    if d:
        v = [int(x) for x in d.groups()]
        s.display = [dict(zip(("on", "late", "late2", "early", "pauses"), v[0:5])),
                     dict(zip(("on", "late", "late2", "early", "pauses"), v[5:10]))]
    c = re.search(r"; audio callback us p50 ([0-9]+) p95 ([0-9]+) max ([0-9]+)", text)
    s.callback = tuple(int(x) for x in c.groups()) if c else None
    # Round 153: the displays' measured refresh periods and the guest's VBlanks a real second.
    r = re.search(r"; display refresh top " + NUM + r" ms \(([0-9]+)\), bottom " + NUM +
                  r" ms \(([0-9]+)\); guest VBlanks " + NUM + r" a second \(([0-9]+)\)", text)
    s.refresh = None
    if r:
        s.refresh = {"top": (float(r.group(1)), int(r.group(2))),
                     "bottom": (float(r.group(3)), int(r.group(4))),
                     "vblanks": (float(r.group(5)), int(r.group(6)))}
    return s


LATE_RE = re.compile(
    r"LATE (top|bottom) frame ([0-9]+) at " + NUM + r" s: ([0-9]+) refreshes late; ms from the "
    r"app's receive: publish (-?[0-9.]+), due (-?[0-9.]+), composite-to-present (-?[0-9.]+), "
    r"shown (-?[0-9.]+); in the interval: parse " + NUM + r" draw " + NUM + r" replay rest " + NUM +
    r" present " + NUM + r" swap " + NUM + r" buffer wait " + NUM + r" ms; count-path queries "
    r"([0-9]+) wait " + NUM + r" ms; runnable-waiting render (-?[0-9.]+) guest main (-?[0-9.]+) "
    r"guest all (-?[0-9.]+) ms \(([0-9]+) threads\)"
    r"(?:; queued (-?[0-9.]+) ms, margin " + NUM + r" ms, queued for due ([-+][0-9.]+) refreshes; "
    r"cause ([a-z]+))?")
# ROADMAP item 147: why each late picture missed the refresh it was due at, named by the app
# (app/jni/ontime.h why_late); a LATE line of before carries none.
CAUSES = ("unqueued", "flip", "queue", "margin", "guest", "backlog", "render")


def parse_late(text):
    m = LATE_RE.match(text)
    if not m:
        return None
    g = m.groups()
    names = ("screen", "frame", "at", "by", "publish", "due", "latency", "shown", "parse", "draw",
             "rest", "present", "swap", "buffer", "queries", "query", "render", "main", "all",
             "threads")
    d = dict(zip(names, g))
    for k in names[1:]:
        d[k] = float(d[k])
    d["cause"] = g[23]
    if d["cause"] is not None and d["cause"] not in CAUSES:
        return None
    return d


def parse_screen(text):
    m = re.match(r"MEASURE pictures on the display, (top|bottom): ([0-9]+) intervals between new "
                 r"pictures shown; in refreshes: 1: ([0-9]+), 2: ([0-9]+), 3: ([0-9]+), 4\+: "
                 r"([0-9]+)", text)
    if not m:
        return None
    s = {"screen": m.group(1), "intervals": int(m.group(2)), "two": int(m.group(4)),
         "four": int(m.group(6))}
    s["later"] = num(r"queued: at their refresh [0-9]+, later ([0-9]+)", text, int)
    s["never"] = num(r"never shown ([0-9]+)", text, int)
    v = re.search(r"against the guest's VBlanks: on time ([0-9]+), late ([0-9]+) \(by 2 or more "
                  r"refreshes ([0-9]+)\), early ([0-9]+), load pauses ([0-9]+)", text)
    s["vblank"] = dict(zip(("on", "late", "late2", "early", "pauses"),
                           (int(x) for x in v.groups()))) if v else None
    return s


def parse_app(path):
    run = {"seconds": [], "screens": {}, "audio_line": False, "silence": None, "silent": None, "output_frames": None,
           "underruns": None, "partial": None,
           "rate": None, "mean_fps": None, "stages": {}, "late": [], "late_cap": False}
    for t in lines_of(path):
        if t.startswith("WINDOW "):
            s = parse_window(t)
            if s is None:
                raise SystemExit("perf-attribute: a WINDOW line it cannot read: " + t[:120])
            run["seconds"].append(s)
        elif t.startswith("LATE: ") and "the cap" in t:
            run["late_cap"] = True
        elif t.startswith("LATE "):
            d = parse_late(t)
            if d is None:
                raise SystemExit("perf-attribute: a LATE line it cannot read: " + t[:120])
            run["late"].append(d)
        elif t.startswith("MEASURE pictures on the display, "):
            s = parse_screen(t)
            if s is not None:
                run["screens"][s["screen"]] = s
        elif t.startswith("MEASURE audio over the window"):
            run["audio_line"] = True
            run["silence"] = num(r"\(" + NUM + r" %\)", t)
            # Round 151's review: the verdict takes the counts, not the rounded "(x.xx %)".
            c = re.search(r"silence ([0-9]+) of ([0-9]+) output frames", t)
            if c:
                run["silent"], run["output_frames"] = int(c.group(1)), int(c.group(2))
            run["underruns"] = num(r"underruns ([0-9]+)", t, int)
            run["rate"] = num(r", " + NUM + r" a second", t)
            run["hz"] = num(r" output frames at ([0-9]+) Hz", t, int)
        elif t.startswith("MEASURE window ended early"):
            run["partial"] = t
        elif t.startswith("MEASURE interval "):
            run["mean_fps"] = num(r" mean " + NUM + r";", t)
        elif t.startswith("MEASURE stages, "):
            for name in ("wait", "draw", "present", "swap"):
                v = num(r"\b" + name + r" " + NUM, t)
                if v is not None:
                    run["stages"][name] = v
    return run


def parse_guest(path):
    """guest.log's MEASURE blocks, and the frames of its loads: an input script's anchors
    ("guest: input anchor N romfs|open <file> at frame F", ipc_hid.cpp), each the game opening a
    file - a scene or the save."""
    blocks, loads = [], []
    for t in lines_of(path):
        a = re.match(r"guest: input anchor [0-9]+ \S+ \S+ at frame ([0-9]+)$", t)
        if a:
            loads.append(int(a.group(1)))
            continue
        m = re.match(r"guest: MEASURE frames ([0-9]+)-([0-9]+), mean ms per frame: frame " + NUM +
                     r" \| game " + NUM + r" \| compare " + NUM + r" copy " + NUM, t)
        if not m:
            continue
        b = {"x": int(m.group(1)), "y": int(m.group(2)), "game": float(m.group(4)),
             "compare": float(m.group(5)), "copy": float(m.group(6)), "dsp": None, "fault": None,
             "slot": num(r" slot " + NUM + r" \|", t)}
        # Round 152: the guest's busy time, dsp and fault inside game (counted once).
        b["busy"] = b["game"] + b["compare"] + b["copy"] + (b["slot"] or 0.0)
        d = re.search(r"\| in the game: dsp " + NUM + r" ms per frame, the write-fault handler "
                      r"over the block: ([0-9]+) faults, " + NUM + r" us", t)
        if d:
            n = b["y"] - b["x"] + 1
            b["dsp"] = float(d.group(1))
            b["fault"] = float(d.group(3)) / 1000.0 / n
            b["game"] = max(0.0, b["game"] - b["dsp"] - b["fault"])
        blocks.append(b)
    return blocks, loads


def drift(secs):
    """The guest's VBlank rate against the top display's over the run (round 153): (ppm, guest Hz,
    top Hz, bottom Hz, seconds between slips or None, slips predicted in the window); None when
    the WINDOW lines lack it; a string (why) when a rate is outside RATE_HZ."""
    if not secs or any(s.refresh is None for s in secs):
        return None
    hz = {}
    for k in ("top", "bottom"):
        n = sum(s.refresh[k][1] for s in secs)
        ms = sum(s.refresh[k][0] * s.refresh[k][1] for s in secs)
        hz[k] = 1000.0 * n / ms if ms > 0 else None
    vb = sum(s.refresh["vblanks"][1] for s in secs if s.refresh["vblanks"][0] > 0)
    span = sum(s.refresh["vblanks"][1] / s.refresh["vblanks"][0] for s in secs
               if s.refresh["vblanks"][0] > 0)
    if hz["top"] is None or span <= 0:
        return None
    guest = vb / span
    lo, hi = RATE_HZ
    for name, r in (("the guest's VBlanks %.4f a second", guest),
                    ("the top display's refresh %.4f Hz", hz["top"])):
        if not lo <= r <= hi:
            return (name + ", outside %g-%g Hz") % (r, lo, hi)
    ppm = (guest / hz["top"] - 1.0) * 1e6
    slip = 1.0 / abs(guest - hz["top"]) if guest != hz["top"] else None
    slips = int(span / slip) if slip else 0
    return ppm, guest, hz["top"], hz["bottom"], slip, slips


def classify_late(lates):
    """Each late picture's class, the first that fits (round 153; the module's doc)."""
    classes = []
    for d in lates:
        if d["parse"] + d["draw"] + d["present"] + d["swap"] > APP_MS:
            c = "app"
        elif d["publish"] > d["due"] - d["latency"]:
            c = "guest"
        elif d["render"] > SCHED_MS or d["main"] > SCHED_MS:
            c = "sched"
        elif d["query"] > QUERY_MS:
            c = "query"
        else:
            c = "unknown"
        classes.append(c)
    return classes


def late_lines(run, new, trans=None):
    """The drift line and the late pictures' classes (round 153), for before the perf: line."""
    out = []
    dr = drift(run["seconds"])
    if dr is None:
        out.append("attribute: drift missing (WINDOW lines without the refresh periods: a log of "
                   "before round 153)")
    elif isinstance(dr, str):
        out.append("attribute: drift not measurable (%s)" % dr)
        dr = None
    else:
        ppm, guest, top, bottom, slip, slips = dr
        out.append("attribute: drift %+.0f ppm, %s, %d slips predicted in the window (guest %.4f "
                   "VBlanks a second, top display %.4f Hz, bottom %s)" % (
                       ppm, "slip every %.1f s" % slip if slip else "no slip", slips, guest, top,
                       "%.4f Hz" % bottom if bottom else "no period"))
    late = sum(run["screens"][k]["vblank"]["late"] for k in ("top", "bottom")
               if k in run["screens"] and run["screens"][k]["vblank"]) if new else 0
    lates = run["late"]
    if not lates:
        if late:
            out.append("attribute: late pictures %d not attributed: no LATE lines (a log of before "
                       "round 153)" % late)
        return out
    classes = classify_late(lates)
    order = ("app", "guest", "sched", "query", "unknown")
    n = len(lates)
    out.append("attribute: late pictures %d (LATE lines %d%s): %s" % (
        late, n, ", the cap reached" if run["late_cap"] else "",
        ", ".join("%s %.1f %% (%d)" % (c, 100.0 * classes.count(c) / n, classes.count(c))
                  for c in order)))
    out.append("attribute: unknown %d late pictures against %s predicted slips" % (
        classes.count("unknown"), dr[5] if dr is not None else "no"))
    # ROADMAP item 147: the app's own cause on each LATE line (ontime.h why_late), over the run and
    # outside the transition seconds (D40's share; a LATE line's second is its "at", seconds from
    # the window's origin as the WINDOW lines count them).
    def causes(named):
        return ", ".join("%s %.1f %% (%d)" % (c, 100.0 * named.count(c) / len(named),
                                             named.count(c)) for c in CAUSES)
    named = [d["cause"] for d in lates if d["cause"] is not None]
    if named:
        out.append("attribute: late pictures by the app's cause (LATE lines %d): %s" % (
            len(named), causes(named)))
        if trans is not None:
            outside = [d["cause"] for d in lates if d["cause"] is not None and
                       not (0 <= int(d["at"]) < len(trans) and trans[int(d["at"])])]
            out.append("attribute: late pictures by the app's cause outside transition seconds "
                       "(LATE lines %d)%s" % (len(outside), ": " + causes(outside) if outside
                                              else ""))
    return out


def guest_stages(blocks, a, b):
    """ms of each guest stage over frames [a, b)."""
    out = {}
    for blk in blocks:
        lo, hi = max(a, blk["x"]), min(b, blk["y"] + 1)
        if hi <= lo:
            continue
        for name in ("game", "compare", "copy", "dsp", "fault", "slot", "busy"):
            if blk[name] is not None:
                out[name] = out.get(name, 0.0) + blk[name] * (hi - lo)
    return out


def median(xs):
    xs = sorted(xs)
    n = len(xs)
    return xs[n // 2] if n % 2 else (xs[n // 2 - 1] + xs[n // 2]) / 2.0


def base_load(secs, own, blocks):
    """ROADMAP item 117, D37: (guest ms a VBlank, app ms a picture, why-missing). Each is the
    median over the run's seconds that count no load pause and show a new picture (`own`: D31's
    load pause; D36's "no new picture"). Guest: the block field "busy" (game + compare + copy +
    slot, the dsp and write-fault times inside game) of the guest frames the second shares with
    the MEASURE blocks, over those frames. App: the WINDOW line's stages summed (all but wait: the
    app idle until the guest's next frame is no work) over the second's new pictures, the worse
    screen's count (on time + late + early). A source with no such second is None, never a value."""
    guest, app = [], []
    for i, s in enumerate(secs):
        if own[i]:
            continue
        busy = guest_stages(blocks, s.a, s.b).get("busy")
        frames = sum(min(s.b, b["y"] + 1) - max(s.a, b["x"]) for b in blocks
                     if min(s.b, b["y"] + 1) > max(s.a, b["x"]))
        if busy is not None and frames > 0:
            guest.append(busy / frames)
        if s.display is not None:
            pictures = max(d["on"] + d["late"] + d["early"] for d in s.display)
            if pictures > 0:
                app.append(sum(ms for k, ms in s.app.items() if k != "wait") / pictures)
    return (median(guest) if guest else None, median(app) if app else None)


def known_profiles(perf_md):
    names = []
    try:
        with open(perf_md) as f:
            text = f.read()
    except OSError:
        return None
    part = text.split("## Profiles", 1)[-1].split("## Log", 1)[0]
    for m in re.finditer(r"^\| `([^`]+)` \|", part, re.M):
        names.append(m.group(1))
    return names


def verdict(profile, app_log, guest_log):
    """The lines to print, the last one the perf: line, and the exit code."""
    scene = profile
    run = parse_app(app_log)
    blocks, loads = parse_guest(guest_log) if guest_log else ([], [])
    secs = run["seconds"]
    out = []

    def error(what):
        return out + ["perf: ERROR %s missing %s" % (scene, what)], 2

    if not secs:
        return error("the WINDOW lines (a run with --ei profile 1?)")
    for k in ("top", "bottom"):
        if k not in run["screens"]:
            return error("the MEASURE pictures on the display line of the %s screen" % k)
    # A run without sound (okarina-linux before its ALSA output) has no MEASURE audio line and reads
    # no audio in any second; it is judged on its pictures and says once that the sound is not
    # measured. A log with audio read, or with an audio line lacking its counts, is still an ERROR.
    no_sound = not run["audio_line"] and all(s.audio_read == 0 for s in secs)
    if no_sound:
        for s in secs:
            if s.silent is None:
                s.silent = 0
        run["silent"], run["output_frames"], run["underruns"] = 0, 0, 0
    elif run["silent"] is None or not run["output_frames"]:
        return error("the MEASURE audio line's silence (a run without sound?)")
    if any(s.silent is None for s in secs):
        return error("the WINDOW lines' per-second silence counts (D35)")
    missing = []
    if any(s.display is None for s in secs):
        missing.append("the WINDOW lines' on-time counts")
    if any(run["screens"][k]["vblank"] is None for k in ("top", "bottom")):
        missing.append("the MEASURE pictures on the display lines' on-time counts")
    if guest_log and blocks and any(b["dsp"] is None for b in blocks):
        missing.append("guest.log's dsp and write-fault handler times")
    if guest_log and not blocks:
        missing.append("guest.log's MEASURE blocks")
    new = not missing or missing == ["guest.log's dsp and write-fault handler times"]
    if run["partial"]:
        out.append("attribute: " + run["partial"])
    # Load pauses per second.
    n = len(secs)
    if new:
        own = [any(d["pauses"] > 0 for d in s.display) or
               all(d["on"] + d["late"] + d["early"] + d["pauses"] == 0 for d in s.display)
               for s in secs]
        holds = [own[i] or (i + 1 < n and own[i + 1]) for i in range(n)]
        # D36: a transition second counts a load pause or shows no new picture (`own`), or is
        # the second right before or after one.
        trans = [own[i] or (i > 0 and own[i - 1]) or (i + 1 < n and own[i + 1]) for i in range(n)]
    else:
        # The stand-in: a load second by its guest frames or by a load in guest.log; the second
        # after it holds the pause's long interval, the one before it an underrun the load began.
        own = [s.b - s.a < STANDIN_FRAMES or any(s.a <= f < s.b for f in loads) for s in secs]
        holds = [own[i] or (i > 0 and own[i - 1]) or (i + 1 < n and own[i + 1]) for i in range(n)]
        trans = holds
    # The pictures, per screen.
    pictures_ok = True
    no_outside = None  # D40: the first screen with no picture outside the transition seconds
    for k in ("top", "bottom"):
        sc = run["screens"][k]
        if new:
            v = sc["vblank"]
            counted = v["on"] + v["late"] + v["early"]
            if counted == 0:
                return error("pictures on the %s screen's display (none counted)" % k)
            share = 100.0 * v["on"] / counted
            # D36: a picture 2+ late in a transition second does not fail the scene (it counts
            # in the share above); `late2` is the 2+ late pictures outside the transition seconds.
            ix = 0 if k == "top" else 1
            late2 = sum(s.display[ix]["late2"] for i, s in enumerate(secs) if not trans[i])
            late2_in = sum(s.display[ix]["late2"] for i, s in enumerate(secs) if trans[i])
            out.append("attribute: %s on time %.2f %% (%d of %d; late %d, by 2+ %d, early %d; load "
                       "pauses %d left out); 2+ late outside transition seconds %d, inside them "
                       "%d (D36)" % (k, share, v["on"], counted, v["late"], v["late2"],
                                     v["early"], v["pauses"], late2, late2_in))
            # D40: the share the gate judges is the run's totals less the transition seconds'
            # own counts (their WINDOW lines), so a second's counts move between the two shares
            # and the totals stay the MEASURE line's.
            t_on = sum(s.display[ix]["on"] for i, s in enumerate(secs) if trans[i])
            t_bad = sum(s.display[ix]["late"] + s.display[ix]["early"]
                        for i, s in enumerate(secs) if trans[i])
            o_on = max(0, v["on"] - t_on)
            o_bad = max(0, v["late"] + v["early"] - t_bad)
            if all(trans) or o_on + o_bad == 0:
                # Never a pass; the ERROR comes after the checks below, so theirs keep their words.
                out.append("attribute: %s on time outside transition seconds: no picture outside "
                           "them (transition seconds %d of %d) (D40)" % (k, sum(trans), n))
                no_outside = no_outside or k
                pictures_ok = False
                continue
            share = 100.0 * o_on / (o_on + o_bad)
            out.append("attribute: %s on time outside transition seconds %.2f %% (%d of %d; late "
                       "or early %d; transition seconds %d of %d, their late or early %d) (D40)"
                       % (k, share, o_on, o_on + o_bad, o_bad, sum(trans), n, t_bad))
        else:
            if sc["intervals"] == 0:
                return error("pictures on the %s screen's display (none counted)" % k)
            share = 100.0 * sc["two"] / sc["intervals"]
            late2 = sc["later"] if sc["later"] is not None else 0
            out.append("attribute: %s stand-in: 2-refresh share %.2f %% (%d of %d), late (queued "
                       "later) %d" % (k, share, sc["two"], sc["intervals"], late2))
        if share < KEEP or late2 > 0:
            pictures_ok = False
    silent, frames = run["silent"], run["output_frames"]
    silence = 100.0 * silent / frames if frames else 0.0
    # D35 as D41 (owner 2026-12-02) widens it: only the silence and the underruns of the seconds
    # outside the transition seconds count - D36's window (the pause's second, the one before and
    # the one after), where D35 left out only the pause's second and the one before.
    counted = sum(secs[i].silent for i in range(n) if not trans[i])
    outside = [i for i in range(n) if secs[i].underruns > 0 and not trans[i]]
    sound_ok = counted * 10000 <= frames * SILENCE_PER_10000 and not outside  # D34: 0.15 %
    if no_sound:
        sound_ok = True
        out.append("attribute: the sound is not measured (a run without sound: no MEASURE audio "
                   "line, no audio read); the verdict is the pictures'")
    else:
        out.append("attribute: silence %.3f %% whole run (%d of %d output frames; for the record), "
                   "counted (D35, D41: seconds outside transition seconds) %.3f %% (%d), underruns "
                   "%s, seconds with underruns outside transition seconds %d"
                   % (silence, silent, frames, 100.0 * counted / frames, counted,
                      run["underruns"], len(outside)))
    out.extend(late_lines(run, new, trans))  # round 153
    if missing:
        out.append("attribute: missing (a log of before round 151): " + "; ".join(missing) +
                   ("; D31's stand-in used" if not new else "; the guest's stages without them"))
    # ROADMAP item 117, D37: each side's steady cost, ahead of the verdict (a missing source is an
    # ERROR, never a made-up value; the stand-in's logs of before round 151 have no per-second
    # picture counts and so no app load).
    def load_line():
        if not new:
            return None, ("the base load's sources (the WINDOW and MEASURE lines' on-time counts, "
                          "guest.log's MEASURE blocks with their dsp and fault times; a log of "
                          "before round 151; item 117)")
        g_ms, a_ms = base_load(secs, own, blocks)
        if g_ms is None or a_ms is None:
            return None, "the base load's %s (item 117)" % (
                "guest.log's MEASURE blocks" if g_ms is None else
                "WINDOW lines' on-time counts with a second of a new picture and no load pause")
        return "perf: LOAD %s guest %.1f app %.1f" % (scene, g_ms, a_ms), None

    if pictures_ok and sound_ok:
        line, why = load_line()
        if line is None:
            return error(why)
        out.append(line)
        out.append("perf: END %s" % scene)
        return out, 0
    # The worst second (round 151's re-review). A second that holds a load pause stays in the
    # ranking by its late pictures and underruns - a fault of its own - but its longest interval
    # (the pause's) never decides, and one whose only fault is the pause is never chosen.
    def late(i, field):
        return max(d[field] for d in secs[i].display) if new else 0

    def own_fault(i):
        return late(i, "late") > 0 or secs[i].underruns > 0 or secs[i].silent > 0

    def late2_out(i):
        # D36: a 2+ late picture in a transition second is no work source for one.
        return 0 if trans[i] else late(i, "late2")

    def longest(i):
        return 0.0 if holds[i] else secs[i].longest
    # ASSUMPTION: a run's first WINDOW second is the app's startup (shader binaries, the first
    # texture uploads; round 151: frames 4-47, 13 shaders and 51 textures in sword-1b), never the
    # scene's own cost, so it is left out of the ranking (its pictures and sound still count in
    # the totals above); flips if the owner's scenes start mid-play (a save state, no cold start).
    if n < 2:
        return error("a second after the run's first (the first is startup)")
    pool = [i for i in range(1, n) if not holds[i] or own_fault(i)]
    if not pool:
        return error("a second without a load pause (every second holds one)")
    line, why = load_line()
    if line is None:
        return error(why)
    if no_outside:
        return error("pictures on the %s screen's display outside transition seconds (D40)"
                     % no_outside)
    out.append(line)
    if not pictures_ok:
        # When 2+ late pictures outside the transition seconds fail the run, the second named is
        # one of them (D36); otherwise the share fails and the most late pictures lead.
        fail2 = [i for i in pool if late2_out(i) > 0]
        # D40: the share is judged outside the transition seconds, so a second named for it is
        # one of those with a late or early picture.
        off_trans = [i for i in pool if not trans[i] and
                   any(d["late"] + d["early"] > 0 for d in secs[i].display)] if new else []
        if new and fail2:
            pool = fail2
        elif off_trans:
            pool = off_trans
        key = lambda i: (late(i, "late"), late2_out(i), secs[i].underruns, secs[i].silent,
                         longest(i))
    else:
        key = lambda i: (0 if trans[i] else secs[i].underruns, 0 if trans[i] else secs[i].silent,
                         secs[i].underruns, secs[i].silent, late(i, "late"), late2_out(i),
                         longest(i))
    worst = max(pool, key=lambda i: (key(i), -i))
    s = secs[worst]
    # The silence fails, and no second has an underrun or silence of its own: no second can be
    # named for it; the stage says so, its ms the silence over the window.
    no_place = pictures_ok and all(secs[i].underruns == 0 and secs[i].silent == 0 for i in pool)
    # Round 152: the busier side first, then its largest stage. The app's wait (idle for the
    # guest's next frame) is no work (round 151's review: it won 222 of sword-1's 348 seconds).
    # Round 151's rule (the largest single stage of either side) named guest:game in the heavy
    # sword stretch (frames 14047-14107), where the app waited 14.8 ms of the second.
    app = [(name, ms) for name, ms in s.app.items() if name != "wait"]
    g = guest_stages(blocks, s.a, s.b)
    guest = [(name, ms) for name, ms in g.items() if name != "busy"]
    app_busy, guest_busy = sum(ms for _, ms in app), g.get("busy", 0.0)
    side, pick = ("guest", guest) if guest and guest_busy > app_busy else ("app", app)
    name, ms = max(pick, key=lambda x: x[1])
    if no_place:
        side, name, ms = "audio", "silence", 1000.0 * counted / (run.get("hz") or 48000)
    out.append("attribute: worst second: WINDOW %d s, guest frames %d-%d, longest interval %.1f ms, "
               "the app waiting %.1f ms%s" % (s.label, s.a, s.b, s.longest, s.app["wait"],
                  ", audio callback p50 %d p95 %d max %d us" % s.callback if s.callback else ""))
    out.append("attribute: busy in that second: app %.1f ms, guest %.1f ms" % (app_busy, guest_busy))
    out.append("perf: SLOW %s frames %d-%d %s:%s %.1f" % (scene, s.a, s.b, side, name, ms))
    return out, 0


# --- tools/perf-check.sh: a run against the profile's last docs/perf.md row -------------------
def last_row(perf_md, profile):
    row = None
    with open(perf_md) as f:
        for line in f:
            cells = [c.strip() for c in line.split("|")]
            if len(cells) > 6 and cells[5].startswith("`%s`" % profile):
                row = cells
    return row


def row_numbers(cells):
    scene, fps = cells[4], cells[6]
    r = {}
    r["rate"] = num(NUM + r" audio frames/s", scene)
    r["underruns"] = num(r"([0-9]+) underruns", scene, int)
    r["silence"] = num(NUM + r" % silence", scene)
    for k in ("top", "bottom"):
        m = re.search(r"\b" + k + r"\b[^%]*?" + NUM + r" %", scene)
        r[k] = float(m.group(1)) if m else None
    for k in ("present", "swap", "draw", "wait"):
        r[k] = num(r"\b" + k + r" " + NUM, scene)
    r["mean_fps"] = num(r"mean " + NUM, fps)
    return r


def run_numbers(app_log, row_on_time):
    run = parse_app(app_log)
    exact = 100.0 * run["silent"] / run["output_frames"] if run["output_frames"] else None
    r = {"rate": run["rate"], "underruns": run["underruns"],
         "silence": exact if exact is not None else run["silence"],
         "mean_fps": run["mean_fps"]}
    for k in ("top", "bottom"):
        sc = run["screens"].get(k)
        r[k] = None
        if sc is None:
            continue
        v = sc["vblank"]
        if row_on_time and v is not None:
            counted = v["on"] + v["late"] + v["early"]
            r[k] = 100.0 * v["on"] / counted if counted else 100.0
        elif sc["intervals"]:
            r[k] = 100.0 * sc["two"] / sc["intervals"]
    for k in ("present", "swap", "draw", "wait"):
        r[k] = run["stages"].get(k)
    return r


# Which way is worse: +1 higher is worse, -1 lower is worse, 0 neither (only a change).
DIRECTION = {"rate": -1, "underruns": +1, "silence": +1, "top": -1, "bottom": -1,
             "present": +1, "swap": +1, "draw": +1, "wait": 0, "mean_fps": -1}


def check(profile, app_log, perf_md, tolerances):
    cells = last_row(perf_md, profile)
    if cells is None:
        raise SystemExit("perf-check: no row of profile %s in %s" % (profile, perf_md))
    row = row_numbers(cells)
    on_time = "on time" in cells[4]
    run = run_numbers(app_log, on_time)
    out = ["check: against the row of %s (%s)" % (cells[1], cells[2][:60])]
    worse, better, changed = [], [], []
    for k in ("rate", "underruns", "silence", "top", "bottom", "present", "swap", "draw", "wait",
              "mean_fps"):
        a, b = run.get(k), row.get(k)
        tol = tolerances.get(k)
        if a is None or b is None or tol is None:
            out.append("check: %s not compared (run %s, row %s)" % (k, a, b))
            continue
        d = a - b
        word = "same"
        if abs(d) > tol:
            sign = DIRECTION[k]
            word = "changed" if sign == 0 else ("worse" if d * sign > 0 else "better")
        item = "%s %g (row %g, tolerance %g)" % (k, a, b, tol)
        {"worse": worse, "better": better, "changed": changed}.get(word, []).append(item)
        out.append("check: %s %s" % (word, item))
    if worse:
        out.append("perf: CHECK %s worse: %s" % (profile, "; ".join(worse)))
        return out, 1
    if better:
        out.append("perf: CHECK %s better: %s" % (profile, "; ".join(better)))
        return out, 0
    out.append("perf: CHECK %s same" % profile)
    return out, 0


def main(argv):
    perf_md = None
    if argv and argv[0] == "--check":
        args = argv[1:]
        tolerances = {}
        rest = []
        i = 0
        while i < len(args):
            if args[i] == "--row" and i + 1 < len(args):
                perf_md = args[i + 1]
                i += 2
            elif args[i] == "--tol" and i + 1 < len(args) and "=" in args[i + 1]:
                k, v = args[i + 1].split("=", 1)
                tolerances[k] = float(v)
                i += 2
            else:
                rest.append(args[i])
                i += 1
        if len(rest) != 2 or perf_md is None:
            sys.stderr.write("usage: perf-attribute.py --check <profile> <log> --row <perf.md> "
                             "[--tol NAME=VALUE ...]\n")
            return 2
        try:
            out, code = check(rest[0], rest[1], perf_md, tolerances)
        except (SystemExit, OSError) as e:
            sys.stderr.write("%s\n" % e)
            return 2
        print("\n".join(out))
        return code
    if len(argv) not in (2, 3):
        sys.stderr.write(__doc__.split("\n\n")[1] + "\n")
        return 2
    import os
    perf_md = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs", "perf.md")
    names = known_profiles(perf_md)
    if names is not None and argv[0] not in names:
        sys.stderr.write("perf-attribute: %s is not a profile of docs/perf.md (%s)\n" %
                         (argv[0], ", ".join(names)))
        return 2
    try:
        out, code = verdict(argv[0], argv[1], argv[2] if len(argv) == 3 else None)
    except (SystemExit, OSError) as e:
        sys.stderr.write("%s\n" % e)
        return 2
    print("\n".join(out))
    return code


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
