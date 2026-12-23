#!/bin/sh
# preflight — the one definition of "this repository is green", in two stages.
#
#   sh tools/preflight.sh          the full stage, before a merge (and in CI): the build (which
#                                  builds the guest, so a stale build/guest/guest cannot
#                                  survive), every test area, both guards, the app's APK, and
#                                  the ROM stage (tests/rom/run.sh: with the owner's ROM
#                                  present, else a named skip).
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
# Run it from a terminal or CI, not under nohup: an ignored SIGHUP is inherited by the guest and the
# 9 SIGHUP timing cases (tests/guest, tests/tools) then fail.
#
# Exit: 0 green · 1 a gate failed · 2 a prerequisite is missing or a wrong argument.
set -u
# Local hooks and manual runs share the same limit. CI keeps its existing parallelism.
if [ -z "${CI:-}" ] && [ "${PREFLIGHT_CPUS:-4}" != 0 ] && [ -z "${_PREFLIGHT_STARTED:-}" ]; then
  export _PREFLIGHT_STARTED=1
  exec python3 "$(dirname "$0")/preflight-cpus.py" sh "$0" "$@"
fi
unset _PREFLIGHT_STARTED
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
  gate_eval "$label" "$want" "$code" "$out"
}

gate_eval() { # gate_eval <label> <expected verdict substring> <exit code> <output>
  label=$1
  want=$2
  code=$3
  out=$4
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
    # The fixture tests' time per area (tests/run.sh), so the slowest is visible here.
    printf '%s\n' "$out" | grep '^time  area ' | sed 's/^/      /' || true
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
if cmake --build "$BUILD" --parallel "$(sh tools/jobs.sh)" >"$log" 2>&1; then
  say "ok:   build ($BUILD)"
else
  say "FAIL: build"
  sed 's/^/      /' "$log"
  fail=1
fi
took build "$t0"
GUEST_CXX=${ANDROID_NDK:-$HOME/Tools/android-sdk/ndk/27.2.12479018}/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi34-clang++
if [ ! -x "$GUEST_CXX" ]; then
  say "skip  guest build: no NDK compiler at $GUEST_CXX ($BUILD/guest/guest was not built)"
  skipped="$skipped; guest build"
elif [ "$fail" -eq 0 ] && [ ! -x "$BUILD/guest/guest" ]; then
  say "FAIL: the build has the NDK but did not build $BUILD/guest/guest (CMakeLists.txt target guest)"
  fail=1
fi

# 2a. The device path: the app's APK (app/build.sh) is part of the full gate when the SDK and NDK it
#     needs are here, so a source missing from its build shows on the host, not on the device.
#     Without them it is named as skipped in the verdict, never silently green.
#     It only compiles and writes build/app/{apk,guest,...}, files no test reads, so it runs
#     beside the fixture tests; its verdict is read after them.
apk_run=0
if [ "$MODE" = full ]; then
  APP_SDK=${ANDROID_SDK:-$HOME/Tools/android-sdk}
  if [ -x "$APP_SDK/ndk/27.2.12479018/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android34-clang++" ] &&
     [ -x "$APP_SDK/build-tools/35.0.0/aapt2" ] && [ -f "$APP_SDK/platforms/android-34/android.jar" ]; then
    apk_run=1
    apk_t0=$(date +%s)
    apk_out=$(mktemp)
    trap 'rm -f "$log" "$apk_out" "$apk_out.rc"' EXIT
    { sh app/build.sh "$BUILD/app" >"$apk_out" 2>&1; echo "$?" >"$apk_out.rc"; } &
  else
    say "skip  app APK build: no NDK/SDK under $APP_SDK (the device path was not built)"
    skipped="$skipped; app APK build"
  fi
fi

# 2a'. The ROM stage (full stage only) runs beside the fixture tests too.
#     It writes its own stage directory ($BUILD/rom-stage-full via ROM_STAGE_DIR: the default
#     $BUILD/rom-stage is the one tests/tools' stub runs of tests/rom/run.sh use and clear) and
#     the unique $BUILD/golden-check.XXXXXX. It only reads $BUILD/guest/guest, pica-replay,
#     romtool, import, build/golden and build/reference, which the fixture areas never write
#     (they write under build/fixtures; the guest rebuild check builds on a copy there).
if [ "$MODE" = full ]; then
  rom_t0=$(date +%s)
  rom_out=$(mktemp)
  trap 'rm -f "$log" "${apk_out:-}" "${apk_out:-}.rc" "$rom_out" "$rom_out.rc"' EXIT
  { ROM_STAGE_DIR="$BUILD/rom-stage-full" sh tests/rom/run.sh >"$rom_out" 2>&1; echo "$?" >"$rom_out.rc"; } &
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
  gate "repository history" "HISTORY GUARD: ok" sh tools/guard-repo.sh --history

  # 2b. The APK build's verdict (started before the fixture tests).
  if [ "$apk_run" -eq 1 ]; then
    while [ ! -e "$apk_out.rc" ]; do sleep 0.2; done
    took "app APK builds (app/build.sh)" "$apk_t0"
    apk_code=$(cat "$apk_out.rc")
    if [ "$apk_code" -ne 0 ]; then
      say "FAIL: app APK builds (app/build.sh) (exit $apk_code)"
      sed 's/^/      /' "$apk_out"
      fail=1
    elif ! grep -qF -- "APP BUILD: PASS" "$apk_out"; then
      say "FAIL: app APK builds (app/build.sh) ran but never printed \"APP BUILD: PASS\""
      fail=1
    else
      say "ok:   app APK builds (app/build.sh)"
    fi
  fi

  # 3. The ROM stage (tests/rom/run.sh): the real program's 60 frames, the accepted goldens and
  #    the run checks, with the owner's ROM; without it every part is a named skip.
  #    Started before the fixture tests (2a'); its verdict is read here.
  while [ ! -e "$rom_out.rc" ]; do sleep 0.2; done
  took "ROM stage (tests/rom/run.sh)" "$rom_t0"
  gate_eval "ROM stage (tests/rom/run.sh)" "ROM STAGE: " "$(cat "$rom_out.rc")" "$(cat "$rom_out")"
fi

say "time  $MODE stage: $(( $(date +%s) - t_stage )) s (${times#, })"
if [ "$fail" -ne 0 ]; then
  say "PREFLIGHT: FAIL"
  exit 1
fi
if [ "$MODE" = fast ]; then
  # The fast stage covers only its areas, and never the APK or the ROM stage.
  notrun=""
  for a in $(sh tools/test-areas.sh --all); do
    case " $areas " in *" $a "*) ;; *) notrun="$notrun $a" ;; esac
  done
  [ -z "$notrun" ] || skipped="; test areas${notrun}$skipped"
  skipped="$skipped; the full stage's APK and ROM stage"
fi
if [ -n "$skipped" ]; then
  say "PREFLIGHT: PASS (skipped: ${skipped#; } — not checked, not green)"
else
  say "PREFLIGHT: PASS"
fi
