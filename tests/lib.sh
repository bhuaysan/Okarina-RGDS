# The shared prelude of every tests/<area>/run.sh (sourced, never run on its own): the paths,
# the fixture writer, the trap for a stop without a verdict, and expect. It was the head of the
# single tests/run.sh before round 106.
set -eu
cd "$(dirname "$0")/../.."

BUILD=${BUILD:-build}
ROMTOOL="$BUILD/romtool"
FIX=build/fixtures
mkdir -p "$FIX"

[ -x "$ROMTOOL" ] || { echo "FAIL: build romtool first (cmake --build $BUILD)"; exit 1; }

# A fixture generator that fails (disk full, unwritable build/, a python error) must say which
# file it was writing: under `set -e` the script used to stop with nothing on stdout (review 133).
# genfix <output path> <generator command...>: the path is the generator's own first argument.
genfix() {
  out=$1
  shift
  "$@" || { echo "FAIL: fixture write failed, exit $?: $out ($*)" >&2; exit 1; }
  [ -e "$out" ] || { echo "FAIL: fixture generator exited 0 but wrote nothing: $out" >&2; exit 1; }
}
# fixture_builds <card image>...: the synthetic images' .code hashes count as known builds for
# romtool check and rom.py (OKARINA_TEST_BUILD_SHA256; the real builds are in their tables).
fixture_builds() {
  OKARINA_TEST_BUILD_SHA256=$(python3 -I tests/codehash.py "$@" | paste -sd, -)
  export OKARINA_TEST_BUILD_SHA256
}
# Whatever else ends the script early under `set -e`, it still names itself: a gate that stops
# without a verdict is a failure that says so.
verdict=0
trap 'rc=$?; if [ "$rc" -ne 0 ] && [ "$verdict" -eq 0 ]; then echo "FAIL: $0 stopped with exit $rc before its verdict (a command failed under set -e; see the lines above)"; fi' EXIT

fail=0
expect() { # expect <exit-code> <label> <cmd...>
  want=$1; label=$2; shift 2
  set +e
  out=$("$@" 2>&1); code=$?
  set -e
  if [ "$code" -ne "$want" ]; then
    echo "FAIL: $label (exit $code, want $want)"
    echo "$out" | sed 's/^/      /'
    fail=1
  else
    echo "ok:   $label"
  fi
  LAST_OUT=$out
}

# area_done <area>: the area's verdict line. tests/run.sh requires it: an area that exits 0
# without it is a failure there.
area_done() {
  verdict=1
  [ "$fail" -eq 0 ] && echo "AREA $1: PASS" || { echo "AREA $1: FAIL"; exit 1; }
}
