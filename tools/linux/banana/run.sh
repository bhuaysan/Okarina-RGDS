#!/bin/sh
# Okarina on BananaOS (ROADMAP D64): the run line pick.sh prints for the player's file in
# roms/3ds. The first start imports the dump (okarina-import prepare: the checks, code.elf and the
# RomFS range into <this folder>/<build>/); later starts reuse that. The game then runs with
# <this folder>/<build> as its files directory - its saves (save/), shader caches and recordings
# stay there between starts. This run's log is <this folder>/logs/okarina-<time>.log; the last
# two are kept. A file Okarina cannot play (a .cia or .cxi, an encrypted dump, another game, a
# build it does not know: okarina-import's one line) is named on the panels with the reason until
# a key is pressed (okarina-linux --message, ROADMAP item 167): BananaOS's menu shows nothing a
# program prints.
#   run.sh DUMP
here=$(cd "$(dirname "$0")" && pwd) || exit 1
mkdir -p "$here/logs" || exit 1
log="$here/logs/okarina-$(date +%Y%m%d-%H%M%S).log"
: >"$log"
# The last two logs: this one and the one before it.
ls -1t "$here"/logs/okarina-*.log 2>/dev/null | tail -n +3 | while IFS= read -r f; do rm -f "$f"; done
exec 2>>"$log"
echo "okarina: start $(date '+%Y-%m-%d %H:%M:%S'): $1" >&2
refuse() {
  echo "okarina: not started: $1" >&2
  "$here/okarina-linux" --message "Okarina cannot start this file:
$(basename "$2")

$1" --message-keys any >/dev/null
  exit 1
}
case "$1" in
  *.[cC][iI][aA]) refuse "A .cia file is an install package, not a card dump. Okarina needs your decrypted card dump, a .cci or .3ds file." "$1" ;;
  *.[cC][xX][iI]) refuse "A .cxi file is one part of a game, not the card dump. Okarina needs your decrypted card dump, a .cci or .3ds file." "$1" ;;
esac
err="$here/logs/import-last.txt"
out=$("$here/okarina-import" prepare "$1" "$here" 2>"$err"); rc=$?
cat "$err" >&2
if [ "$rc" != 0 ]; then
  # okarina-import's refusal: "okarina: <dump>: <why>" (app/linux/import_main.cpp).
  line=$(grep '^okarina: ' "$err" | tail -n 1)
  why=${line#"okarina: $1: "}
  [ -n "$why" ] || why="Okarina's helper stopped (exit $rc). The log in $here/logs says more."
  refuse "$why" "$1"
fi
dir=$(printf '%s\n' "$out" | sed -n 's/^dir=//p')
romfs=$(printf '%s\n' "$out" | sed -n 's/^romfs=//p')
# One start with other options: the first line of <this folder>/next-run.txt, okarina-linux
# options without spaces in their values, added after this start's (a later option wins) and the
# file removed before the game starts. tools/linux/play.sh replay writes it for a measured run.
extra=
if [ -f "$here/next-run.txt" ]; then
  extra=$(head -n 1 "$here/next-run.txt")
  rm -f "$here/next-run.txt"
  echo "okarina: this start's own options: $extra" >&2
fi
# shellcheck disable=SC2086
"$here/okarina-linux" --files "$dir" --libs "$here" --image code.elf --romfs "$romfs" --save save $extra
rc=$?
echo "okarina: exit $rc" >&2
exit "$rc"
