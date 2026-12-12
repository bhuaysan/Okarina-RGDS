#!/bin/sh
# Okarina on BananaOS (ROADMAP D64): the run line pick.sh prints for the player's dump in
# roms/3ds. The first start imports the dump (okarina-import prepare: the checks, code.elf and the
# RomFS range into <this folder>/<build>/); later starts reuse that. The game then runs with
# <this folder>/<build> as its files directory - its saves (save/), shader caches and recordings
# stay there between starts. This run's log is <this folder>/logs/okarina-<time>.log; the last
# two are kept.
#   run.sh DUMP
here=$(cd "$(dirname "$0")" && pwd) || exit 1
mkdir -p "$here/logs" || exit 1
log="$here/logs/okarina-$(date +%Y%m%d-%H%M%S).log"
: >"$log"
# The last two logs: this one and the one before it.
ls -1t "$here"/logs/okarina-*.log 2>/dev/null | tail -n +3 | while IFS= read -r f; do rm -f "$f"; done
exec 2>>"$log"
echo "okarina: start $(date '+%Y-%m-%d %H:%M:%S'): $1" >&2
out=$("$here/okarina-import" prepare "$1" "$here") || { echo "okarina: not started, see the line above" >&2; exit 1; }
dir=$(printf '%s\n' "$out" | sed -n 's/^dir=//p')
romfs=$(printf '%s\n' "$out" | sed -n 's/^romfs=//p')
"$here/okarina-linux" --files "$dir" --libs "$here" --image code.elf --romfs "$romfs" --save save
rc=$?
echo "okarina: exit $rc" >&2
exit "$rc"
