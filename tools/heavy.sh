#!/bin/sh
# heavy — one heavy run on this machine at a time.
#
#   sh tools/heavy.sh <command...>
#
# Writers, falsifiers and upkeep rounds run side by side in their own worktrees and share one
# machine. When each of them starts its full gate, a 20x loop or a batch of mutation builds at the
# same time, every run slows down: a 4-7 minute gate took over 30 minutes while two others ran
# (rounds 200, 210), and timing comparisons pick up noise from the other runs. This wrapper takes
# a machine-wide lock (flock(1), util-linux) for the command, so those runs queue instead.
#
# tools/preflight.sh takes the lock itself for its full stage; the fast stage (pre-commit) does
# not, so a commit never waits behind somebody's gate.
#
# The lock is held by flock's own process (-o: the command does not inherit the descriptor), so a
# process the command leaves behind does not keep it. The command runs with OOT_HEAVY_HELD=1: a
# heavy.sh or a full preflight inside it runs at once instead of waiting for its own parent.
#
# OOT_HEAVY_LOCK   the lock file (default /tmp/oot3ds-heavy.lock, shared by every worktree);
#                  "none" runs the command without a lock.
# Exit: the command's exit code; 2 without a command.
set -u
[ $# -gt 0 ] || { echo "usage: sh tools/heavy.sh <command...>" >&2; exit 2; }

lock=${OOT_HEAVY_LOCK:-/tmp/oot3ds-heavy.lock}
if [ "${OOT_HEAVY_HELD:-}" = 1 ] || [ "$lock" = none ]; then
  exec "$@"
fi
if ! command -v flock >/dev/null 2>&1; then
  echo "heavy: no flock(1) here, running without the lock"
  exec "$@"
fi

OOT_HEAVY_HELD=1
export OOT_HEAVY_HELD
if flock -n -o "$lock" true 2>/dev/null; then
  :
else
  echo "heavy: waiting for the lock ($(cat "$lock.who" 2>/dev/null || echo "holder unknown"))"
fi
t0=$(date +%s)
# shellcheck disable=SC2016
flock -o "$lock" sh -c '
  lock=$1; t0=$2; shift 2
  w=$(( $(date +%s) - t0 ))
  [ "$w" -lt 2 ] || echo "heavy: waited $w s for the lock"
  printf "%s, pid %s, since %s: %s\n" "$PWD" "$$" "$(date +%H:%M:%S)" "$*" >"$lock.who" 2>/dev/null
  exec "$@"' heavy "$lock" "$t0" "$@"
