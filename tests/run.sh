#!/bin/sh
# The fixture test gate: runs against synthetic fixtures only (no game data).
#
# A thin driver over one script per area, tests/<area>/run.sh, each on the shared prelude
# tests/lib.sh. Usage: sh tests/run.sh [area...]; no area runs all of them, in this order.
# Each area ends with "AREA <area>: PASS"; an area that fails, or exits 0 without that line,
# fails the gate. The verdict line below is what tools/preflight.sh looks for.
set -eu
cd "$(dirname "$0")/.."

ALL="romtool recomp pica docs app guest boundary tools"
# The driver's own test (tests/tools) runs it over stub areas: AREA_ROOT holds <area>/run.sh
# in place of tests/, AREA_LIST names them in place of ALL.
[ -z "${AREA_LIST:-}" ] || ALL=$AREA_LIST
ROOT=${AREA_ROOT:-tests}
[ "$#" -gt 0 ] || set -- $ALL

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
for a in "$@"; do
  case " $ALL " in
    *" $a "*) ;;
    *) echo "FAIL: tests/run.sh: no area named '$a' (areas: $ALL)"; fail=1; continue ;;
  esac
  { set +e; sh "$ROOT/$a/run.sh"; echo "$?" >"$tmp/$a.rc"; } | tee "$tmp/$a.out"
  rc=$(cat "$tmp/$a.rc")
  if [ "$rc" -ne 0 ]; then
    echo "FAIL: $ROOT/$a/run.sh exited $rc"; fail=1
  elif ! grep -qx "AREA $a: PASS" "$tmp/$a.out"; then
    echo "FAIL: $ROOT/$a/run.sh exited 0 without its verdict line"; fail=1
  fi
done

[ "$fail" -eq 0 ] && echo "ROMTOOL TESTS: PASS" || { echo "ROMTOOL TESTS: FAIL"; exit 1; }
