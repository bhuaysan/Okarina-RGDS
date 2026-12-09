#!/bin/sh
# The accepted frames as a regression check (ROADMAP D14). Local only, never in tests/run.sh:
# it needs the owner's ROM and the accepted images, which are frames of the game and stay out
# of git (build/golden/title-host/). The full gate's ROM stage runs it (tests/rom/run.sh).
#
# Usage: sh tools/golden-check.sh [--make] [golden-dir] [capture-dir]
#        sh tools/golden-check.sh --device <frames-dir> [set-dir]   (the device set, below)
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
# Needs: $BUILD/guest/guest (cmake --build builds it), $BUILD/pica-replay and
#        $BUILD/import/code.elf. BUILD (default build, relative to this checkout) names the
#        build directory, so a scratch build is checked with its own guest and ELF.
#        Environment: ROM overrides the ROM argument, TOL the tolerance, PICA_REPLAY the replay
#        tool (default $BUILD/pica-replay). Temporary files (a 1001-frame capture is large) go
#        under $BUILD/, not /tmp, which is a small tmpfs on the dev host (review 198).
#
# A set holds the pixels of one renderer (radeonsi and llvmpipe differ, review 179). The renderer
# is the one the replay picks on this host; LIBGL_ALWAYS_SOFTWARE=1 selects llvmpipe. The check
# refuses to compare across renderers, before the long guest run, and says how to make a set.
#
# Frames 120, 250, 600 of the replay, both screens, against the goldens, per channel at TOL
# (default 0: a fresh replay on the same renderer matched them exactly, max difference 0).
# Since round 154 (ROADMAP D33: the clock raises every VBlank it passes) the boot's loads last 16
# frames more: golden <n> is compared with our frame <n> + SHIFT (default 16; the set's names keep
# the frames they were made at). 136 and 266 equal the old 120 and 250 (max difference 0).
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
BUILD=${BUILD:-build}
# Scratch space inside the build directory: /tmp may lack room for the capture.
mkdir -p "$BUILD" 2>/dev/null || err "cannot create $BUILD"
COMMON=$(git rev-parse --git-common-dir 2>/dev/null) || err "not a git checkout (the golden set is found through git's common directory)"
MAIN=$(cd "$COMMON/.." && pwd)

# --device <frames-dir> [set-dir]: the device-set mode (round 106). The RG DS's frames in
# frames-dir (<f>-top-device.png, <f>-bottom-device.png, cropped from the device's screenshots as a
# device round writes them; f = 136 266 616, the frames they were TAKEN at, since D33, round 156;
# a set from before D33 held 120 250 600 and is refused, below) against a device set (default the
# accepted <main>/build/golden/title-device-d33/, ROADMAP D35; the pre-D33 title-device/ is kept), per channel at TOL. No guest run and no renderer
# probe: both sides are the device's pixels. When frames-dir holds a renderer.txt it must equal
# the set's. Since D33 the set must say it was taken at the shifted frames (frames.txt, "shift 16"),
# and its files and the frames-dir's are named by those frames (136, 266, 616); an older set is refused with one ERROR line. Same last lines and exits as above.
if [ "${1:-}" = "--device" ]; then
  [ "$MAKE" -eq 0 ] || err "--make and --device do not go together"
  DEV=${2:-}
  [ -n "$DEV" ] && [ -d "$DEV" ] || err "--device needs the directory of the device's frames"
  SET=${3:-$MAIN/build/golden/title-device-d33}
  # The device set was taken at frames 120/250/600 before D33 (round 154); since then the same
  # moments of the boot are 136/266/616. Until the set is re-taken on the device, comparing is
  # comparing wrong frames: refuse (a set whose frames.txt says 'shift 16' is current).
  [ "$(sed -n 's/^shift //p' "$SET/frames.txt" 2>/dev/null | head -n 1)" = "16" ] ||
    err "the device set $SET holds the pre-D33 frames 120/250/600 (now 136/266/616): re-take it on the device and write 'shift 16' to $SET/frames.txt; not compared"
  PR=${PICA_REPLAY:-$BUILD/pica-replay}
  [ -e "$PR" ] || err "missing $PR"
  [ -e "$SET/renderer.txt" ] || err "$SET/renderer.txt is missing: the set does not name the renderer that made it"
  if [ -e "$DEV/renderer.txt" ] && [ "$(head -n 1 "$DEV/renderer.txt")" != "$(head -n 1 "$SET/renderer.txt")" ]; then
    err "refusing to compare across renderers ($DEV/renderer.txt differs from $SET/renderer.txt)"
  fi
  TOL=${TOL:-0}
  max=0
  WORK=$(mktemp -d "$BUILD/golden-check.XXXXXX") || err "cannot make a temporary directory in $BUILD"
  trap 'rm -rf "$WORK"' EXIT
  for f in 136 266 616; do
    for s in top bottom; do
      a=$DEV/$f-$s-device.png; b=$SET/$f-$s-device.png
      for g in "$a" "$b"; do [ -e "$g" ] || err "missing $g"; done
      # The device's crops are RGB, which pica-replay's reader refuses; app/screen-check.py reads
      # RGB and RGBA. At 0,0 in both directions, so each image must fit the other: equal sizes.
      rc=0
      python3 app/screen-check.py "$a" "$b" 0 0 "$TOL" >"$WORK/cmp.log" 2>&1 &&
        python3 app/screen-check.py "$b" "$a" 0 0 "$TOL" >>"$WORK/cmp.log" 2>&1 || rc=$?
      line=$(grep -m 1 '^SCREEN CHECK: FAIL' "$WORK/cmp.log" || true)
      if [ "$rc" -eq 0 ]; then
        d=$(sed -n 's/^SCREEN CHECK: PASS max \([0-9]*\),.*/\1/p' "$WORK/cmp.log" | head -n 1)
        [ -n "$d" ] || err "compare frame $f $s (device): no verdict from app/screen-check.py"
        if [ "$d" -gt "$max" ]; then max=$d; fi
      elif [ -n "$line" ]; then
        echo "golden: FAIL frame $f $s (device): ${line#SCREEN CHECK: FAIL }"
        exit 1
      else
        err "compare frame $f $s (device): $(head -n 1 "$WORK/cmp.log")"
      fi
    done
  done
  echo "golden: PASS 6 device images, max difference $max (tolerance $TOL)"
  exit 0
