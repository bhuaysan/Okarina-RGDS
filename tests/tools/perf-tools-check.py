#!/usr/bin/env python3
"""Round 151 (ROADMAP item 106): tools/perf-attribute.py and tools/perf-check.sh on synthetic logs.

Usage: python3 tests/tools/perf-tools-check.py <scratch dir>
Prints "PERF TOOLS CHECK: PASS <n> cases" last, or FAIL lines and exits 1.

Each case writes an app log (logcat lines, tag OOT3D, the app's WINDOW and MEASURE lines of
round 151 or of round 150) and a guest log, runs the tool and checks its last line and its
exit code; every perf: verdict must be the last line on stdout. The cases:
  end            both screens >= 99 % on time, none 2+ late, 0.05 % silence, the only underruns in
                 a second whose next second counts a load pause: perf: END
  late-second    a second with 3 late pictures on the top screen among seconds with 1: SLOW at
                 that second's guest frames, its largest stage the app's draw
  tie            two seconds with 2 late each: the one with the longer interval; its app wait of
                 800 ms is no stage (round 151's review): the guest's game (7 ms x 60 frames) is
  worse-screen   the bottom screen alone below 99 %: SLOW (the worse of the two counts)
  late2          99.9 % on time but one picture 2 refreshes late: SLOW
  guest-stage    the worst second's guest frames inside a guest block with a large write-fault
                 time: guest:fault, its ms the block's per-frame mean times the shared frames
  game-rest      a block whose game holds a large dsp part: guest:dsp, and game counted without it
  sound          pictures pass, 0.3 % silence with underruns in a second with no load pause: SLOW
                 at that second, the app the busier side (its texture uploads)
  pause-sound    pictures pass, 0.3 % silence, every underrun and all silence in load-pause
                 seconds: END (D35; round 151 said SLOW at the second with the most underruns)
  pause-ok       0.08 % silence, underruns only in a second with a load pause and in one with no
                 new picture at all: END
  outside        0.08 % silence, but one underrun in a second with no load pause near it: SLOW
  old-end        a round-150 log (no on-time fields): the fields named as missing, the 2-refresh
                 share stands in: 99.4 % and no queued-later picture: END
  old-slow       a round-150 log at 98.7 %: SLOW, the worst second by the longest interval among
                 the seconds that hold no load stand-in
  partial        a log whose window ended early: its line is repeated, the verdict still given
  at-line        exactly 99.00 % on time and exactly 0.15 % silence: END (round 151's falsifier;
                 D34, owner 2026-11-30: the silence limit 0.15 %, was 0.1 %)
  standin-frames a round-150 log whose underruns are all in a second with 40 guest frames read:
                 END, that second is the stand-in's load second (round 151's falsifier)
  silence-counts the review of round 151: "silence 26200 of 16897455 ... (0.15 %)", which is
                 0.155 %: SLOW, the silence taken from the counts, not the rounded figure
  silence-d34    D34 (owner 2026-11-30): 0.12 % silence: END; 0.16 %: SLOW
  no-late-pause  the review of round 151: the pictures fail on the whole, but no second has a late
                 one; a load-pause second's 400 ms interval is the longest: never chosen, the
                 longest of the others (frames 420-480) is
  tie-pause      two seconds with 2 late, one of them holding a load pause: the other
  tie-late2      two seconds with 2 late and the same interval: the one with 2+ late
  all-pause      every second holds a load pause: perf: ERROR ... missing a second without one
  standin-late   the review of round 151 (sword-1's second 160): a round-150 log whose underruns
                 (17) fall in a second of 57 guest frames with an 80.7 ms interval and no load in
                 guest.log: the interval no longer excuses them: SLOW at that second
  standin-anchor a round-150 log with a load in guest.log (an input anchor at frame 250) and 60
                 frames in every second: underruns in its second and a 1006 ms interval in the
                 next are held: END
  late-before-pause  round 151's re-review: 5 late (2+ 2) in a second just before a load pause,
                 the rest clean: SLOW at that second (dc720ce's version named a clean one)
  late-in-pause  3 late in the pause's own second (its 400 ms interval), another second with a
                 60 ms interval and none late: the pause second, by its late pictures
  sound-at-load  0.3 % silence, every underrun in a second before a load pause: END (D35)
  silence-nowhere 0.3 % silence, all of it in the run's first second: the stage audio:silence
  d35-pause      D35 (owner 2026-12-01): 0.3 % silence, all of it in load-pause seconds (and the
                 second before one), no underrun outside: END, both silences printed
  d35-outside    the same silence in a second without a load pause: SLOW at that second
  d35-missing    WINDOW lines without their per-second silence counts: perf: ERROR ... missing,
                 never END
  busy-app       round 152: no app stage beats the guest's game, but the app's stages summed do:
                 app:draw (round 151's rule named guest:game)
  busy-guest     the app's draw beats every guest stage, the guest's sum is larger: guest:game
  busy-dsp-once  game holds a 5 ms dsp part: counted once, the app is busier: app:draw
  busy-slot      the guest's slot copy counts as its work and tips the sides: guest
  first-second   the run's first second (startup) has the most late pictures: never chosen
  one-second     a run of one second: perf: ERROR ... missing a second after the run's first
  bad-profile    a profile docs/perf.md does not have: exit 2, no perf: line
  no-window      a log with no WINDOW line: perf: ERROR ... missing the WINDOW lines, exit 2
  no-audio       the review of round 151: no MEASURE audio line (a run without sound), the pictures
                 good: perf: ERROR ... missing the MEASURE audio line's silence, exit 2, never END
  no-pictures    a screen with no picture counted: perf: ERROR, never 100 % on time
  check-same     perf-check.sh with a run equal to the profile's last row within the tolerances:
                 perf: CHECK <profile> same, exit 0
  check-worse    the run's silence 0.10 points above the row (tolerance 0.04): worse, exit 1
  check-better   the run's draw 1 ms below the row: better, exit 0
  check-last     two rows of the profile: the last one is compared
Round 153 (ROADMAP item 113 (d), (e)):
  drift          WINDOW lines with the top display at 16.66667 ms and the guest at 59.94 VBlanks a
                 second: "attribute: drift -1000 ppm", a slip every 16.7 s, 0 in a 10 s window; the
                 verdict unchanged
  late-classes   eight LATE lines: one over APP_MS, one over APP_MS that was also published late
                 (app: first match wins), one published after it was due less the latency, one
                 with the render thread's run-queue wait over SCHED_MS, one with the query wait
                 over QUERY_MS, two at 2.0 s and 18.67 s (one slip apart) and one at 9.0 s with
                 unread waits (-1): app 25 %, guest, sched, query 12.5 % each, unknown 37.5 % (no
                 drift class: the fix round), 3 unknown against 1 predicted slip; printed before
                 the perf: line; the cap's line named
  late-noslip    the guest at 59.7 VBlanks a second: a slip every 3.3 s, 3 in the window; the two
                 late pictures unknown
  late-old       late pictures and no LATE line: said, not attributed
Falsify round 153:
  drift-weights  two WINDOW lines of different counts: the guest's VBlanks over the summed spans,
                 the top display's refreshes over their summed time, the bottom's not the reference
  late-window    late pictures one slip apart and one 2.5 s off the third slip: 3 unknown (the fix
                 round); the guest's main thread's run-queue wait alone: sched
  late-one       one late picture left: unknown
Round 153's fix round (the falsifier's blocker: the slip phase was fitted to the pictures it then
classed as drift):
  late-unexplained  unexplained late pictures at 10, 26, 60 and 95 s, slips every 16.7 s over a
                 100 s window: unknown 100 %, "unknown 4 late pictures against 6 predicted slips"
                 (fca5101's tool: drift 75 %)
  late-random    30 unexplained late pictures at seeded random times in 120 s: unknown 100 %
  drift-implausible  the guest at 119.4 VBlanks a second (both screens' counted, the device run of
                 fca5101): "drift not measurable", no slips against the unknowns
  drift-display  the top display at 8.33333 ms: not measurable either
"""
import os
import subprocess
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
TOOL = os.path.join(ROOT, "tools", "perf-attribute.py")
CHECK = os.path.join(ROOT, "tools", "perf-check.sh")
# Item 117: a round-150 log has no per-second picture counts, so no LOAD line (the stand-in's
# lines before it are still printed, and checked where a case names them).
OLD_LOAD = ("the base load's sources (the WINDOW and MEASURE lines' on-time counts, guest.log's "
            "MEASURE blocks with their dsp and fault times; a log of before round 151; item 117)")
