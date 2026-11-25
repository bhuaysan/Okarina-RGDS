#!/bin/sh
# preflight — the one definition of "this repository is green".
#
# CI must not be a second, divergent definition of the gates, so
# .github/workflows/ci.yml calls this script and nothing else. Run it locally
# before pushing; tools/install-hooks.sh wires it into git so that is not a
# matter of memory. It needs no ROM: every test here runs on synthetic fixtures.
#
# Every gate is asserted twice: its exit code *and* its verdict line. A check
# that exits 0 with empty output is its own failure class — this repository
# shipped a CI job that "passed" while testing two files that never existed.
#
# Exit: 0 green · 1 a gate failed · 2 a prerequisite is missing.
set -u
cd "$(dirname "$0")/.."

BUILD=${BUILD:-build}
fail=0
skipped=""

say() { printf '%s\n' "$*"; }

gate() { # gate <label> <expected verdict substring> <command...>
  label=$1
  want=$2
  shift 2
  out=$("$@" 2>&1)
  code=$?
  if [ "$code" -ne 0 ]; then
    say "FAIL: $label (exit $code)"
    printf '%s\n' "$out" | sed 's/^/      /'
    fail=1
  elif ! printf '%s' "$out" | grep -qF -- "$want"; then
    say "FAIL: $label ran but never printed \"$want\""
    fail=1
  else
    say "ok:   $label"
    # A part that was skipped is not covered. Say so here, or PREFLIGHT: PASS reads as
    # coverage the run did not have (the hosted runner skips the guest checks: no NDK).
    printf '%s\n' "$out" | grep '^skip ' | sed 's/^/      /' || true
  fi
}

# 1. Build. New code must compile warning-clean (the target uses -Werror).
if ! command -v cmake >/dev/null 2>&1; then
  say "FAIL: cmake is not installed"
  exit 2
fi
log=$(mktemp)
trap 'rm -f "$log"' EXIT
if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  cmake -B "$BUILD" -DCMAKE_BUILD_TYPE=RelWithDebInfo >"$log" 2>&1 ||
    { say "FAIL: cmake configure"; sed 's/^/      /' "$log"; exit 1; }
fi
if cmake --build "$BUILD" --parallel >"$log" 2>&1; then
  say "ok:   build ($BUILD)"
else
  say "FAIL: build"
  sed 's/^/      /' "$log"
  fail=1
fi

# 2. The gates.
gate "fixture tests (no ROM needed)" "ROMTOOL TESTS: PASS" sh tests/run.sh
gate "repository guard" "GUARD: ok" sh tools/guard-repo.sh

# 3. REA toolset drift. The catalog is host-specific, so "cannot check here" is
#    reported as skipped, never as green — that distinction is the point.
rea_out=$(python3 tools/rea-vibe-config.py --check 2>&1)
rea_code=$?
case "$rea_out" in
  *"missing REA catalog"*)
    say "skip  REA toolset drift (REA not installed on this host)"
    skipped="$skipped REA"
    ;;
  *)
    if [ "$rea_code" -eq 0 ]; then
      say "ok:   REA toolset matches its generator"
    else
      say "FAIL: REA toolset drift"
      printf '%s\n' "$rea_out" | sed 's/^/      /'
      fail=1
    fi
    ;;
esac

if [ "$fail" -ne 0 ]; then
  say "PREFLIGHT: FAIL"
  exit 1
fi
if [ -n "$skipped" ]; then
  say "PREFLIGHT: PASS (skipped:$skipped — not checked, not green)"
else
  say "PREFLIGHT: PASS"
fi
