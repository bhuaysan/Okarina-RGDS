#!/bin/sh
# Prints a ROM spec as <file>:<offset>:<size>, the form `--romfs` takes: a spec that already ends
# in :<offset>:<size> is printed as it is (the USA dump's default range stays literal in the
# tools); a plain file gets its RomFS range from `romtool romfs-range`, so the EUR and JPN dumps
# (item 145, D52) run through the same tools. The ROM file is read, never printed: only a range.
# Usage: sh tools/rom-range.sh "<spec>"        ROMTOOL=<path> (default build/romtool of this tree)
# A plain file that is not there is printed as given (each tool names a missing ROM in its own words);
# exit 2 with a message when romtool is missing or cannot read the file.
set -eu
spec=${1:?usage: rom-range.sh <file[:offset:size]>}
case $spec in
  *:[0-9]*:[0-9]*) printf '%s\n' "$spec"; exit 0 ;;
esac
here=$(cd "$(dirname "$0")/.." && pwd)
ROMTOOL=${ROMTOOL:-$here/build/romtool}
[ -f "$spec" ] || { printf '%s\n' "$spec"; exit 0; }
[ -x "$ROMTOOL" ] || { echo "rom-range: no romtool at $ROMTOOL (build it: cmake --build build)" >&2; exit 2; }
out=$("$ROMTOOL" romfs-range "$spec") || { echo "rom-range: romtool romfs-range failed on $spec" >&2; exit 2; }
case $out in
  *:[0-9]*:[0-9]*) printf '%s\n' "$out" ;;
  *) echo "rom-range: romtool printed no range for $spec" >&2; exit 2 ;;
esac