PREFIX = "11-30 02:19:34.319 12019 12052 I OOT3D   : "

fails = []
cases = 0


def window(label, a, b, underruns=0, wait=500.0, draw=200.0, shader=0.0, texture=0.0,
           present=60.0, swap=90.0, longest=40.0, top=(30, 0, 0, 0, 0), bottom=(30, 0, 0, 0, 0),
           new=True, refresh=None, silent=None, nosilence=False):
    t = ("WINDOW %d s: guest frames %d-%d; audio read 205, underruns %d, silence %d; ms wait %.1f "
         "parse 40.0 draw %.1f (2000 draws: arrays 30.0 config 40.0 gl 130.0 rest 2.0) flush 0.8 "
         "load 0.0 read-back 0.0 transfer 40.0 shader %.1f (0) texture %.1f (0) present %.1f swap "
         "%.1f; longest interval %.1f ms" % (label, a, b, underruns,
                                             underruns * 300 if silent is None else silent, wait,
                                             draw, shader, texture, present, swap, longest))
    if nosilence:  # D35: a line without its "silence N" count
        t = t.replace(", silence %d" % (underruns * 300 if silent is None else silent), "")
    if new:
        t += ("; on the display top: on time %d, late %d (2+ %d), early %d, load pauses %d; "
              "bottom: on time %d, late %d (2+ %d), early %d, load pauses %d" % (top + bottom))
    if refresh is not None:  # round 153: (top ms, bottom ms, guest VBlanks a second)
        t += ("; audio callback us p50 900 p95 1500 max 2100 (205 callbacks); display refresh top "
              "%.5f ms (60), bottom %.5f ms (60); guest VBlanks %.4f a second (60)" % refresh)
    return t


def late(screen, at, parse=3.0, draw=9.0, present=1.0, swap=1.5, publish=-2.0, due=40.0,
         latency=16.7, render=0.5, main=0.5, query=0.2, cause=None):
    """A LATE line of the app (round 153; with `cause` the tail of ROADMAP item 147)."""
    return ("LATE %s frame 900 at %.3f s: 1 refreshes late; ms from the app's receive: publish "
            "%.3f, due %.3f, composite-to-present %.3f, shown 57.000; in the interval: parse %.3f "
            "draw %.3f replay rest 0.900 present %.3f swap %.3f buffer wait 0.100 ms; count-path "
            "queries 2 wait %.3f ms; runnable-waiting render %.3f guest main %.3f guest all %.3f "
            "ms (9 threads)" % (screen, at, publish, due, latency, parse, draw, present, swap,
                                query, render, main, main if main < 0 else main + 1.0) +
            ("; queued 31.000 ms, margin 11.000 ms, queued for due +1.00 refreshes; cause %s" %
             cause if cause else ""))


def screen(name, on, late, late2, early, pauses, two=None, intervals=None, later=0, new=True):
    intervals = intervals if intervals is not None else on + late + early + pauses
    two = two if two is not None else on
    t = ("MEASURE pictures on the display, %s: %d intervals between new pictures shown; in "
         "refreshes: 1: %d, 2: %d, 3: %d, 4+: %d; in the same refresh 0, never shown 0, present "
         "time lost 0; the largest distance of an interval from whole refreshes 0.87 ms; queued: "
         "at their refresh %d, later %d, earlier 0" %
         (name, intervals, early, two, late, max(0, intervals - two - late - early), intervals,
          later))
    if new:
        t += ("; against the guest's VBlanks: on time %d, late %d (by 2 or more refreshes %d), "
              "early %d, load pauses %d (left out); on time %.2f %%" %
              (on, late, late2, early, pauses,
               100.0 * on / max(1, on + late + early)))
    return t


def audio(silence, underruns):
    return ("MEASURE audio over the window (352.0 s): read 71885 frames, 204.20 a second (204.55 "
            "is real time), underruns %d, silence %d of 16897455 output frames at 48000 Hz "
            "(%.2f %%), xruns 0" % (underruns, int(silence * 168974.55), silence))


def tail(top, bottom, silence, underruns, stages=(8.0, 4.27, 1.23, 1.59), fps=29.73):
    return [
        "MEASURE interval 1: 10464 frames in 352 s after 0 s warm-up; frame time p50 34.569 ms "
        "p95 44.398 ms max 1006.687 ms; fps p50 28.93 p95 22.52 mean %.2f; RSS app 240424 kB "
        "guest 91596 kB" % fps,
        "MEASURE stages, profile 1, mean ms per frame over 20953 frames: wait %.3f | replay: parse "
        "0.765 draw %.3f (arrays 0.507 config 0.781 gl 2.935 rest 0.048, 38.0 draws) flush 0.018 "
        "load 0.000 gpu-wait 0.000 read-colour 0.000 detile-colour 0.000 depth-pass 0.000 "
        "detile-depth 0.000 transfer 0.821 | screens 0.003 present %.3f swap %.3f" % stages,
        top, bottom, audio(silence, underruns)]


def guest_block(x, y, game=7.0, compare=0.9, copy=0.2, dsp=None, fault=None, slot=0.1):
    t = ("guest: MEASURE frames %d-%d, mean ms per frame: frame 16.6 | game %.3f | compare %.3f "
         "copy %.3f file 0.000 | wait 8.000 slot %.3f | per frame: 6.4 GX commands, 49 heap "
         "pages compared, 48.7 write faults, 165242 record bytes" % (x, y, game, compare, copy,
                                                                     slot))
    if dsp is not None:
        t += (" | in the game: dsp %.3f ms per frame, the write-fault handler over the block: %d faults, %.0f us"
              % (dsp, 4870, fault))
    return t


def write(path, lines, prefix=PREFIX):
    with open(path, "w") as f:
        for ln in lines:
            f.write(prefix + ln + "\n")


def seconds(n, over=None):
    """n ordinary seconds of 60 guest frames each, from frame 0; over: {index: kwargs}."""
    out = []
    for i in range(n):
        kw = (over or {}).get(i, {})
        out.append(window(i + 1, i * 60, i * 60 + 60, **kw))
    return out


def blocks(n, over=None):
    out = []
    for i in range(n):
        kw = (over or {}).get(i, {})
        out.append(guest_block(i * 100 + 1, i * 100 + 100, **kw))
    return out


def run(args):
    p = subprocess.run(["python3", TOOL] + args, capture_output=True, text=True)
    return p.returncode, p.stdout.splitlines(), p.stderr


def expect(name, args, code, last, contains=()):
    global cases
    cases += 1
    rc, out, err = run(args)
    got = out[-1] if out else ""
    ok = rc == code and (got == last if last is not None else not any(l.startswith("perf:") for l in out))
    perf_lines = [i for i, l in enumerate(out) if l.startswith("perf:") and not l.startswith("perf: LOAD ")]
    if last is not None and perf_lines != [len(out) - 1]:
        ok = False
    for c in contains:
        if not any(c in l for l in out):
            ok = False
    if not ok:
        fails.append("FAIL %s: exit %d (want %d), last line [%s], want [%s]; stderr: %s; stdout: %s"
                     % (name, rc, code, got, last, err.strip()[:200], " / ".join(out)[:600]))


