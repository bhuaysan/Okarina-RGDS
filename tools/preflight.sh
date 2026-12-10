#!/bin/sh
# preflight — the one definition of "this repository is green", in two stages.
#
#   sh tools/preflight.sh          the full stage, before a merge (and in CI): the build (which
#                                  builds the guest, so a stale build/guest/guest cannot
#                                  survive), every test area, the guard, the app's APK, and
#                                  the ROM stage (tests/rom/run.sh: with the owner's ROM
#                                  present, else a named skip).
#   sh tools/preflight.sh --fast   the fast stage, per commit (the pre-commit hook): the build,
#                                  the guard, and the test areas the staged change touches
#                                  (tools/test-areas.sh; the docs gates always). FAST_PATHS=<file>
#                                  reads the changed paths from that file instead of the index.
#
# The gate stamp (full stage only): a full stage that passed is remembered for its code state, the
# index without its docs-only paths (tools/test-areas.sh --docs-only). A later full stage on the
# same code state runs only the build, the docs area and the guard, and its verdict says
# "reused". OOT_GATE_STAMP=off runs everything; OOT_GATE_STAMPS=<dir> moves the stamps (tests).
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
cd "$(dirname "$0")/.."

MODE=full
case "${1:-}" in
  --fast) MODE=fast ;;
  "") ;;
  *) echo "usage: sh tools/preflight.sh [--fast]"; exit 2 ;;
esac

# The full stage holds the machine-wide heavy lock (tools/heavy.sh): parallel worktrees' full gates
# queue instead of slowing each other down. Inside a heavy.sh run (OOT_HEAVY_HELD=1) it runs at once.
if [ "$MODE" = full ] && [ "${OOT_HEAVY_HELD:-}" != 1 ]; then
  exec sh tools/heavy.sh sh tools/preflight.sh
fi

BUILD=${BUILD:-build}
fail=0
skipped=""  # "; name" per block that was not run, printed in the verdict
times=""    # ", label N s" per gate, printed in the stage's time line
t_stage=$(date +%s)

say() { printf '%s\n' "$*"; }

