#!/bin/sh
# How many compilers a build of this repository starts at once: half the host's threads, so the
# desktop and a second session's build keep the rest. Several builds may run at once.
# OKARINA_JOBS=<n> sets another number. A CI runner has nothing else to do: all of its threads.
set -eu
case "${OKARINA_JOBS:-}" in
  "") ;;
  *[!0-9]*|0*) echo "jobs: OKARINA_JOBS is not a positive number: $OKARINA_JOBS" >&2; exit 2 ;;
  *) echo "$OKARINA_JOBS"; exit 0 ;;
esac
n=$(nproc)
[ -n "${CI:-}" ] || n=$(((n + 1) / 2))
echo "$n"
