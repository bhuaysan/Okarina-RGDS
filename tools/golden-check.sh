#!/bin/sh
# The accepted frames as a regression check (ROADMAP D14). Local only, never in tests/run.sh:
# it needs the owner's ROM and the accepted images, which are frames of the game and stay out
# of git (build/golden/title-host/).
#
# Usage: sh tools/golden-check.sh [--make] [golden-dir] [capture-dir]
#   golden-dir   holding top-<n>.png, bottom-<n>.png and renderer.txt (one line: the GL_RENDERER
#                string of the renderer that made them). Default: <main checkout>/build/golden/
#                title-host, where the main checkout is the parent of git's common dir, so a
#                worktree finds the one set (the images are never in git). Pass a path to use
#                another set.
#   --make       write a new set into golden-dir (which must hold none yet) from this host's
#                renderer instead of comparing: top-<n>.png, bottom-<n>.png, renderer.txt. The
#                owner accepts it by looking (D14); an existing set is never rewritten.
#   capture-dir  an existing --capture recording to reuse; without it the real program is
#                recorded afresh (1001 frames, a few minutes) into a temporary directory
# Needs: build/guest/guest (sh tools/build-guest.sh), build/pica-replay (cmake --build build),
#        build/import/code.elf (all relative to this checkout, a worktree's own build/).
#        Environment: ROM overrides the ROM argument, TOL the tolerance, PICA_REPLAY the replay
#        tool.
#
# A set holds the pixels of one renderer (radeonsi and llvmpipe differ, review 179). The renderer
# is the one the replay picks on this host; LIBGL_ALWAYS_SOFTWARE=1 selects llvmpipe. The check
# refuses to compare across renderers, before the long guest run, and says how to make a set.
#
# Frames 120, 250, 600 of the replay, both screens, against the goldens, per channel at TOL
# (default 0: a fresh replay on the same renderer matched them exactly, max difference 0).
# Prints one last line:
#   golden: PASS <n> images, max difference <d> (tolerance <t>)
#   golden: FAIL frame <f> <top|bottom>: <p> pixels over tolerance <t>, max difference <d>
#   golden: MADE <n> images and renderer.txt in <dir> on "<renderer>"     (--make; exit 0)
#   golden: ERROR <what>            (the check could not run, or the renderers differ; exit 2)
# Exit 0 pass, 1 differs, 2 could not run.
set -eu
cd "$(dirname "$0")/.."
MAKE=0
if [ "${1:-}" = "--make" ]; then MAKE=1; shift; fi
err() { echo "golden: ERROR $*"; exit 2; }
COMMON=$(git rev-parse --git-common-dir) || err "not a git checkout; pass the golden directory"
MAIN=$(cd "$COMMON/.." && pwd)
GOLD=${1:-$MAIN/build/golden/title-host}
CAP=${2:-}
TOL=${TOL:-0}
PR=${PICA_REPLAY:-build/pica-replay}
FRAMES="120 250 600"
ROM=${ROM:-"/home/ben/Projects/3DS Port OoT/Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci:0x2fd800:0x1c00c3f0"}

for f in "$PR" build/guest/guest build/import/code.elf; do
  [ -e "$f" ] || err "missing $f"
done

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# The renderer this host's replay uses, from a 1x1 clear (cheap, before the guest run).
rc=0
"$PR" clear "$WORK/probe.png" 1 1 000000FF 000000FF >"$WORK/probe.log" 2>&1 || rc=$?
[ "$rc" -eq 0 ] || err "the renderer probe ended with exit $rc: $(tail -n 1 "$WORK/probe.log")"
HOSTR=$(sed -n 's/^pica-replay: GL_RENDERER //p' "$WORK/probe.log" | head -n 1)
[ -n "$HOSTR" ] || err "the replay did not name its GL renderer"

if [ "$MAKE" -eq 1 ]; then
  for f in $FRAMES; do
    for s in top bottom; do
      [ ! -e "$GOLD/$s-$f.png" ] || err "$GOLD/$s-$f.png exists; --make never rewrites a set"
    done
  done
  [ ! -e "$GOLD/renderer.txt" ] || err "$GOLD/renderer.txt exists; --make never rewrites a set"
else
  for f in $FRAMES; do
    for s in top bottom; do [ -e "$GOLD/$s-$f.png" ] || err "missing golden $GOLD/$s-$f.png"; done
  done
  [ -e "$GOLD/renderer.txt" ] || err "$GOLD/renderer.txt is missing: the set does not name the renderer that made it (write its GL_RENDERER string there, one line)"
  SETR=$(head -n 1 "$GOLD/renderer.txt")
  if [ "$SETR" != "$HOSTR" ]; then
    echo "golden: renderer mismatch: the set $GOLD was made on \"$SETR\", this host renders on \"$HOSTR\"; a set holds one renderer's pixels"
    echo "golden: to make a set for this renderer: sh tools/golden-check.sh --make <new-dir>, let the owner accept it (D14), then pass <new-dir>. LIBGL_ALWAYS_SOFTWARE=1 selects llvmpipe"
    err "refusing to compare across renderers"
  fi
fi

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
  if [ "$MAKE" -eq 1 ]; then
    mkdir -p "$GOLD"
    cp "$WORK/top-$f.png" "$GOLD/top-$f.png"
    cp "$WORK/bottom-$f.png" "$GOLD/bottom-$f.png"
    continue
  fi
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
if [ "$MAKE" -eq 1 ]; then
  printf '%s\n' "$HOSTR" >"$GOLD/renderer.txt"
  echo "golden: MADE 6 images and renderer.txt in $GOLD on \"$HOSTR\" (not accepted until the owner looks, D14)"
  exit 0
fi
echo "golden: PASS 6 images, max difference $max (tolerance $TOL)"
