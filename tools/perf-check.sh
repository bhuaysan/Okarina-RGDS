#!/bin/sh
# Round 151 (ROADMAP item 106): one measured run against the last row of its profile in docs/perf.md.
#
# Usage: sh tools/perf-check.sh <profile> <log>
#   <log>: the app's logcat of a run with --ei profile 1 (the MEASURE lines), as for
#   tools/perf-attribute.py. PERF_MD=<file> reads the rows from another file (the tests' own).
#
# Compares, number by number, the run with the Scene and fps cells of the last row whose Setting
# starts with `<profile>`: the audio frames a second, the underruns, the silence (%), each
# screen's share on the display (the on-time share when the row says "on time", else the share
# of 2-refresh intervals, the stand-in the rows before round 151 give), present, swap, draw and
# wait in ms per guest frame, and the mean fps. A difference larger than the number's tolerance
# is worse or better (wait, the app idle for the guest, is only "changed"). The last line on
# stdout, nothing after it:
#   perf: CHECK <profile> same | better: <numbers> | worse: <numbers>
# Exit 0 for same or better, 1 for worse, 2 when it cannot compare (no row, a log it cannot read).
#
# The tolerances are the round-150 baseline's spread (build/perf/round-150, docs/perf.md rows of
# fa765e0): per number the largest max - min over the three runs of a scene, of the sword route,
# the village walk and the title (3 runs each), rounded up:
#   rate 0.08 (sword 204.12-204.20)        underruns 32 (sword 101-133)
#   silence 0.04 (sword 0.17-0.21 %)       top 0.16 (village 98.56-98.71 %)
#   bottom 0.13 (village 98.79-98.92 %)    present 0.09 (village 1.185-1.274 ms)
#   swap 0.05 (title 1.563-1.612 ms)       draw 0.18 (village 4.187-4.364 ms)
#   wait 0.28 (village 7.828-8.101 ms)     mean_fps 0.03 (sword 29.70-29.73)
# ASSUMPTION: the on-time share of round 151 spreads no wider between runs than the 2-refresh
# share did; flips if three runs of one scene at one commit differ by more than 0.16 points.
set -eu
[ $# -eq 2 ] || { echo "usage: sh tools/perf-check.sh <profile> <log>" >&2; exit 2; }
here=$(dirname "$0")
exec python3 "$here/perf-attribute.py" --check "$1" "$2" --row "${PERF_MD:-$here/../docs/perf.md}" \
  --tol rate=0.08 --tol underruns=32 --tol silence=0.04 --tol top=0.16 --tol bottom=0.13 \
  --tol present=0.09 --tol swap=0.05 --tol draw=0.18 --tol wait=0.28 --tol mean_fps=0.03