# 0. The gate stamp. A stamp names a code state that passed the full stage: the key is a hash of
#    the index's entries (mode, blob, path; `git ls-files -s`) without the paths the docs area
#    alone reads (tools/test-areas.sh --docs-only, the one definition of "docs only"). It is read
#    and written only when the index is the tree being gated: the work tree equals the index, no
#    untracked file, no unmerged path, no entry git would not compare (assume-unchanged,
#    skip-worktree), and no foreign index (GIT_INDEX_FILE). A merge in progress with everything
#    staged qualifies (the integrator's merge gate). The stamps live beside the repository's git
#    data, shared by every worktree and never in a work tree.
#    ASSUMPTION: within 7 days the full stage's verdict depends only on the tracked files; the
#    toolchain (cmake, the compilers, the NDK/SDK) and the ROM-side inputs under build/ (import,
#    reference, golden) are not in the key. Flips if a toolchain update or a new build/ input
#    turns a stamped code state red: then they join the key or the age shrinks.
STAMP_ALLOW="device goldens"  # the skips a stamped run may have had ("; "-separated, as in the verdict)
STAMP_MAX_AGE=$((7 * 24 * 3600))
stamp_key=""   # this tree's code state, when a stamp may be read or written
stamp_file=""
stamp_hit=""   # the stamp this run reuses
stamp_why=""   # why no stamp may be read or written
stamp_dir=""
# Every git call fails closed: a git that exits non-zero (a broken repository, a bare flag, a lock)
# or lists no file means no stamp is read or written, and the stage runs in full.
stamp_git() { # stamp_git <git args...>: stdout in $sl.o, or returns 1 with stamp_why
  git "$@" >"$sl.o" 2>"$sl.e"
  rc=$?
  [ "$rc" -ne 0 ] || return 0
  stamp_why="git failed: git $* exited $rc: $(head -n 1 "$sl.e")"
  return 1
}
stamp_state() { # sets stamp_key and stamp_dir, or returns 1 with stamp_why
  stamp_key=""
  if [ -n "${GIT_INDEX_FILE:-}" ]; then stamp_why="GIT_INDEX_FILE is set: not the tree's own index"; return 1; fi
  # AREA_LIST / AREA_ROOT run stub areas (tests/run.sh): their pass says nothing of this code state,
  # so only a stamp directory of the test's own (OOT_GATE_STAMPS) may hold it.
  if { [ -n "${AREA_LIST:-}" ] || [ -n "${AREA_ROOT:-}" ]; } && [ -z "${OOT_GATE_STAMPS:-}" ]; then
    stamp_why="stub areas"; return 1
  fi
  sl=$(mktemp) || { stamp_why="mktemp failed"; return 1; }
  stamp_compute
  r=$?
  rm -f "$sl" "$sl.o" "$sl.e" "$sl.ls" "$sl.docs"
  [ "$r" -eq 0 ] || stamp_key=""
  return "$r"
}
stamp_compute() {
  stamp_git rev-parse --is-inside-work-tree || return 1
  [ "$(cat "$sl.o")" = true ] || { stamp_why="not a git work tree"; return 1; }
  stamp_git ls-files --unmerged || return 1
  [ ! -s "$sl.o" ] || { stamp_why="unmerged paths"; return 1; }
  stamp_git ls-files -v || return 1
  ! grep -q '^[a-zS]' "$sl.o" || { stamp_why="assume-unchanged or skip-worktree entries"; return 1; }
  git diff --quiet >/dev/null 2>"$sl.e"
  rc=$?
  case "$rc" in
    0) ;;
    1) stamp_why="the work tree differs from the index"; return 1 ;;
    *) stamp_why="git failed: git diff --quiet exited $rc: $(head -n 1 "$sl.e")"; return 1 ;;
  esac
  stamp_git ls-files --others --exclude-standard || return 1
  [ ! -s "$sl.o" ] || { stamp_why="untracked files"; return 1; }
  # (a path git quotes, with a tab, quote or control character, matches no docs rule: in the key)
  stamp_git -c core.quotePath=false ls-files -s || return 1
  [ -s "$sl.o" ] || { stamp_why="git failed: git ls-files -s listed no file"; return 1; }
  mv "$sl.o" "$sl.ls"
  cut -f2- "$sl.ls" | sh tools/test-areas.sh --docs-only >"$sl.docs" ||
    { stamp_why="tools/test-areas.sh --docs-only failed"; return 1; }
  stamp_key=$(awk -v docs="$sl.docs" 'BEGIN { while ((getline l < docs) > 0) d[l] = 1 }
    { p = $0; sub(/^[^\t]*\t/, "", p); if (!(p in d)) print }' "$sl.ls" | sha256sum | cut -c1-64)
  [ "${#stamp_key}" -eq 64 ] || { stamp_why="the code state could not be computed"; return 1; }
  if [ -n "${OOT_GATE_STAMPS:-}" ]; then
    stamp_dir=$OOT_GATE_STAMPS
  else
    stamp_git rev-parse --path-format=absolute --git-common-dir || return 1
    common=$(cat "$sl.o")
    [ -d "$common" ] || { stamp_why="git failed: no git common dir ($common)"; return 1; }
    stamp_dir=$common/oot-gate-stamps
  fi
}
stamp_field() { sed -n "s/^$1=//p" "$stamp_file" | head -n 1; }
if [ "$MODE" = full ]; then
  if stamp_state; then
    stamp_file=$stamp_dir/$stamp_key
    short=$(printf '%.12s' "$stamp_key")
    if [ "${OOT_GATE_STAMP:-}" = off ]; then
      say "stamp: not used (OOT_GATE_STAMP=off)"
    elif [ -f "$stamp_file" ]; then
      s_epoch=$(stamp_field epoch)
      case "$s_epoch" in ''|*[!0-9]*) s_epoch=0 ;; esac
      if [ $(( $(date +%s) - s_epoch )) -gt "$STAMP_MAX_AGE" ]; then
        rm -f "$stamp_file"
        say "stamp: not used (code state $short: its stamp is older than 7 days or unreadable; deleted)"
      else
        stamp_hit=$stamp_file
        say "stamp: code state $short passed the full stage $(stamp_field date): build, docs area and guard only"
      fi
    else
      say "stamp: none for code state $short"
    fi
  else
    say "stamp: not used ($stamp_why)"
  fi
