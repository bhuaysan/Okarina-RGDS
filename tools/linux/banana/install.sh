#!/bin/sh
# Puts Okarina on BananaOS's "Nintendo 3DS" shelf (ROADMAP D64): merges two keys into the [3ds]
# section of the card's banana/systems.conf, which BananaOS merges over its own per key (the
# header of /usr/share/banana's systems.conf.default, copied to /data/banana/systems.conf.default):
#   pick = <this folder>/pick.sh %ROM%   Okarina plays the dumps pick.sh recognises
#   ext  = sh cci 3ds                     .cci and .3ds are games of the shelf, beside [3ds]'s own
# ext keeps every word [3ds] has (BananaOS's default and the card's) and adds cci and 3ds. Other
# sections and other keys of [3ds] stay as they are; a second run changes nothing. The file is
# written whole to a temporary name and renamed; the first install keeps the old one as
# systems.conf.before-okarina. The menu reads the file when it starts.
#   install.sh [CONF [DEFAULT]]   (default /data/banana/systems.conf and its .default beside it)
set -eu
here=$(cd "$(dirname "$0")" && pwd)
conf=${1:-/data/banana/systems.conf}
default=${2:-$(dirname "$conf")/systems.conf.default}
case "$here" in
  *[!A-Za-z0-9/._-]*) echo "install: the folder $here has a character the pick line cannot carry; move it" >&2; exit 1 ;;
esac
# The [3ds] ext words of a file (none when it has no such key).
ext_of() {
  [ -f "$1" ] || return 0
  awk '/^[ \t]*\[/ { s = ($0 ~ /^[ \t]*\[3ds\][ \t]*$/) }
       s && /^[ \t]*ext[ \t]*=/ { sub(/^[^=]*=/, ""); print }' "$1"
}
words=$( { ext_of "$default"; ext_of "$conf"; echo "sh cci 3ds"; } |
  tr ' \t' '\n\n' | awk 'NF && !seen[$0]++' | tr '\n' ' ' | sed 's/ $//')
pick="$here/pick.sh %ROM%"
tmp="$conf.okarina-tmp"
[ -f "$conf" ] || : >"$conf.okarina-new"
src=$conf; [ -f "$conf" ] || src="$conf.okarina-new"
awk -v pick="$pick" -v ext="$words" '
  function ours() { print "pick = " pick; print "ext = " ext; done = 1 }
  /^[ \t]*\[/ {
    if (s) ours()
    s = ($0 ~ /^[ \t]*\[3ds\][ \t]*$/)
    print; next
  }
  s && /^[ \t]*(pick|ext)[ \t]*=/ { next }
  { print }
  END {
    if (s) ours()
    if (!done) { if (NR > 0) print ""; print "[3ds]"; ours() }
  }' "$src" >"$tmp"
rm -f "$conf.okarina-new"
if [ -f "$conf" ] && cmp -s "$tmp" "$conf"; then
  rm -f "$tmp"; echo "install: $conf already has Okarina's lines"; exit 0
fi
[ -f "$conf" ] && [ ! -e "$conf.before-okarina" ] && cp "$conf" "$conf.before-okarina"
mv "$tmp" "$conf"
echo "install: [3ds] in $conf: pick = $pick, ext = $words"
