#!/bin/sh
# ROADMAP item 119 (D38): is the picture of a speed change the same? Replays a recording with
# the current build's pica-replay and with the build of <ref>, and compares every frame.
#
# Usage: sh tools/replay-same.sh <capture-dir> <ref>
#   capture-dir  a --capture recording (capture.bin, index.bin); never in git
#   ref          a git ref (e.g. main). Its pica-replay is built once from an archive of the ref
#                into build/replay-same/<commit>/ and reused for that commit.
# Env: BUILD (default build) holds the current pica-replay; REPLAY_SAME_CUR and
#      REPLAY_SAME_REF_BIN name the two pica-replay binaries directly (no build of <ref>: the
#      tests, or a build you already have); REPLAY_SAME_JOBS (default: all cores) for building <ref>.
#
# The last line, exit code (the rules are in tools/replay-same.py):
#   picture: SAME <n> frames                      0  every frame's digest is equal
#   picture: EQUIVALENT <k> of <n> frames differ, max <d>, block <b> (threshold max 8, block 2.0)   1
#   picture: DIFFERENT <k> of <n> frames differ, max <d>, block <b> (threshold ...), above: ...    2
#   picture: ERROR <what>                         3  missing capture, failed build, frame counts
#                                                    or a stop that differ, never SAME
# Threshold (EQUIVALENT_MAX = 8, EQUIVALENT_BLOCK = 2.0): a differing frame is equivalent when no
# channel differs by more than 8 AND no 8x8 block's mean absolute difference (over its 64 pixels
# and 4 channels) is above 2.0. Reason: an 8-step channel difference is one bit of a 565 / RGBA4
# texel or a rounding of a filter, and nobody sees it; the block mean keeps a small error from
# hiding as a faint but wide tint, which a max alone would pass.
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/.." && pwd)
err() { echo "picture: ERROR $*"; exit 3; }
[ $# -eq 2 ] || err "usage: sh tools/replay-same.sh <capture-dir> <ref>"
cap=$1; ref=$2
[ -f "$cap/capture.bin" ] && [ -f "$cap/index.bin" ] || err "no capture.bin and index.bin in $cap"
BUILD=${BUILD:-build}
cur=${REPLAY_SAME_CUR:-$root/$BUILD/pica-replay}
[ -x "$cur" ] || err "the current build has no pica-replay at $cur (cmake --build $BUILD --target pica-replay)"
if [ -n "${REPLAY_SAME_REF_BIN:-}" ]; then
  refbin=$REPLAY_SAME_REF_BIN
else
  hash=$(git -C "$root" rev-parse --verify --quiet "$ref^{commit}") || err "unknown git ref $ref"
  dir=$root/build/replay-same/$hash
  refbin=$dir/build/pica-replay
  if [ ! -x "$refbin" ]; then
    rm -rf "$dir"; mkdir -p "$dir/src" || err "cannot create $dir"
    git -C "$root" archive "$hash" | tar -x -C "$dir/src" || err "archive of $ref failed"
    log=$dir/build.log
    { cmake -S "$dir/src" -B "$dir/build" &&
      cmake --build "$dir/build" --target pica-replay -j "${REPLAY_SAME_JOBS:-$(sh "$here/jobs.sh")}"; } >"$log" 2>&1 ||
      { tail -n 5 "$log" >&2; mv "$log" "$root/build/replay-same/failed-$hash.log"; rm -rf "$dir"
        err "the build of $ref failed (log: build/replay-same/failed-$hash.log)"; }
    [ -x "$refbin" ] || { rm -rf "$dir"; err "the build of $ref made no pica-replay"; }
    rm -rf "$dir/src"
  fi
fi
[ -x "$refbin" ] || err "no pica-replay at $refbin"
exec python3 -I "$here/replay-same.py" "$cap" "$cur" "$refbin"
