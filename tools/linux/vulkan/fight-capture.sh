#!/bin/bash
# Host only. Restore a fresh copy of the input recording's starting saves.
# Never reuse a previous partial capture or modify the player's saves.
set -eu
d=build/vk/encounter
record=build/plus-runs/20261221-024458-dev61-played/recording
test -s "$record/play.input"
test -d "$record/save/savedata"
mkdir -p build/vk
mkdir "$d"
mkdir "$d/cap"
cp -r "$record/save" "$d/save"
cp "$record/play.input" "$d/play.input"
rc=0
sh tools/run-guest.sh build/import/code.elf 900 build/guest/guest \
  --romfs build/import/romfs.bin:0:469812208 --save-dir "$d/save" \
  --frames 16935 --input-script "$d/play.input" --lever 1032 \
  --state-save-at 7500 "$d/state" --capture "$d/cap" >"$d/guest.log" 2>&1 || rc=$?
test "$rc" = 4 && grep -q '^frame 7501$' "$d/state/meta.txt" || {
  tail -n 10 "$d/guest.log" >&2
  exit 1
}
LIBGL_ALWAYS_SOFTWARE=1 build/pica-replay digest "$d/cap" \
  --save 7501 "$d/state/renderer.bin" >"$d/renderer.log"
test -s "$d/state/renderer.bin"
