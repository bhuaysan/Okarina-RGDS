#!/bin/sh
# Okarina's pick hook for BananaOS's [3ds] system (ROADMAP D64; BananaOS's systems.conf: "pick: a
# command run just before one of its games starts ... a line it prints, when it exits 0, is that
# game's run line; nothing printed, a failure or no answer in 3 s: the system's run").
# For a .cci or .3ds that is Ocarina of Time 3D in a build Okarina knows (okarina-import id: the
# headers alone, a few milliseconds) it prints the run line of run.sh beside it; for anything else
# it prints nothing, so [3ds]'s own run applies.
here=$(cd "$(dirname "$0")" && pwd) || exit 0
case "$1" in
  *.[cC][cC][iI] | *.3[dD][sS]) ;;
  *) exit 0 ;;
esac
"$here/okarina-import" id "$1" >/dev/null 2>&1 || exit 0
# The run line goes through a shell: each path single-quoted, a ' in it as '\''.
q() { printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"; }
printf '%s %s\n' "$(q "$here/run.sh")" "$(q "$1")"