# The profile names come from docs/perf.md's Profiles table. The public mirror carries no
# docs/perf.md (tools/publish/public-paths.txt); there the attribution accepts any name, so the
# two cases of a refused name are skipped by name instead of failing.
REAL_PERF_MD = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "docs", "perf.md")
skipped = []


def expect_refused(name, args):
    if os.path.exists(REAL_PERF_MD):
        expect(name, args, 2, None)
    else:
        skipped.append(name)


def main():
    global cases
    d = sys.argv[1]
    os.makedirs(d, exist_ok=True)
    P = "sword-route-audio"
    g = os.path.join(d, "guest.log")
    write(g, blocks(10), prefix="")

    def app(name, lines):
        path = os.path.join(d, name + ".log")
        write(path, ["presentation on display 2"] + lines + ["END ok: frames read 600"])
        return path

    good_top = screen("top", 2985, 10, 0, 5, 3)
    good_bottom = screen("bottom", 2990, 5, 0, 5, 3)
    # end: the underrun in second 4 (index 3) is held by the pause the next second counts.
    a = app("end", seconds(10, {3: {"underruns": 2}, 4: {"top": (28, 0, 0, 0, 1)}}) +
            tail(good_top, good_bottom, 0.05, 2))
    expect("end", [P, a, g], 0, "perf: END sword-route-audio")

    over = {i: {"top": (29, 1, 0, 0, 0)} for i in range(10)}
    over[6] = {"top": (27, 3, 0, 0, 0), "draw": 700.0, "longest": 50.0}
    a = app("late-second", seconds(10, over) +
            tail(screen("top", 2960, 40, 0, 0, 0), good_bottom, 0.05, 0))
    expect("late-second", [P, a, g], 0, "perf: SLOW sword-route-audio frames 360-420 app:draw 700.0")

    over = {i: {"top": (29, 1, 0, 0, 0)} for i in range(10)}
    over[2] = {"top": (28, 2, 0, 0, 0), "longest": 51.0}
    over[7] = {"top": (28, 2, 0, 0, 0), "longest": 55.0, "wait": 800.0}
    a = app("tie", seconds(10, over) + tail(screen("top", 2960, 40, 0, 0, 0), good_bottom, 0.05, 0))
    expect("tie", [P, a, g], 0, "perf: SLOW sword-route-audio frames 420-480 guest:game 420.0")

    over = {5: {"bottom": (25, 5, 0, 0, 0), "present": 650.0}}
    a = app("worse-screen", seconds(10, over) +
            tail(good_top, screen("bottom", 2940, 50, 0, 10, 0), 0.05, 0))
    expect("worse-screen", [P, a, g], 0,
           "perf: SLOW sword-route-audio frames 300-360 app:present 650.0")

    over = {8: {"top": (29, 1, 1, 0, 0), "swap": 900.0}}
    a = app("late2", seconds(10, over) + tail(screen("top", 2997, 1, 1, 2, 0), good_bottom, 0.05, 0))
    expect("late2", [P, a, g], 0, "perf: SLOW sword-route-audio frames 480-540 app:swap 900.0")

    # guest-stage: second index 6 = frames 360-420; block 4 is frames 301-400 (41 shared frames:
    # 360-400, 15 ms each), block 5 401-500 (19 shared, 0.001 ms each).
    over = {6: {"top": (27, 3, 0, 0, 0)}}
    gb = os.path.join(d, "guest-fault.log")
    write(gb, blocks(10, {3: {"dsp": 0.5, "fault": 1500000.0, "game": 20.0},
                            4: {"dsp": 0.5, "fault": 100.0}}), prefix="")
    a = app("guest-stage", seconds(10, over) +
            tail(screen("top", 2960, 40, 0, 0, 0), good_bottom, 0.05, 0))
    expect("guest-stage", [P, a, gb], 0, "perf: SLOW sword-route-audio frames 360-420 guest:fault 615.0")

    gd = os.path.join(d, "guest-dsp.log")
    write(gd, blocks(10, {3: {"dsp": 14.0, "fault": 1000.0, "game": 20.0},
                            4: {"dsp": 14.0, "fault": 1000.0, "game": 20.0}}), prefix="")
    # dsp 14 ms x 60 frames = 840 ms; game 20 - 14 - 0.01 = 5.99 ms x 60 = 359.4 ms
    a = app("game-rest", seconds(10, over) +
            tail(screen("top", 2960, 40, 0, 0, 0), good_bottom, 0.05, 0))
    expect("game-rest", [P, a, gd], 0, "perf: SLOW sword-route-audio frames 360-420 guest:dsp 840.0")

    over = {2: {"underruns": 9, "texture": 300.0, "silent": 30000},
            6: {"underruns": 4, "silent": 20000}}
    a = app("sound", seconds(10, over) + tail(good_top, good_bottom, 0.30, 13))
    # Round 152: that second's texture 300 makes the app the busier side (730.8 > 492 ms).
    expect("sound", [P, a, g], 0, "perf: SLOW sword-route-audio frames 120-180 app:texture 300.0")

    over = {2: {"underruns": 9, "top": (20, 0, 0, 0, 1), "silent": 30000},
            6: {"underruns": 12, "shader": 950.0, "silent": 20000}, 7: {"top": (25, 0, 0, 0, 1)}}
    a = app("pause-sound", seconds(10, over) + tail(good_top, good_bottom, 0.30, 21))
    expect("pause-sound", [P, a, g], 0, "perf: END sword-route-audio")

    over = {2: {"underruns": 3, "top": (20, 0, 0, 0, 1)},
            5: {"underruns": 2, "top": (0, 0, 0, 0, 0), "bottom": (0, 0, 0, 0, 0)}}
    a = app("pause-ok", seconds(10, over) + tail(good_top, good_bottom, 0.08, 5))
    expect("pause-ok", [P, a, g], 0, "perf: END sword-route-audio")

    over = {2: {"underruns": 3, "top": (20, 0, 0, 0, 1)}, 7: {"underruns": 1}}
    a = app("outside", seconds(10, over) + tail(good_top, good_bottom, 0.08, 4))
    expect("outside", [P, a, g], 0, "perf: SLOW sword-route-audio frames 420-480 guest:game 420.0")

    # D35: the silence of load-pause seconds is not counted. Seconds 2 and 3 hold a pause
    # (second 3 counts it, second 2 is the one before); 0.3 % silence in them, none elsewhere.
    over = {2: {"silent": 25000, "underruns": 3}, 3: {"silent": 25692, "top": (20, 0, 0, 0, 1)}}
    a = app("d35-pause", seconds(10, over) + tail(good_top, good_bottom, 0.30, 3))
    expect("d35-pause", [P, a, g], 0, "perf: END sword-route-audio",
           contains=("silence 0.300 % whole run",
                     "counted (D35, D41: seconds outside transition seconds) 0.000 %"))
    over = {2: {"silent": 25000, "underruns": 3}, 3: {"top": (20, 0, 0, 0, 1)},
            6: {"silent": 25692, "draw": 640.0}}
    a = app("d35-outside", seconds(10, over) + tail(good_top, good_bottom, 0.30, 3))
    expect("d35-outside", [P, a, g], 0, "perf: SLOW sword-route-audio frames 360-420 app:draw 640.0",
           contains=("counted (D35, D41: seconds outside transition seconds) 0.152 %",))
    a = app("d35-missing", [window(i + 1, i * 60, i * 60 + 60, nosilence=True) for i in range(10)] +
            tail(good_top, good_bottom, 0.05, 0))
    expect("d35-missing", [P, a, g], 2, "perf: ERROR sword-route-audio missing the WINDOW lines' "
           "per-second silence counts (D35)")

    # Round-150 logs: no on-time fields.
    old = [window(i + 1, i * 60, i * 60 + 60, new=False) for i in range(10)]
    a = app("old-end", old + tail(screen("top", 0, 0, 0, 0, 0, two=5342, intervals=5375, new=False),
                                  screen("bottom", 0, 0, 0, 0, 0, two=5342, intervals=5375, new=False),
                                  0.07, 0))
    expect("old-end", [P, a, g], 2, "perf: ERROR sword-route-audio missing " + OLD_LOAD,
           contains=("missing (a log of before round 151)", "2-refresh share 99.39 %"))
    old = [window(i + 1, i * 60, i * 60 + 60, new=False, longest=40.0 + i) for i in range(10)]
    old[4] = window(5, 240, 257, new=False, longest=30.0)              # a load: 17 frames
    old[5] = window(6, 257, 317, new=False, longest=1006.0)            # the interval across it
    old[8] = window(9, 480, 540, new=False, longest=60.0, draw=720.0)  # 3.6 refreshes: no stand-in
    a = app("old-slow", old + tail(screen("top", 0, 0, 0, 0, 0, two=10322, intervals=10461, later=6,
                                          new=False),
                                   screen("bottom", 0, 0, 0, 0, 0, two=10348, intervals=10461,
                                          new=False), 0.17, 0))
    expect("old-slow", [P, a, g], 2, "perf: ERROR sword-route-audio missing " + OLD_LOAD,
           contains=("stand-in",))

    a = app("partial", seconds(3) + ["MEASURE window ended early: the run ended 2.5 s into the 20 s "
                                     "window; the MEASURE lines cover that part"] +
            tail(good_top, good_bottom, 0.05, 0))
    expect("partial", [P, a, g], 0, "perf: END sword-route-audio", contains=("ended early",))

    # Round 151's falsifier: D31's two bounds are inclusive. at-line: exactly 99.00 % on time on
    # the top screen (2970 of 3000) and exactly 0.15 % silence (25350 of 16900000 output frames):
    # END. standin-frames: a round-150 log whose only underruns fall in a second with 40 guest
    # frames read (the stand-in's load second, < 50) and a 45 ms longest interval: END.
    a = app("at-line", seconds(10, {2: {"silent": 25350}}) +
            tail(screen("top", 2970, 20, 0, 10, 0), good_bottom, 0.05, 0)[:-1] +
            ["MEASURE audio over the window (352.0 s): read 71885 frames, 204.20 a second (204.55 "
             "is real time), underruns 0, silence 25350 of 16900000 output frames at 48000 Hz "
             "(0.15 %), xruns 0"])
    expect("at-line", [P, a, g], 0, "perf: END sword-route-audio")
    old = [window(i + 1, i * 60, i * 60 + 60, new=False) for i in range(10)]
    old[4] = window(5, 240, 280, new=False, underruns=3, longest=45.0)
    old[5:] = [window(i + 1, i * 60 - 20, i * 60 + 40, new=False) for i in range(5, 10)]
    a = app("standin-frames", old + tail(
        screen("top", 0, 0, 0, 0, 0, two=5342, intervals=5375, new=False),
        screen("bottom", 0, 0, 0, 0, 0, two=5342, intervals=5375, new=False), 0.07, 3))
    expect("standin-frames", [P, a, g], 2, "perf: ERROR sword-route-audio missing " + OLD_LOAD)

    a = app("silence-counts", seconds(10, {1: {"silent": 26200}}) + tail(good_top, good_bottom, 0.05, 0)[:-1] +
            ["MEASURE audio over the window (352.0 s): read 71885 frames, 204.20 a second (204.55 "
             "is real time), underruns 0, silence 26200 of 16897455 output frames at 48000 Hz "
             "(0.15 %), xruns 0"])
    expect("silence-counts", [P, a, g], 0, "perf: SLOW sword-route-audio frames 60-120 guest:game 420.0",
           contains=("silence 0.155 %",))
    for name, pct, verdict in (("silence-d34-012", 0.12, "perf: END sword-route-audio"),
                               ("silence-d34-016", 0.16, "perf: SLOW sword-route-audio frames 60-120 guest:game 420.0")):
        a = app(name, seconds(10, {1: {"silent": int(pct * 168974.55)}}) +
                tail(good_top, good_bottom, pct, 0))
        expect(name, [P, a, g], 0, verdict)
    over = {3: {"top": (25, 0, 0, 0, 1), "longest": 400.0}, 7: {"longest": 52.0, "draw": 640.0}}
    a = app("no-late-pause", seconds(10, over) +
            tail(screen("top", 2960, 0, 0, 40, 1), good_bottom, 0.05, 0))
    expect("no-late-pause", [P, a, g], 0, "perf: SLOW sword-route-audio frames 420-480 app:draw 640.0")
    over = {2: {"top": (25, 2, 0, 0, 1), "longest": 300.0},
            6: {"top": (28, 2, 0, 0, 0), "longest": 45.0, "present": 610.0}}
    a = app("tie-pause", seconds(10, over) + tail(screen("top", 2960, 40, 0, 0, 1), good_bottom, 0.05, 0))
    expect("tie-pause", [P, a, g], 0, "perf: SLOW sword-route-audio frames 360-420 app:present 610.0")
    over = {2: {"top": (28, 2, 0, 0, 0), "longest": 45.0},
            6: {"top": (28, 2, 1, 0, 0), "longest": 45.0, "swap": 620.0}}
    a = app("tie-late2", seconds(10, over) + tail(screen("top", 2960, 40, 1, 0, 0), good_bottom, 0.05, 0))
    expect("tie-late2", [P, a, g], 0, "perf: SLOW sword-route-audio frames 360-420 app:swap 620.0")
    over = {i: {"top": (25, 0, 0, 0, 1)} for i in range(10)}
    a = app("all-pause", seconds(10, over) + tail(screen("top", 2960, 40, 0, 0, 10), good_bottom, 0.05, 0))
    expect("all-pause", [P, a, g], 2, "perf: ERROR sword-route-audio missing a second without a load "
           "pause (every second holds one)")
    old = [window(i + 1, i * 60, i * 60 + 60, new=False) for i in range(10)]
    old[6] = window(7, 360, 417, new=False, underruns=17, longest=80.7, draw=530.0)
    old[7] = window(8, 417, 480, new=False)
    two = (screen("top", 0, 0, 0, 0, 0, two=5342, intervals=5375, new=False),
           screen("bottom", 0, 0, 0, 0, 0, two=5342, intervals=5375, new=False))
    a = app("standin-late", old + tail(two[0], two[1], 0.05, 17))
    expect("standin-late", [P, a, g], 2, "perf: ERROR sword-route-audio missing " + OLD_LOAD)
    old = [window(i + 1, i * 60, i * 60 + 60, new=False) for i in range(10)]
    old[4] = window(5, 240, 300, new=False, underruns=4)
    old[5] = window(6, 300, 360, new=False, longest=1006.0)
    ga = os.path.join(d, "guest-anchor.log")
    write(ga, ["guest: input anchor 4 romfs /scene/a_info.zsi at frame 250"] + blocks(10), prefix="")
    a = app("standin-anchor", old + tail(two[0], two[1], 0.05, 4))
    expect("standin-anchor", [P, a, ga], 2, "perf: ERROR sword-route-audio missing " + OLD_LOAD)
    over = {3: {"top": (25, 5, 2, 0, 0), "draw": 610.0}, 4: {"top": (25, 0, 0, 0, 1)}}
    a = app("late-before-pause", seconds(10, over) +
            tail(screen("top", 2960, 5, 2, 35, 1), good_bottom, 0.05, 0))
    expect("late-before-pause", [P, a, g], 0,
           "perf: SLOW sword-route-audio frames 180-240 app:draw 610.0")
    over = {4: {"top": (22, 3, 0, 0, 1), "longest": 400.0, "present": 620.0},
            7: {"longest": 60.0}}
    a = app("late-in-pause", seconds(10, over) +
            tail(screen("top", 2960, 3, 0, 37, 1), good_bottom, 0.05, 0))
    expect("late-in-pause", [P, a, g], 0,
           "perf: SLOW sword-route-audio frames 240-300 app:present 620.0")
    over = {2: {"underruns": 9, "texture": 630.0, "silent": 50000}, 3: {"top": (20, 0, 0, 0, 1)}}
    a = app("sound-at-load", seconds(10, over) + tail(good_top, good_bottom, 0.30, 9))
    expect("sound-at-load", [P, a, g], 0, "perf: END sword-route-audio")
    a = app("silence-nowhere", seconds(10, {0: {"silent": 50692}}) +
            tail(good_top, good_bottom, 0.30, 0))
    expect("silence-nowhere", [P, a, g], 0,
           "perf: SLOW sword-route-audio frames 60-120 audio:silence 1056.1")
    # Round 152: the busier side, then its largest stage; the run's first second never chosen.
    # A default second: app busy 40 parse + 200 draw + 0.8 flush + 40 transfer + 60 present + 90
    # swap = 430.8 ms; guest (7 game + 0.9 compare + 0.2 copy + 0.1 slot) x 60 = 492 ms.
    late3 = screen("top", 2960, 40, 0, 0, 0)
    # busy-app: no app stage beats the guest's game (420), but the app is busier (1030.8 > 492).
    over = {5: {"top": (27, 3, 0, 0, 0), "draw": 350.0, "present": 300.0, "swap": 300.0}}
    a = app("busy-app", seconds(10, over) + tail(late3, good_bottom, 0.05, 0))
    expect("busy-app", [P, a, g], 0, "perf: SLOW sword-route-audio frames 300-360 app:draw 350.0",
           contains=("busy in that second: app 1030.8 ms, guest 492.0 ms",))
    # busy-guest: the app's draw (500) beats each guest stage (game 480), but the guest is busier
    # ((14 + 3 + 1 + 0.1) x 60 = 1086 > 730.8).
    gg = os.path.join(d, "guest-busy.log")
    write(gg, blocks(10, {i: {"game": 14.0, "dsp": 6.0, "fault": 0.0, "compare": 3.0, "copy": 1.0}
                          for i in range(10)}), prefix="")
    over = {5: {"top": (27, 3, 0, 0, 0), "draw": 500.0}}
    a = app("busy-guest", seconds(10, over) + tail(late3, good_bottom, 0.05, 0))
    expect("busy-guest", [P, a, gg], 0, "perf: SLOW sword-route-audio frames 300-360 guest:game 480.0")
    # busy-dsp-once: game 12 holds dsp 5: guest busy (12 + 0.9 + 0.2 + 0.1) x 60 = 792 < app
    # 400 + 200 + 200 + 80.8 = 880.8: app (the dsp added again would make the guest 1092).
    g5 = os.path.join(d, "guest-dsp5.log")
    write(g5, blocks(10, {i: {"game": 12.0, "dsp": 5.0, "fault": 0.0} for i in range(10)}),
          prefix="")
    over = {5: {"top": (27, 3, 0, 0, 0), "draw": 400.0, "present": 200.0, "swap": 200.0}}
    a = app("busy-dsp-once", seconds(10, over) + tail(late3, good_bottom, 0.05, 0))
    expect("busy-dsp-once", [P, a, g5], 0,
           "perf: SLOW sword-route-audio frames 300-360 app:draw 400.0")
    # busy-slot: the guest's slot copy is work: (7 + 0.9 + 0.2 + 5) x 60 = 786 > 780.8; without
    # it the app would be busier.
    gs = os.path.join(d, "guest-slot.log")
    write(gs, blocks(10, {i: {"slot": 5.0} for i in range(10)}), prefix="")
    over = {5: {"top": (27, 3, 0, 0, 0), "draw": 400.0, "present": 200.0, "swap": 100.0}}
    a = app("busy-slot", seconds(10, over) + tail(late3, good_bottom, 0.05, 0))
    expect("busy-slot", [P, a, gs], 0, "perf: SLOW sword-route-audio frames 300-360 guest:game 420.0")
    # first-second: the most late pictures in the run's first second (startup) and its draw the
    # largest: never chosen; the second with the next most late is.
    over = {0: {"top": (20, 9, 3, 0, 0), "draw": 900.0}, 4: {"top": (28, 2, 0, 0, 0), "draw": 610.0}}
    a = app("first-second", seconds(10, over) + tail(screen("top", 2960, 11, 3, 29, 0), good_bottom,
                                                      0.05, 0))
    expect("first-second", [P, a, g], 0, "perf: SLOW sword-route-audio frames 240-300 app:draw 610.0")
    a = app("one-second", seconds(1, {0: {"top": (20, 9, 3, 0, 0)}}) +
            tail(screen("top", 20, 9, 3, 0, 0), good_bottom, 0.05, 0))
    expect("one-second", [P, a, g], 2, "perf: ERROR sword-route-audio missing a second after the "
           "run's first (the first is startup)")
    expect_refused("bad-profile", ["no-such-profile", a, g])
    a = app("no-window", tail(good_top, good_bottom, 0.05, 0))
    expect("no-window", [P, a, g], 2,
           "perf: ERROR sword-route-audio missing the WINDOW lines (a run with --ei profile 1?)")
    a = app("no-audio", seconds(10) + tail(good_top, good_bottom, 0.05, 0)[:-1])
    expect("no-audio", [P, a, g], 2, "perf: ERROR sword-route-audio missing the MEASURE audio "
           "line's silence (a run without sound?)")
    # A run without sound (okarina-linux before its ALSA output): no audio line and no audio read in
    # any second, so the verdict is the pictures' and the missing sound is said once. The same log
    # with audio read in its seconds is the "no-audio" ERROR above; a log that has the audio line
    # but lacks its counts stays an ERROR too.
    def mute(ls):
        return [l.replace("audio read 205, underruns 0, silence 0", "audio read 0, underruns 0")
                for l in ls]
    a = app("no-sound", mute(seconds(10)) + tail(good_top, good_bottom, 0.05, 0)[:-1])
    expect("no-sound", [P, a, g], 0, "perf: END sword-route-audio",
           contains=("the sound is not measured",))
    rc, out, err = run([P, a, g])
    cases += 1
    if sum(1 for l in out if "the sound is not measured" in l) != 1:
        fails.append("FAIL no-sound: the missing sound is not said exactly once: " + " / ".join(out)[:300])
    a = app("no-sound-line", mute(seconds(10)) + tail(good_top, good_bottom, 0.05, 0)[:-1] +
            ["MEASURE audio over the window (352.0 s): read 0 frames, xruns 0"])
    expect("no-sound-line", [P, a, g], 2, "perf: ERROR sword-route-audio missing the MEASURE audio "
           "line's silence (a run without sound?)")
    a = app("no-pictures", seconds(10) + tail(good_top, screen("bottom", 0, 0, 0, 0, 0), 0.05, 0))
    expect("no-pictures", [P, a, g], 2, "perf: ERROR sword-route-audio missing pictures on the "
           "bottom screen's display (none counted)")

    # Round 153: the drift and the late pictures' classes.
    def expect_lines(name, args, want, before_perf=True):
        global cases
        cases += 1
        rc, out, err = run(args)
        perf = [i for i, l in enumerate(out) if l.startswith("perf:") and not l.startswith("perf: LOAD ")]
        ok = rc == 0 and perf == [len(out) - 1]
        for w in want:
            at = [i for i, l in enumerate(out) if w in l]
            if not at or (before_perf and perf and at[0] > perf[0]):
                ok = False
        if not ok:
            fails.append("FAIL %s: exit %d; want %s; stderr: %s; stdout: %s"
                         % (name, rc, want, err.strip()[:200], " / ".join(out)[:900]))

    def refreshed(n, guest, over=None):
        over = dict(over or {})
        return seconds(n, {i: dict(over.get(i, {}), refresh=(16.66667, 16.66667, guest))
                           for i in range(n)})

    a = app("drift", refreshed(10, 59.94) + tail(good_top, good_bottom, 0.05, 0))
    expect_lines("drift", [P, a, g], ["attribute: drift -1000 ppm, slip every 16.7 s, 0 slips "
                                      "predicted in the window (guest 59.9400 VBlanks a second, "
                                      "top display 60.0000 Hz, bottom 60.0000 Hz)"])
    expect("drift-verdict", [P, a, g], 0, "perf: END sword-route-audio")

    lates = [late("top", 3.0, parse=20.0, draw=14.0),                    # app
             late("top", 4.0, parse=20.0, draw=14.0, publish=30.0),      # app before guest
             late("top", 5.0, publish=30.0),                             # guest (30 > 40 - 16.7)
             late("top", 6.0, render=5.0),                               # sched
             late("top", 7.0, query=5.0),                                # query
             late("bottom", 2.0), late("bottom", 18.667),                # unknown: one slip apart
             late("bottom", 9.0, render=-1.0, main=-1.0)]                # unknown
    a = app("late-classes", refreshed(25, 59.94) + lates +
            ["LATE: 2000 lines printed, the cap: later late pictures are counted, not printed"] +
            tail(screen("top", 2980, 5, 0, 15, 0), screen("bottom", 2990, 3, 0, 7, 0), 0.05, 0))
    expect_lines("late-classes", [P, a, g], [
        "attribute: late pictures 8 (LATE lines 8, the cap reached): app 25.0 % (2), guest 12.5 % "
        "(1), sched 12.5 % (1), query 12.5 % (1), unknown 37.5 % (3)",
        "attribute: unknown 3 late pictures against 1 predicted slips"])

    # ROADMAP item 147: the app's cause on each LATE line, over the run and outside the transition
    # seconds (a load pause in second 5: seconds 4-6 are transition seconds); a line without a
    # cause is left out of both; an unknown cause word makes the line unreadable (exit 2 path).
    lates = [late("top", 1.5, cause="margin"), late("top", 2.5, cause="margin"),
             late("bottom", 3.5, cause="flip"), late("top", 4.5, cause="backlog"),
             late("top", 5.5, cause="render"), late("bottom", 8.5, cause="guest"),
             late("bottom", 9.5)]
    a = app("late-causes", refreshed(10, 60.0, {5: {"top": (28, 0, 0, 0, 1),
                                                    "bottom": (28, 0, 0, 0, 1)}}) + lates +
            tail(screen("top", 2980, 4, 0, 16, 1), screen("bottom", 2990, 3, 0, 6, 1), 0.05, 0))
    expect_lines("late-causes", [P, a, g], [
        "attribute: late pictures by the app's cause (LATE lines 6): unqueued 0.0 % (0), flip "
        "16.7 % (1), queue 0.0 % (0), margin 33.3 % (2), guest 16.7 % (1), backlog 16.7 % (1), "
        "render 16.7 % (1)",
        "attribute: late pictures by the app's cause outside transition seconds (LATE lines 4): "
        "unqueued 0.0 % (0), flip 25.0 % (1), queue 0.0 % (0), margin 50.0 % (2), guest 25.0 % "
        "(1), backlog 0.0 % (0), render 0.0 % (0)"])

    a = app("late-noslip", refreshed(10, 59.7) + [late("top", 2.0), late("top", 5.333)] +
            tail(screen("top", 2980, 2, 0, 18, 0), good_bottom, 0.05, 0))
    expect_lines("late-noslip", [P, a, g], [
        "slip every 3.3 s, 3 slips predicted in the window",
        "attribute: late pictures 7 (LATE lines 2): " + "%sunknown 100.0 %% (2)" % "app 0.0 % (0), guest 0.0 % (0), sched 0.0 % (0), query 0.0 % (0), "])

    a = app("late-old", seconds(10) + tail(screen("top", 2980, 2, 0, 18, 0), good_bottom, 0.05, 0))
    expect_lines("late-old", [P, a, g], [
        "attribute: drift missing", "attribute: late pictures 7 not attributed: no LATE lines"])

    # Falsify round 153: the drift's rates weighted by their counts, against the top display; a
    # late picture 1.5 s off the slips holding two others stays unknown; the guest's main thread's
    # run-queue wait alone is sched; one late picture left is no drift (two slips needed).
    def rwin(i, top, nt, bottom, nb, guest, nv):
        t = window(i + 1, i * 60, i * 60 + 60, refresh=(top, bottom, guest))
        return (t.replace("ms (60), bottom", "ms (%d), bottom" % nt)
                 .replace("ms (60); guest", "ms (%d); guest" % nb)
                 .replace("a second (60)", "a second (%d)" % nv))

    # guest: 120 VBlanks over 2 s and 57 over 1 s: 177 / 3 = 59.0000 (not the rates' mean, 58.5,
    # nor their count-weighted mean, 59.0339); top: 100 refreshes of 16 ms and 50 of 17.5 ms: 150 /
    # 2.475 s = 60.6061 Hz; bottom 40 Hz (not the drift's reference). The fix round moved the
    # falsifier's rates (53.3 and 57.7 Hz) into RATE_HZ, keeping what each weighting tells apart.
    a = app("drift-weights", [rwin(0, 16.0, 100, 25.0, 40, 60.0, 120),
                              rwin(1, 17.5, 50, 25.0, 40, 57.0, 57)] +
            tail(good_top, good_bottom, 0.05, 0))
    expect_lines("drift-weights", [P, a, g], [
        "attribute: drift -26500 ppm, slip every 0.6 s, 4 slips predicted in the window (guest "
        "59.0000 VBlanks a second, top display 60.6061 Hz, bottom 40.0000 Hz)"])

    # The fix round: the device run's both-screen count (~119 VBlanks a second) and a broken
    # period are no clock: not measurable, no number, no slips set against the unknowns.
    a = app("drift-implausible", refreshed(10, 119.4) + [late("top", 3.0)] +
            tail(screen("top", 2980, 1, 0, 19, 0), good_bottom, 0.05, 0))
    expect_lines("drift-implausible", [P, a, g], [
        "attribute: drift not measurable (the guest's VBlanks 119.4000 a second, outside 55-65 Hz)",
        "attribute: unknown 1 late pictures against no predicted slips"])
    a = app("drift-display", seconds(10, {i: {"refresh": (8.33333, 16.66667, 59.94)}
                                          for i in range(10)}) +
            tail(good_top, good_bottom, 0.05, 0))
    expect_lines("drift-display", [P, a, g], [
        "attribute: drift not measurable (the top display's refresh 120.0000 Hz, outside 55-65 "
        "Hz)"])

    a = app("late-window", refreshed(60, 59.94) +
            [late("top", 2.0), late("top", 18.67), late("top", 37.84), late("top", 50.0, main=5.0)] +
            tail(screen("top", 2980, 4, 0, 16, 0), good_bottom, 0.05, 0))
    expect_lines("late-window", [P, a, g], [
        "attribute: late pictures 9 (LATE lines 4): app 0.0 % (0), guest 0.0 % (0), sched 25.0 % "
        "(1), query 0.0 % (0), unknown 75.0 % (3)"])

    a = app("late-one", refreshed(60, 59.94) + [late("top", 20.0)] +
            tail(screen("top", 2980, 1, 0, 19, 0), good_bottom, 0.05, 0))
    expect_lines("late-one", [P, a, g], [
        "attribute: late pictures 6 (LATE lines 1): app 0.0 % (0), guest 0.0 % (0), sched 0.0 % "
        "(0), query 0.0 % (0), unknown 100.0 % (1)"])

    # The fix round: the falsifier's repro. Late pictures nothing explains stay unknown, whatever
    # the slips; their count is set beside the slips predicted from the WINDOW lines alone.
    a = app("late-unexplained", refreshed(100, 59.94) +
            [late("top", t) for t in (10.0, 26.0, 60.0, 95.0)] +
            tail(screen("top", 2980, 4, 0, 16, 0), good_bottom, 0.05, 0))
    expect_lines("late-unexplained", [P, a, g], [
        "attribute: drift -1000 ppm, slip every 16.7 s, 6 slips predicted in the window",
        "attribute: late pictures 9 (LATE lines 4): " + "%sunknown 100.0 %% (4)" % "app 0.0 % (0), guest 0.0 % (0), sched 0.0 % (0), query 0.0 % (0), ",
        "attribute: unknown 4 late pictures against 6 predicted slips"])
    import random
    rnd = random.Random(153)
    a = app("late-random", refreshed(120, 59.94) +
            [late("top", rnd.uniform(1.0, 119.0)) for _ in range(30)] +
            tail(screen("top", 2950, 30, 0, 20, 0), good_bottom, 0.05, 0))
    expect_lines("late-random", [P, a, g], [
        "attribute: late pictures 35 (LATE lines 30): " + "%sunknown 100.0 %% (30)" % "app 0.0 % (0), guest 0.0 % (0), sched 0.0 % (0), query 0.0 % (0), ",
        "attribute: unknown 30 late pictures against 7 predicted slips"])

    # perf-check.sh against a synthetic docs/perf.md.
    md = os.path.join(d, "perf.md")
    row = ("| 2026-11-30 | `abc1234` (a run) | M5 | the sword route; 204.20 audio frames/s, 50 "
           "underruns, 0.09 %% silence; on the display top 99.20 %% (3 late), bottom 99.30 %% (0); "
           "present 1.20, swap 1.56, draw %s ms per guest frame, wait 8.31 | `sword-route-audio` "
           "with `--ei profile 1` | 29.77 presents/s; mean 29.77 | 22.81 | 43.8 ms | app 1 kB | 50 "
           "| no |\n")
    with open(md, "w") as f:
        f.write("## Log\n\n| Date | Commit | Milestone | Scene | Setting | fps p50 | fps p95 | "
                "frame p95 | RSS | GPU | Throttled |\n")
        f.write(row % "9.99")
        f.write(row % "4.08")

    def check_run(name, silence, draw, code, last_word):
        global cases
        cases += 1
        a = app(name, seconds(3) + tail(screen("top", 9920, 50, 0, 30, 3, two=9920, intervals=10000),
                                        screen("bottom", 9930, 40, 0, 30, 3, two=9930,
                                               intervals=10000),
                                        silence, 52, stages=(8.31, draw, 1.20, 1.56), fps=29.77))
        env = dict(os.environ, PERF_MD=md)
        p = subprocess.run(["sh", CHECK, "sword-route-audio", a], capture_output=True, text=True,
                           env=env)
        out = p.stdout.splitlines()
        lastl = out[-1] if out else ""
        if p.returncode != code or not lastl.startswith("perf: CHECK sword-route-audio " + last_word):
            fails.append("FAIL %s: exit %d (want %d), last [%s], want [perf: CHECK ... %s]; %s"
                         % (name, p.returncode, code, lastl, last_word, p.stderr.strip()[:200]))
        return out

    check_run("check-same", 0.09, 4.08, 0, "same")
    check_run("check-worse", 0.19, 4.08, 1, "worse: silence")
    check_run("check-better", 0.09, 3.08, 0, "better: draw")
    out = check_run("check-last", 0.09, 4.08, 0, "same")
    if not any("draw same" in l or "same draw" in l for l in out):
        fails.append("FAIL check-last: the draw was not compared with the last row's 4.08: %s"
                     % " / ".join(out)[:400])

    # Round 156: the owner's scenes are profiles of docs/perf.md like the others: attribution accepts
    # them (the tool reads the names from that file's Profiles table), perf-check compares against
    # the last Log row whose Setting starts with the scene's name, and a fourth scene is refused.
    for sc in ("p5-scene1", "p5-scene2", "p5-scene3"):
        a = app("end-" + sc, seconds(10, {3: {"underruns": 2}, 4: {"top": (28, 0, 0, 0, 1)}}) +
                tail(good_top, good_bottom, 0.05, 2))
        expect("end-" + sc, [sc, a, g], 0, "perf: END " + sc)
        md_sc = os.path.join(d, "perf-" + sc + ".md")
        with open(md_sc, "w") as f:
            f.write("## Log\n\n| Date | Commit | Milestone | Scene | Setting | fps p50 | fps p95 | "
                    "frame p95 | RSS | GPU | Throttled |\n")
            f.write((row % "4.08").replace("`sword-route-audio`", "`" + sc + "`"))
        cases += 1
        a = app("check-" + sc, seconds(3) + tail(screen("top", 9920, 50, 0, 30, 3, two=9920, intervals=10000),
                                                  screen("bottom", 9930, 40, 0, 30, 3, two=9930,
                                                         intervals=10000),
                                                  0.09, 52, stages=(8.31, 4.08, 1.20, 1.56), fps=29.77))
        p = subprocess.run(["sh", CHECK, sc, a], capture_output=True, text=True,
                           env=dict(os.environ, PERF_MD=md_sc))
        lastl = p.stdout.splitlines()[-1] if p.stdout else ""
        if p.returncode != 0 or not lastl.startswith("perf: CHECK " + sc + " same"):
            fails.append("FAIL check-%s: exit %d, last [%s]; %s" % (sc, p.returncode, lastl, p.stderr.strip()[:200]))
    expect_refused("scene4-refused", ["p5-scene4", a, g])

    # Round 160 (ROADMAP item 117, D36, D37): the LOAD line and D36's transition seconds.
    # load-line: guest = the blocks' busy ms a VBlank (game 7 + compare 0.9 + copy 0.2 + slot 0.1),
    # app = the WINDOW's stages but the wait (parse 40 + draw 200 + flush 0.8 + transfer 40 +
    # present 60 + swap 90 = 430.8 ms) over 30 pictures. Seconds 1, 3 and 5 hold a pause (counted
    # at the picture that ends it) and carry a much higher cost in both sources: left out, the
    # median is the ordinary seconds'; taken in, it would be the mean of both groups'. Seconds 7-9
    # lie outside the transition seconds, so D40's share has pictures to judge.
    pause = {"top": (20, 0, 0, 0, 1), "draw": 2000.0}
    over = {i: dict(pause) for i in (1, 3, 5)}
    odd = os.path.join(d, "load-guest.log")
    write(odd, [guest_block(60 * i, 60 * i + 59, game=40.0 if i % 2 else 7.0) for i in range(10)],
          prefix="")
    a = app("load-line", seconds(10, over) + tail(good_top, good_bottom, 0.05, 0))
    expect("load-line", [P, a, odd], 0, "perf: END sword-route-audio",
           contains=("perf: LOAD sword-route-audio guest 8.2 app 14.4",))
    # load-slow: the LOAD line also precedes SLOW, and the cost follows the guest log.
    gh = os.path.join(d, "load-guest-heavy.log")
    write(gh, blocks(10, {i: {"game": 11.0} for i in range(10)}), prefix="")
    a = app("load-slow", seconds(10, {6: {"top": (27, 3, 0, 0, 0)}}) +
            tail(screen("top", 2960, 40, 0, 0, 0), good_bottom, 0.05, 0))
    expect("load-slow", [P, a, gh], 0, "perf: SLOW sword-route-audio frames 360-420 guest:game 660.0",
           contains=("perf: LOAD sword-route-audio guest 12.2 app 14.4",))
    # load-missing: no guest log; blocks that cover no ordinary second: ERROR, no LOAD line.
    for name, gl in (("load-no-guest", None), ("load-no-overlap", os.path.join(d, "far.log"))):
        if gl:
            write(gl, [guest_block(9001, 9100)], prefix="")
        a = app(name, seconds(10) + tail(good_top, good_bottom, 0.05, 0))
        expect(name, [P, a] + ([gl] if gl else []), 2,
               "perf: ERROR sword-route-audio missing the base load's guest.log's MEASURE blocks "
               "(item 117)")
    # The worse screen's pictures give the app's count: top shows none, bottom 30 a second.
    a = app("load-bottom-pictures", seconds(10, {i: {"top": (0, 0, 0, 0, 0)} for i in range(1, 9)})
            + tail(good_top, good_bottom, 0.05, 0))
    rc, out, err = run([P, a, g])
    cases += 1
    if "perf: LOAD sword-route-audio guest 8.2 app 14.4" not in out:
        fails.append("FAIL load-bottom-pictures: %s" % " / ".join(out)[:400])

    # D36: a 2+ late picture in a transition second (one that counts a load pause or shows no new
    # picture, the second before it, the second after it) does not fail the scene.
    t2 = tail(screen("top", 2975, 10, 2, 5, 3), good_bottom, 0.05, 0)
    late2 = {"top": (28, 2, 2, 0, 0)}
    for name, extra in (("d36-before-pause", {3: late2, 4: {"top": (28, 0, 0, 0, 1)}}),
                        ("d36-after-pause", {5: late2, 4: {"top": (28, 0, 0, 0, 1)}}),
                        ("d36-in-pause", {4: {"top": (26, 2, 2, 0, 1)}}),
                        ("d36-no-picture", {3: late2, 4: {"top": (0, 0, 0, 0, 0),
                                                           "bottom": (0, 0, 0, 0, 0)}})):
        a = app(name, seconds(10, extra) + t2)
        expect(name, [P, a, g], 0, "perf: END sword-route-audio",
               contains=("2+ late outside transition seconds 0, inside them 2 (D36)",))
    # One second further out it fails, and names that second.
    a = app("d36-two-out", seconds(10, {2: late2, 4: {"top": (28, 0, 0, 0, 1)}}) + t2)
    expect("d36-two-out", [P, a, g], 0, "perf: SLOW sword-route-audio frames 120-180 guest:game 420.0",
           contains=("2+ late outside transition seconds 2, inside them 0",))
    a = app("d36-two-out-after", seconds(10, {6: late2, 4: {"top": (28, 0, 0, 0, 1)}}) + t2)
    expect("d36-two-out-after", [P, a, g], 0,
           "perf: SLOW sword-route-audio frames 360-420 guest:game 420.0")
    # The second named is never a transition second: second 3 (before a pause) has the most late
    # pictures, the 2+ late picture outside lies in second 8 with fewer.
    over = {3: {"top": (26, 4, 4, 0, 0), "draw": 900.0}, 4: {"top": (28, 0, 0, 0, 1)},
            8: {"top": (29, 1, 1, 0, 0), "draw": 300.0}}
    a = app("d36-not-named", seconds(10, over) +
            tail(screen("top", 2975, 10, 5, 5, 3), good_bottom, 0.05, 0))
    expect("d36-not-named", [P, a, g], 0, "perf: SLOW sword-route-audio frames 480-540 app:draw 300.0")

    # D40: the 99 % share is judged outside the transition seconds. The run's totals (top 2950 on
    # time, 30 late, 10 early: 98.66 %) fail D31's whole-run share; every late or early picture
    # lies in seconds 3-5 around the pause in second 4, so outside them the share is 100 %.
    t40 = tail(screen("top", 2950, 30, 0, 10, 3), good_bottom, 0.05, 0)
    a = app("d40-share-in-transitions",
            seconds(10, {3: {"top": (15, 10, 0, 5, 0)}, 4: {"top": (10, 10, 0, 5, 1)},
                         5: {"top": (20, 10, 0, 0, 0)}}) + t40)
    expect("d40-share-in-transitions", [P, a, g], 0, "perf: END sword-route-audio",
           contains=("attribute: top on time 98.66 %",
                     "attribute: top on time outside transition seconds 100.00 % (2905 of 2905; "
                     "late or early 0; transition seconds 3 of 10, their late or early 40) (D40)"))
    # The same totals with 30 of the 40 outside: 2872 of 2902 (98.97 %) fails, and the second
    # named is one outside the transition seconds (second 3 ties on late pictures and comes first).
    a = app("d40-share-outside",
            seconds(10, {3: {"top": (20, 10, 0, 0, 0)}, 4: {"top": (28, 0, 0, 0, 1)},
                         7: {"top": (20, 10, 0, 0, 0)}, 8: {"top": (20, 10, 0, 10, 0)}}) + t40)
    expect("d40-share-outside", [P, a, g], 0,
           "perf: SLOW sword-route-audio frames 420-480 guest:game 420.0",
           contains=("outside transition seconds 98.97 % (2872 of 2902; late or early 30;",))
    # D41: an underrun in the second right after a load pause (D36's transition second, outside
    # D35's window) no longer fails the run; one a second further out still does, and is named.
    pz4 = {"top": (28, 0, 0, 0, 1)}
    a = app("d41-underrun-after-pause", seconds(10, {4: pz4, 5: {"underruns": 1}}) +
            tail(good_top, good_bottom, 0.05, 1))
    expect("d41-underrun-after-pause", [P, a, g], 0, "perf: END sword-route-audio",
           contains=("seconds with underruns outside transition seconds 0",))
    a = app("d41-underrun-two-after", seconds(10, {4: pz4, 6: {"underruns": 1}}) +
            tail(good_top, good_bottom, 0.05, 1))
    expect("d41-underrun-two-after", [P, a, g], 0,
           "perf: SLOW sword-route-audio frames 360-420 guest:game 420.0",
           contains=("seconds with underruns outside transition seconds 1",))
    # Every second a transition second (pauses in seconds 1, 4, 7 and 9; seconds 2 and 5 hold
    # none and so stay rankable): no share to judge, never a pass, never a SLOW.
    pz = {"top": (28, 0, 0, 0, 1)}
    a = app("d40-none-outside", seconds(10, {1: pz, 4: pz, 7: pz, 9: pz}) +
            tail(good_top, good_bottom, 0.05, 0))
    expect("d40-none-outside", [P, a, g], 2, "perf: ERROR sword-route-audio missing pictures on "
           "the top screen's display outside transition seconds (D40)")

    for f in fails:
        print(f)
    if fails:
        return 1
    if skipped:
        print("skip perf-profiles: no docs/perf.md in this checkout, the refused-name cases %s not run"
              % ", ".join(skipped))
    print("PERF TOOLS CHECK: PASS %d cases" % cases)
    return 0


if __name__ == "__main__":
    sys.exit(main())
