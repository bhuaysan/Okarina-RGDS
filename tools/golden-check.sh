#!/bin/sh
# The accepted frames as a regression check (ROADMAP D14). Local only, never in tests/run.sh:
# it needs the owner's ROM and the accepted images, which are frames of the game and stay out
# of git (build/golden/title-host/).
#
# Usage: sh tools/golden-check.sh [golden-dir] [capture-dir]
#   golden-dir   default build/golden/title-host, holding top-<n>.png and bottom-<n>.png
#   capture-dir  an existing --capture recording to reuse; without it the real program is
#                recorded afresh (1001 frames, a few minutes) into a temporary directory
# Needs: build/guest/guest (sh tools/build-guest.sh), build/pica-replay (cmake --build build),
#        build/import/code.elf. Environment: ROM overrides the ROM argument, TOL the tolerance,
#        PICA_REPLAY the replay tool.
#
# Frames 120, 250, 600 of the replay, both screens, against the goldens, per channel at TOL
# (default 0: the goldens came from this host's Mesa, and a fresh replay matched them exactly,
# max difference 0). Prints one last line:
#   golden: PASS <n> images, max difference <d> (tolerance <t>)
#   golden: FAIL frame <f> <top|bottom>: <p> pixels over tolerance <t>, max difference <d>
#   golden: ERROR <what>            (the check could not run; exit 2)
# Exit 0 pass, 1 differs, 2 could not run.
set -eu
cd "$(dirname "$0")/.."
GOLD=${1:-build/golden/title-host}
CAP=${2:-}
TOL=${TOL:-0}
PR=${PICA_REPLAY:-build/pica-replay}
FRAMES="120 250 600"
ROM=${ROM:-"/home/ben/Projects/3DS Port OoT/Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci:0x2fd800:0x1c00c3f0"}
err() { echo "golden: ERROR $*"; exit 2; }

for f in "$PR" build/guest/guest build/import/code.elf; do
  [ -e "$f" ] || err "missing $f"
done
for f in $FRAMES; do
  for s in top bottom; do [ -e "$GOLD/$s-$f.png" ] || err "missing golden $GOLD/$s-$f.png"; done
done

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
if [ -z "$CAP" ]; then
  CAP=$WORK/capture
  rc=0
  sh tools/run-guest.sh build/import/code.elf 900 build/guest/guest --romfs "$ROM" \
    --save-dir "$WORK/save" --frames 1001 --capture "$CAP" >"$WORK/guest.log" 2>&1 || rc=$?
  [ "$rc" -eq 4 ] || { tail -n 3 "$WORK/guest.log"; err "the guest ended with exit $rc, not END after 1001 frames (4)"; }
fi

max=0
for f in $FRAMES; do
  rc=0
  "$PR" replay "$CAP" "$f" "$WORK/top-$f.png" "$WORK/bottom-$f.png" >"$WORK/replay-$f.log" 2>&1 || rc=$?
  [ "$rc" -eq 0 ] || { tail -n 2 "$WORK/replay-$f.log"; err "the replay for frame $f ended with exit $rc"; }
  for s in top bottom; do
    rc=0
    "$PR" compare "$WORK/$s-$f.png" "$GOLD/$s-$f.png" "$TOL" >"$WORK/cmp.log" 2>&1 || rc=$?
    if [ "$rc" -eq 0 ]; then
      d=$(sed -n 's/^pica-replay: SAME max difference \([0-9]*\) .*/\1/p' "$WORK/cmp.log")
      if [ "${d:-0}" -gt "$max" ]; then max=$d; fi
    elif [ "$rc" -eq 1 ]; then
      n=$(sed -n 's/^pica-replay: DIFFER pixels \([0-9]*\) max difference \([0-9]*\) .*/\1 \2/p' "$WORK/cmp.log")
      if [ -n "$n" ]; then
        echo "golden: FAIL frame $f $s: ${n% *} pixels over tolerance $TOL, max difference ${n#* }"
      else
        echo "golden: FAIL frame $f $s: $(sed -n 's/^pica-replay: DIFFER //p' "$WORK/cmp.log" | head -n 1)"
      fi
      exit 1
    else
      err "compare frame $f $s: $(head -n 1 "$WORK/cmp.log")"
    fi
  done
done
echo "golden: PASS 6 images, max difference $max (tolerance $TOL)"