fi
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
if cmake --build "$BUILD" --parallel >"$log" 2>&1; then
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
#     needs are here, so a source missing from its build shows on the host, not on the device
#     (review 178). Without them it is named as skipped in the verdict, never silently green.
#     It only compiles and writes build/app/{apk,guest,...}, files no test reads, so it runs
#     beside the fixture tests (round 164, ROADMAP item 120); its verdict is read after them.
apk_run=0
if [ "$MODE" = full ] && [ -z "$stamp_hit" ]; then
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

# 2a'. The ROM stage (full stage only) runs beside the fixture tests too (round 166, item 120).
#     It writes its own stage directory ($BUILD/rom-stage-full via ROM_STAGE_DIR: the default
#     $BUILD/rom-stage is the one tests/tools' stub runs of tests/rom/run.sh use and clear) and
#     the unique $BUILD/golden-check.XXXXXX. It only reads $BUILD/guest/guest, pica-replay,
#     romtool, import, build/golden and build/reference, which the fixture areas never write
#     (they write under build/fixtures; the guest rebuild check builds on a copy there).
if [ "$MODE" = full ] && [ -z "$stamp_hit" ]; then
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
elif [ -n "$stamp_hit" ]; then
  gate "fixture tests, area docs (full stage reused)" "ROMTOOL TESTS: PASS" sh tests/run.sh docs
else
  gate "fixture tests (no ROM needed)" "ROMTOOL TESTS: PASS" sh tests/run.sh
fi
gate "repository guard" "GUARD: ok" sh tools/guard-repo.sh

if [ "$MODE" = full ] && [ -z "$stamp_hit" ]; then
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

time_line="time  $MODE stage: $(( $(date +%s) - t_stage )) s (${stamp_hit:+reused; }${times#, })"
say "$time_line"
if [ "$fail" -ne 0 ]; then
  # A failed run neither writes nor deletes a stamp: the same code state passed before, so a red
  # gate now is a flaky test or a changed toolchain, a finding of its own.
  if [ -n "$stamp_file" ] && [ -f "$stamp_file" ]; then
    say "stamp: kept: code state $short passed the full stage $(stamp_field date); this run failed (a finding, not a stamp matter)"
  fi
  say "PREFLIGHT: FAIL"
  exit 1
fi
if [ -n "$stamp_hit" ]; then
  say "ok:   full stage reused: code state $short, passed $(stamp_field date)"
  s_skipped=$(stamp_field skipped)
  [ -z "$s_skipped" ] || skipped="; $s_skipped$skipped"
  if [ -n "$skipped" ]; then
    say "PREFLIGHT: PASS (reused; skipped: ${skipped#; } — not checked, not green)"
  else
    say "PREFLIGHT: PASS (reused)"
  fi
  exit 0
fi
# Write the stamp: a full run of every gate passed with no skip beyond STAMP_ALLOW, and the code
# state is still the one computed at the start (nothing changed the tree while the gates ran).
if [ "$MODE" = full ] && [ -n "$stamp_key" ]; then
  beyond=""
  rest=$skipped
  while [ -n "$rest" ]; do
    rest=${rest#; }
    name=${rest%%; *}
    if [ "$name" = "$rest" ]; then rest=""; else rest="; ${rest#*; }"; fi
    case "; $STAMP_ALLOW; " in *"; $name; "*) ;; *) beyond="$beyond; $name" ;; esac
  done
  was=$stamp_key
  if [ -n "$beyond" ]; then
    say "stamp: not written (skipped beyond \"$STAMP_ALLOW\": ${beyond#; })"
  elif ! stamp_state; then
    say "stamp: not written (at the end: $stamp_why)"
  elif [ "$stamp_key" != "$was" ]; then
    say "stamp: not written (the code state changed while the gates ran)"
  elif mkdir -p "$stamp_dir" && s_tmp=$(mktemp "$stamp_dir/.tmp.XXXXXX") &&
       printf 'epoch=%s\ndate=%s\nskipped=%s\ntime=%s\n' "$(date +%s)" "$(date -u '+%Y-%m-%d %H:%M UTC')" \
         "${skipped#; }" "$time_line" >"$s_tmp" && mv -f "$s_tmp" "$stamp_file"; then
    say "stamp: written for code state $short"
  else
    rm -f "${s_tmp:-}"
    say "stamp: not written (could not write $stamp_dir)"
  fi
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
