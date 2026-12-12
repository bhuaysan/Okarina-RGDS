#!/bin/sh
# Falsify round 317, BLOCKER (data loss) in install.sh --uninstall (d3c5fa0): a second
# install/uninstall cycle gives [3ds] back the card of the FIRST install, not of the second.
# The first install keeps systems.conf.before-okarina; uninstall leaves it in place, so a later
# install (which keeps a backup only when none exists) does not record the player's settings
# made in between, and the next uninstall writes the old pick over them and takes out a word the
# player added, reporting "Okarina's lines taken out". Not wired into tests/app/run.sh, so the
# gate stays green until the fix; fold it into check-banana.sh with it.
#   sh tests/app/falsify-317-uninstall-cycle.sh [install.sh]   exit 0 = holds, 1 = broken
set -u
I=${1:-$(dirname "$0")/../../tools/linux/banana/install.sh}
K=$(mktemp -d); trap 'rm -rf "$K"' EXIT
mkdir -p "$K/okarina" "$K/banana"; cp "$I" "$K/okarina/install.sh"
C="$K/banana/systems.conf"
printf '[3ds]\next = sh\n' >"$K/banana/systems.conf.default"
printf '[3ds]\npick = /old %%ROM%%\next = sh zip\n' >"$C"
sh "$K/okarina/install.sh" "$C" >/dev/null && sh "$K/okarina/install.sh" --uninstall "$C" >/dev/null || { echo "FAIL: first cycle did not run"; exit 1; }
# The player, with Okarina uninstalled, sets another pick and adds cci for another program.
printf '[3ds]\npick = /new %%ROM%%\next = sh zip cci\n' >"$C"; cp "$C" "$K/mine"
sh "$K/okarina/install.sh" "$C" >/dev/null && sh "$K/okarina/install.sh" --uninstall "$C" >"$K/out" || { echo "FAIL: second cycle did not run"; exit 1; }
if cmp -s "$C" "$K/mine"; then
  echo "ok:   a second install/uninstall cycle gives back the card as it was before that install"
  exit 0
fi
echo "FAIL: second cycle: want '$(tr '\n' '|' <"$K/mine")', got '$(tr '\n' '|' <"$C")' ($(cat "$K/out"))"
exit 1
