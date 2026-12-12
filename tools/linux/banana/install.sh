#!/bin/sh
# Puts Okarina on BananaOS's "Nintendo 3DS" shelf (ROADMAP D64): merges two keys into the [3ds]
# section of the card's banana/systems.conf, which BananaOS merges over its own per key (the
# header of /usr/share/banana's systems.conf.default, copied to /data/banana/systems.conf.default):
#   pick = <this folder>/pick.sh %ROM%   Okarina plays the dumps pick.sh recognises
#   ext  = sh cci 3ds                     .cci and .3ds are games of the shelf, beside [3ds]'s own
# ext keeps every word [3ds] has (BananaOS's default and the card's) and adds cci and 3ds. Other
# sections and other keys of [3ds] stay as they are; a second run changes nothing. The file is
# written whole to a temporary name and renamed; an install onto a card without Okarina's pick
# keeps the old file as systems.conf.before-okarina (what --uninstall gives back). The menu reads the file when it starts.
#   install.sh [--uninstall] [CONF [DEFAULT]]   (default /data/banana/systems.conf and its .default)
# --uninstall takes Okarina's keys out of [3ds] again (below); the menu needs a restart for either.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
uninstall=0
[ "${1:-}" = --uninstall ] && { uninstall=1; shift; }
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
# The [3ds] value of KEY in a file, and whether the file sets it at all (has_key: exit 0 or 1).
key_of() {
  [ -f "$1" ] || return 0
  awk -v k="$2" '/^[ \t]*\[/ { s = ($0 ~ /^[ \t]*\[3ds\][ \t]*$/) }
       s && $0 ~ "^[ \t]*" k "[ \t]*=" { sub(/^[^=]*=[ \t]*/, ""); sub(/[ \t\r]+$/, ""); v = $0; f = 1 }
       END { if (f) print v }' "$1"
}
has_key() {
  [ -f "$1" ] && awk -v k="$2" '/^[ \t]*\[/ { s = ($0 ~ /^[ \t]*\[3ds\][ \t]*$/) }
       s && $0 ~ "^[ \t]*" k "[ \t]*=" { f = 1 } END { exit !f }' "$1"
}
pick="$here/pick.sh %ROM%"
tmp="$conf.okarina-tmp"
if [ "$uninstall" = 1 ]; then
  # Uninstall: the [3ds] keys install set go back to what the card had before the last install
  # (systems.conf.before-okarina, renewed by each install onto a card without Okarina's pick;
  # without it the card had no file, so no [3ds] keys of its own).
  # - ext: the words install added are taken out, the others stay (one the player added since, too).
  #   Added are, when the card set ext, the default's words and "sh cci 3ds" it did not have; when
  #   it did not, "sh cci 3ds" less the default's, and the key goes if what is left is the default's
  #   (the menu then takes the default's, as before). A card's own "ext =" (no extensions; the
  #   header of systems-merge) comes back as "ext =".
  # - pick goes back to the backup's when it is Okarina's line; anyone else's pick stays.
  # Other keys and sections, and an emptied [3ds] header, stay; a second run changes nothing.
  # ASSUMPTION: the backup is the card before the last install, as install.sh writes it; flips if
  # the player replaced it by another file (then its [3ds] ext decides what was theirs).
  [ -f "$conf" ] || { echo "install: no $conf: nothing to take out"; exit 0; }
  before="$conf.before-okarina"
  wordset() { tr ' \t' '\n\n' | awk 'NF' | sort -u | tr '\n' ' '; }
  dwords=$(ext_of "$default" | wordset)
  bext=0; has_key "$before" ext && bext=1
  if [ "$bext" = 1 ]; then
    keep=$(ext_of "$before" | wordset); base="$dwords sh cci 3ds"
  else
    keep=$dwords; base="sh cci 3ds"
  fi
  drop=$(for w in $base; do case " $keep " in *" $w "*) ;; *) printf '%s ' "$w" ;; esac; done)
  bpick=0; has_key "$before" pick && bpick=1
  # The backup's pick reaches awk through the environment: -v would rewrite its backslashes.
  OKARINA_BPICK=$(key_of "$before" pick) \
  awk -v ours="$pick" -v drop=" $drop" -v dwords=" $dwords" -v bext="$bext" -v bpick="$bpick" '
    function trim(v) { sub(/^[^=]*=[ \t]*/, "", v); sub(/[ \t\r]+$/, "", v); return v }
    /^[ \t]*\[/ { s = ($0 ~ /^[ \t]*\[3ds\][ \t]*$/); print; next }
    s && /^[ \t]*pick[ \t]*=/ {
      if (trim($0) != ours) print
      else if (bpick == "1") print "pick = " ENVIRON["OKARINA_BPICK"]
      next
    }
    s && /^[ \t]*ext[ \t]*=/ {
      n = split(trim($0), w, /[ \t]+/); left = ""; m = 0
      for (i = 1; i <= n; i++) if (w[i] != "" && index(drop, " " w[i] " ") == 0) { left = left (m++ ? " " : "") w[i]; set[w[i]] = 1 }
      same = 1
      for (x in set) if (index(dwords, " " x " ") == 0) same = 0
      k = split(dwords, d, " "); for (i = 1; i <= k; i++) if (d[i] != "" && !(d[i] in set)) same = 0
      delete set
      if (bext == "0" && same) next
      print (m ? "ext = " left : "ext ="); next
    }
    { print }' "$conf" >"$tmp"
  if cmp -s "$tmp" "$conf"; then
    rm -f "$tmp"; echo "install: $conf has no Okarina lines"; exit 0
  fi
  mv "$tmp" "$conf"
  echo "install: Okarina's lines taken out of [3ds] in $conf"
  exit 0
fi
words=$( { ext_of "$default"; ext_of "$conf"; echo "sh cci 3ds"; } |
  tr ' \t' '\n\n' | awk 'NF && !seen[$0]++' | tr '\n' ' ' | sed 's/ $//')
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
# The backup is the card right before this install: made anew whenever [3ds] has no Okarina pick
# (a first install, or one after an uninstall and the player's edits since), kept while it has one
# (a repeated install). No card file: no backup, and an old one goes (it is not this card's).
if [ ! -f "$conf" ]; then
  rm -f "$conf.before-okarina"
elif [ ! -e "$conf.before-okarina" ] || [ "$(key_of "$conf" pick)" != "$pick" ]; then
  cp "$conf" "$conf.before-okarina.okarina-tmp" && mv "$conf.before-okarina.okarina-tmp" "$conf.before-okarina"
fi
mv "$tmp" "$conf"
echo "install: [3ds] in $conf: pick = $pick, ext = $words"