fi
GOLD=${1:-$MAIN/build/golden/title-host}
CAP=${2:-}
TOL=${TOL:-0}
PR=${PICA_REPLAY:-$BUILD/pica-replay}
FRAMES="120 250 600"
SHIFT=${SHIFT:-16}
ROM=${ROM:-"/home/ben/Projects/3DS Port OoT/Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci:0x2fd800:0x1c00c3f0"}
ROM=$(sh tools/rom-range.sh "$ROM") || exit 2   # a plain file gets its range from romtool (item 145)

GUEST=$BUILD/guest/guest
ELF=${IMAGE:-$BUILD/import/code.elf}   # IMAGE: another region's code.elf (item 145)
for f in "$PR" "$GUEST" "$ELF"; do
  [ -e "$f" ] || err "missing $f"
done

WORK=$(mktemp -d "$BUILD/golden-check.XXXXXX") || err "cannot make a temporary directory in $BUILD"
trap 'rm -rf "$WORK"' EXIT

# The renderer this host's replay uses, from a 1x1 clear (cheap, before the guest run). This is
# its own process, so its GL context is its own: each replay below is a process of its own too,
# and no context is shared between the probe and a replay (tests/tools/run.sh checks the pids).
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
  # Mesa's GL_RENDERER ends with the kernel release ("..., DRM 3.64, 7.3.3-200.fc44.x86_64)"); a
  # kernel update alone is not another renderer (round 157: 7.3.3 -> 7.3.6, the set still matched at
  # max 0), so the release is left out of the comparison. The pixels still decide, at TOL.
  # ASSUMPTION: Mesa's own version does not show in GL_RENDERER; a Mesa update keeps the string, so
  # only the pixel comparison catches it; flips if a Mesa update changes a golden without a FAIL.
  norm_r() { printf '%s\n' "$1" | sed 's/, [0-9][0-9]*\.[0-9][0-9]*\.[0-9][^,)]*)$/)/'; }
  if [ "$(norm_r "$SETR")" != "$(norm_r "$HOSTR")" ]; then
    echo "golden: renderer mismatch: the set $GOLD was made on \"$SETR\", this host renders on \"$HOSTR\"; a set holds one renderer's pixels"
    echo "golden: to make a set for this renderer: sh tools/golden-check.sh --make <new-dir>, let the owner accept it (D14), then pass <new-dir>. LIBGL_ALWAYS_SOFTWARE=1 selects llvmpipe"
    err "refusing to compare across renderers"
  fi
fi

if [ -z "$CAP" ]; then
  CAP=$WORK/capture
  rc=0
  sh tools/run-guest.sh "$ELF" 900 "$GUEST" --romfs "$ROM" \
    --save-dir "$WORK/save" --frames 1001 --capture "$CAP" >"$WORK/guest.log" 2>&1 || rc=$?
  [ "$rc" -eq 4 ] || { tail -n 3 "$WORK/guest.log"; err "the guest ended with exit $rc, not END after 1001 frames (4)"; }
fi

max=0
for f in $FRAMES; do
  rc=0
  "$PR" replay "$CAP" "$((f + SHIFT))" "$WORK/top-$f.png" "$WORK/bottom-$f.png" >"$WORK/replay-$f.log" 2>&1 || rc=$?
  [ "$rc" -eq 0 ] || { tail -n 2 "$WORK/replay-$f.log"; err "the replay for frame $((f + SHIFT)) ended with exit $rc"; }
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
        echo "golden: FAIL frame $f (ours $((f + SHIFT))) $s: ${n% *} pixels over tolerance $TOL, max difference ${n#* }"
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
