#!/bin/sh
# The picture work source (ROADMAP item 81; D19, D20): our frames of a route against the
# reference screenshots of the same moments. Local: the references are frames of the game
# (build/reference/, never in git), and rendering ours needs the owner's ROM.
#
# Usage: sh tools/route-compare.sh <route> [capture-dir]
#   route        a name: its checkpoint list is docs/input/<route>.checkpoints (one line per
#                checkpoint: name, our frame, screen, reference path under build/reference/,
#                tolerance; the format and the metric are in tools/route-compare.py). The
#                route's input script, when it has one, is docs/input/<route>.input.
#   capture-dir  an existing --capture recording of the route to reuse; without it the real
#                program is run with the route's input script (a fresh save dir) up to the last
#                checkpoint's frame and recorded, then every checkpoint's frame is replayed.
# Environment: ROM (as tools/golden-check.sh), REF (the reference root; default <main
#   checkout>/build/reference), CHECKPOINTS (another list), OURS (a directory already holding
#   <top|bottom>-<frame>.png: nothing is run or replayed; tests use it with synthetic images),
#   BUILD (the build directory holding guest/guest, import/code.elf and pica-replay; default
#   build), PICA_REPLAY (default $BUILD/pica-replay),
#   SAVE (round 149: a save directory to start the route from, e.g. one the game wrote when a
#   scene's save was made). Its contents are copied into the run's fresh save dir, which the
#   guest gets as --save-dir; the copy is made anew for every run and SAVE itself is only read,
#   never written. SAVE needs a run of the real program: with OURS or a capture-dir it is an
#   ERROR, as is a SAVE that is not a directory.
# Prints one line per checkpoint and, last, exactly one of:
#   picture: END                                          every checkpoint within its tolerance
#   picture: DIFF <route> <checkpoint> max <n> at <x,y>   the one furthest over its tolerance
#   picture: ERROR <what>                                 it could not compare (exit 2)
# Exit 0 END, 1 DIFF, 2 ERROR. That last line is picture mode's work source (the skill, §1).
set -eu
# SAVE may be relative to the caller's directory: made absolute before the cd below
case ${SAVE:-} in ''|/*) ;; *) SAVE=$PWD/$SAVE ;; esac
cd "$(dirname "$0")/.."
err() { echo "picture: ERROR $*"; exit 2; }
ROUTE=${1:-}
[ -n "$ROUTE" ] || err "usage: sh tools/route-compare.sh <route> [capture-dir]"
CAP=${2:-}
CPS=${CHECKPOINTS:-docs/input/$ROUTE.checkpoints}
[ -e "$CPS" ] || err "no checkpoint list $CPS"
COMMON=$(git rev-parse --git-common-dir) || err "not a git checkout"
MAIN=$(cd "$COMMON/.." && pwd)
REF=${REF:-$MAIN/build/reference}
BUILD=${BUILD:-build}
PR=${PICA_REPLAY:-$BUILD/pica-replay}
SAVE=${SAVE:-}
if [ -n "$SAVE" ]; then
  [ -d "$SAVE" ] || err "SAVE $SAVE is not a directory"
  [ -z "${OURS:-}" ] || err "SAVE needs a run of the real program, but OURS runs nothing"
  [ -z "$CAP" ] || err "SAVE needs a run of the real program, but a capture-dir is reused"
fi
ROM=${ROM:-"/home/ben/Projects/3DS Port OoT/Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci:0x2fd800:0x1c00c3f0"}
ROM=$(sh tools/rom-range.sh "$ROM") || exit 2   # a plain file gets its range from romtool (item 145)

# the work dir (capture, frames, save copy) lives under $BUILD, not /tmp: a long route's capture
# could fill the shared /tmp quota (findings, round 149 upkeep)
mkdir -p "$BUILD" || err "could not create $BUILD"
WORK=$(mktemp -d "$BUILD/route-compare.XXXXXX") || err "could not create a work dir in $BUILD"
trap 'rm -rf "$WORK"' EXIT

if [ -n "${OURS:-}" ]; then
  FR=$OURS
else
  FR=$WORK/frames
  mkdir -p "$FR"
  # the frames to render: the distinct <our frame> column
  FRAMES=$(sed 's/#.*//' "$CPS" | awk 'NF { print $2 }' | sort -n -u)
  [ -n "$FRAMES" ] || err "$CPS lists no checkpoint"
  LAST=$(echo "$FRAMES" | tail -n 1)
  IMAGE=${IMAGE:-$BUILD/import/code.elf}   # another region's code.elf (item 145)
  for f in "$PR" "$BUILD/guest/guest" "$IMAGE"; do [ -e "$f" ] || err "missing $f"; done
  if [ -z "$CAP" ]; then
    CAP=$WORK/capture
    INPUT=
    [ ! -e "docs/input/$ROUTE.input" ] || INPUT="--input-script docs/input/$ROUTE.input"
    mkdir "$WORK/save"
    # the seed is copied (modes, times and links kept), so the run never writes SAVE itself
    [ -z "$SAVE" ] || cp -pR "$SAVE/." "$WORK/save/" || err "could not copy SAVE $SAVE"
    rc=0
    # shellcheck disable=SC2086
    sh tools/run-guest.sh "$IMAGE" 3000 "$BUILD/guest/guest" --romfs "$ROM" \
      --save-dir "$WORK/save" --frames $((LAST + 1)) $INPUT --capture "$CAP" >"$WORK/guest.log" 2>&1 || rc=$?
    [ "$rc" -eq 4 ] || { tail -n 3 "$WORK/guest.log"; err "the guest ended with exit $rc, not END after $((LAST + 1)) frames (4)"; }
  fi
  for f in $FRAMES; do
    rc=0
    "$PR" replay "$CAP" "$f" "$FR/top-$f.png" "$FR/bottom-$f.png" >"$WORK/replay-$f.log" 2>&1 || rc=$?
    [ "$rc" -eq 0 ] || { tail -n 2 "$WORK/replay-$f.log"; err "the replay for frame $f ended with exit $rc"; }
  done
fi
rc=0
python3 tools/route-compare.py "$ROUTE" "$CPS" "$FR" "$REF" || rc=$?
exit "$rc"
