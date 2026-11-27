#!/bin/sh
# preflight — the one definition of "this repository is green", in two stages.
#
#   sh tools/preflight.sh          the full stage, before a merge (and in CI): the build (which
#                                  builds the guest, so a stale build/guest/guest cannot
#                                  survive), every test area, the guard, the app's APK, the REA
#                                  toolset drift, and the ROM stage (tests/rom/run.sh: with the
#                                  owner's ROM present, else a named skip).
#   sh tools/preflight.sh --fast   the fast stage, per commit (the pre-commit hook): the build,
#                                  the guard, and the test areas the staged change touches
#                                  (tools/test-areas.sh; the docs gates always). FAST_PATHS=<file>
#                                  reads the changed paths from that file instead of the index.
#
# CI must not be a second, divergent definition of the gates, so .github/workflows/ci.yml calls
# this script and nothing else; tools/install-hooks.sh wires both stages into git.
#
# Every gate is asserted twice: its exit code *and* its verdict line. A check that exits 0 with
# empty output is its own failure class — this repository shipped a CI job that "passed" while
# testing two files that never existed. Each stage prints its time and the time of every gate.
#
# Exit: 0 green · 1 a gate failed · 2 a prerequisite is missing or a wrong argument.
set -u
cd "$(dirname "$0")/.."

MODE=full
case "${1:-}" in
  --fast) MODE=fast ;;
  "") ;;
  *) echo "usage: sh tools/preflight.sh [--fast]"; exit 2 ;;
esac

BUILD=${BUILD:-build}
fail=0
skipped=""  # "; name" per block that was not run, printed in the verdict
times=""    # ", label N s" per gate, printed in the stage's time line
t_stage=$(date +%s)

say() { printf '%s\n' "$*"; }
took() { times="$times, $1 $(( $(date +%s) - $2 )) s"; }

gate() { # gate <label> <expected verdict substring> <command...>
  label=$1
  want=$2
  shift 2
  t0=$(date +%s)
  out=$("$@" 2>&1)
  code=$?
  took "$label" "$t0"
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
    # The verdict line names each one (up to the first colon), so it cannot read as coverage.
    printf '%s\n' "$out" | grep '^skip ' | sed 's/^/      /' || true
    skipnames=$(printf '%s\n' "$out" | grep '^skip ' | sed -e 's/^skip  *//' -e 's/:.*//' | sed ':a;N;$!ba;s/\n/; /g')
    [ -z "$skipnames" ] || skipped="$skipped; $skipnames"
  fi
}

# 1. Build. New code must compile warning-clean (the target uses -Werror). With the NDK the
#    build includes the guest (CMakeLists.txt, target guest): a guest source newer than
#    build/guest/guest rebuilds it.
if ! command -v cmake >/dev/null 2>&1; then
  say "FAIL: cmake is not installed"
  exit 2
fi
log=$(mktemp)
trap 'rm -f "$log"' EXIT
t0=$(date +%s)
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
took build "$t0"
GUEST_CXX=${ANDROID_NDK:-/home/ben/Tools/android-sdk/ndk/27.2.12479018}/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi34-clang++
if [ ! -x "$GUEST_CXX" ]; then
  say "skip  guest build: no NDK compiler at $GUEST_CXX ($BUILD/guest/guest was not built)"
  skipped="$skipped; guest build"
elif [ "$fail" -eq 0 ] && [ ! -x "$BUILD/guest/guest" ]; then
  say "FAIL: the build has the NDK but did not build $BUILD/guest/guest (CMakeLists.txt target guest)"
  fail=1
fi

# 2. The gates. The fast stage runs the areas its change touches; the full stage all of them.
if [ "$MODE" = fast ]; then
  if [ -n "${FAST_PATHS:-}" ]; then
    areas=$(sh tools/test-areas.sh <"$FAST_PATHS")
  else
    areas=$(git diff --cached --name-only --no-renames | sh tools/test-areas.sh)
  fi
  # shellcheck disable=SC2086
  gate "fixture tests, areas: $areas" "ROMTOOL TESTS: PASS" sh tests/run.sh $areas
else
  gate "fixture tests (no ROM needed)" "ROMTOOL TESTS: PASS" sh tests/run.sh
fi
gate "repository guard" "GUARD: ok" sh tools/guard-repo.sh

if [ "$MODE" = full ]; then
  # 2b. The device path: the app's APK (app/build.sh) is part of the gate when the SDK and NDK it
  #     needs are here, so a source missing from its build shows on the host, not on the device
  #     (review 178). Without them it is named as skipped in the verdict, never silently green.
  APP_SDK=${ANDROID_SDK:-/home/ben/Tools/android-sdk}
  if [ -x "$APP_SDK/ndk/27.2.12479018/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android34-clang++" ] &&
     [ -x "$APP_SDK/build-tools/35.0.0/aapt2" ] && [ -f "$APP_SDK/platforms/android-34/android.jar" ]; then
    gate "app APK builds (app/build.sh)" "APP BUILD: PASS" sh app/build.sh "$BUILD/app"
  else
    say "skip  app APK build: no NDK/SDK under $APP_SDK (the device path was not built)"
    skipped="$skipped; app APK build"
  fi

  # 3. REA toolset drift. The catalog is host-specific, so "cannot check here" is
  #    reported as skipped, never as green — that distinction is the point.
  t0=$(date +%s)
  rea_out=$(python3 tools/rea-vibe-config.py --check 2>&1)
  rea_code=$?
  took "REA drift" "$t0"
  case "$rea_out" in
    *"missing REA catalog"*)
      say "skip  REA toolset drift (REA not installed on this host)"
      skipped="$skipped; REA toolset drift"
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

  # 4. The ROM stage (tests/rom/run.sh): the real program's 60 frames, the accepted goldens and
  #    the run checks, with the owner's ROM; without it every part is a named skip.
  gate "ROM stage (tests/rom/run.sh)" "ROM STAGE: " sh tests/rom/run.sh
fi

say "time  $MODE stage: $(( $(date +%s) - t_stage )) s (${times#, })"
if [ "$fail" -ne 0 ]; then
  say "PREFLIGHT: FAIL"
  exit 1
fi
if [ "$MODE" = fast ]; then
  # The fast stage covers only its areas, and never the APK, the REA drift or the ROM stage.
  notrun=""
  for a in $(sh tools/test-areas.sh --all); do
    case " $areas " in *" $a "*) ;; *) notrun="$notrun $a" ;; esac
  done
  [ -z "$notrun" ] || skipped="; test areas${notrun}$skipped"
  skipped="$skipped; the full stage's APK, REA drift and ROM stage"
fi
if [ -n "$skipped" ]; then
  say "PREFLIGHT: PASS (skipped: ${skipped#; } — not checked, not green)"
else
  say "PREFLIGHT: PASS"
fi
