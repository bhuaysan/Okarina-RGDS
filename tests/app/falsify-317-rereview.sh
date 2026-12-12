#!/bin/sh
# Falsify round 317 re-review, BLOCKERS in install.sh's backup rule (d3c5fa0 + 7d05314): three
# orders of install / uninstall / edit after which uninstall says "Okarina's lines taken out"
# (exit 0) but the card is not the player's:
#  1. install from folder A, install from folder B (Okarina moved): the second install takes the
#     card holding A's pick for "no Okarina pick" and renews the backup with it; uninstall then
#     writes A's dead pick and cci 3ds back, and the player's own pick is gone.
#  2. install, uninstall, the player adds cci to ext, uninstall again: the kept backup decides,
#     and the player's cci is taken out of a card that holds no Okarina line.
#  3. install onto a card without a file, the player takes 3ds out of ext, install again: the
#     rewrite backs up the card holding Okarina's pick; uninstall gives Okarina's pick back.
# Not wired into tests/app/run.sh, so the gate stays green until the fix; fold it into
# check-banana.sh with it.
#   sh tests/app/falsify-317-rereview.sh [install.sh]   exit 0 = all hold, 1 = one broken
set -u
I=${1:-$(dirname "$0")/../../tools/linux/banana/install.sh}
K=$(mktemp -d); trap 'rm -rf "$K"' EXIT
mkdir -p "$K/a" "$K/b"; cp "$I" "$K/a/install.sh"; cp "$I" "$K/b/install.sh"
fail=0
check() { # name, card file, wanted file
  if cmp -s "$2" "$3"; then echo "ok:   $1"; else echo "FAIL: $1: want '$(tr '\n' '|' <"$3")', got '$(tr '\n' '|' <"$2")'"; fail=1; fi
}
card() { rm -rf "$K/c"; mkdir -p "$K/c"; printf '[3ds]\next = sh\n' >"$K/c/systems.conf.default"; C="$K/c/systems.conf"; }
card; printf '[3ds]\npick = /old %%ROM%%\next = sh zip\n' >"$C"; cp "$C" "$K/want"
sh "$K/a/install.sh" "$C" >/dev/null; sh "$K/b/install.sh" "$C" >/dev/null; sh "$K/b/install.sh" --uninstall "$C" >/dev/null
check "install from two folders, then uninstall, gives back the player's card" "$C" "$K/want"
card; printf '[3ds]\npick = /old %%ROM%%\next = sh zip\n' >"$C"
sh "$K/a/install.sh" "$C" >/dev/null; sh "$K/a/install.sh" --uninstall "$C" >/dev/null
sed -i 's/^ext = .*/ext = sh zip cci/' "$C"; cp "$C" "$K/want"
sh "$K/a/install.sh" --uninstall "$C" >/dev/null
check "a second uninstall after the player added cci leaves the card alone" "$C" "$K/want"
card
sh "$K/a/install.sh" "$C" >/dev/null; sed -i 's/^ext = .*/ext = sh cci/' "$C"
sh "$K/a/install.sh" "$C" >/dev/null; sh "$K/a/install.sh" --uninstall "$C" >/dev/null
if grep -q "pick.sh" "$C"; then echo "FAIL: uninstall after a repeated install onto a made card leaves Okarina's pick: '$(tr '\n' '|' <"$C")'"; fail=1
else echo "ok:   uninstall after a repeated install onto a made card takes Okarina's pick out"; fi
exit $fail
