#!/bin/bash
# Keep the producer and renderer state from the same recorded continuation.
set -eu
d=build/vk/drain
src=build/vk/encounter/state
input=build/plus-runs/20261221-024458-dev61-played/recording/play.input
test -s "$src/renderer.bin"
test -s "$input"
test ! -e "$d/late"
mkdir -p "$d"
mkdir "$d/cap" "$d/savelate"
rc=0
sh tools/run-guest.sh build/import/code.elf 900 build/guest/guest \
  --romfs build/import/romfs.bin:0:469812208 --save-dir "$d/savelate" \
  --frames 15320 --input-script "$input" --lever 1032 --state-load "$src" \
  --state-save-at 15300 "$d/late" --capture "$d/cap" >"$d/late.log" 2>&1 || rc=$?
test "$rc" = 4 && grep -q '^frame 15301$' "$d/late/meta.txt" || {
  tail -n 10 "$d/late.log" >&2
  exit 1
}
LIBGL_ALWAYS_SOFTWARE=1 build/pica-replay digest "$d/cap" \
  --load "$src/renderer.bin" --save 15301 "$d/late/renderer.bin" >"$d/late-renderer.log"
test -s "$d/late/renderer.bin"
