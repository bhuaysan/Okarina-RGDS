#!/bin/sh
# Separate BananaOS launcher for the Plus. No installation or writes in
# the normal game's directory. A test harness can use a separate files tree.
set -eu
root=/data/okarina/replay/vulkan-play
cd "$root"
files=$root/player
if [ "${1:-}" = --test ]; then
  shift
  files=$root/test
else
  set --
fi
cd "$files"
if [ -f app.log ]; then mv -f app.log previous.log; fi
exec >app.log 2>&1
rom=$(cat "$root/romfs.txt")
test -s code.elf
exec sh "$root/launch.sh" "$root" "$root/lib" "$files" --romfs "$rom" --lever 1080 "$@"
