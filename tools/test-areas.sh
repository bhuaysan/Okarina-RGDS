#!/bin/sh
# Which test areas (tests/<area>/run.sh) a change needs: the fast stage's selection.
#
# Usage: <paths, one per line> | sh tools/test-areas.sh        (sh tools/test-areas.sh --all: every area)
# Prints the areas on one line, in tests/run.sh's order. The docs area (CI wiring, HLE status) is
# cheap and always in it.
#
# It fails safe: a path no rule below names runs every area, and so does a change to the gate
# itself (the driver, the prelude, preflight, the hooks, this file, the build). A rule lists every
# area that reads the path, not only the one named after it: runtime/pica is replayed by the
# guest's tests and linked into the app's.
set -eu
ALL="romtool pica docs app builder builder-apk guest guest64 boundary tools"  # tests/run.sh's order (tests/tools checks)
case "${1:-}" in
  --all) echo "$ALL"; exit 0 ;;
  "") ;;
  *) echo "usage: sh tools/test-areas.sh [--all] <paths" >&2; exit 2 ;;
esac

sel=" docs "
add() { for a in "$@"; do case "$sel" in *" $a "*) ;; *) sel="$sel$a " ;; esac; done; }
everything=0
while IFS= read -r p || [ -n "$p" ]; do
  [ -n "$p" ] || continue
  case "$p" in
    tests/run.sh|tests/lib.sh|tools/preflight.sh|tools/install-hooks.sh|tools/test-areas.sh|\
    CMakeLists.txt|.github/*) everything=1 ;;
    tests/rom/*) ;;  # the ROM stage: the full stage only (it needs the owner's ROM)
    romtool/*|tests/fixtures/*) add romtool builder ;;  # tests/builder runs romtool on make_fixture's images
    tests/romtool/*|tests/elf-symtab.py) add romtool ;;
    runtime/pica/*|tests/pica/*|tools/gen-pica-names.py) add pica guest app ;;
    runtime/guest64/*|tests/guest64/*|tools/build-guest64.sh) add guest64 ;;
    tools/run-guest.sh) add guest guest64 tools ;;  # round 133: tests/tools runs it under a pty
    tests/guest/t_threads_handover.c) add guest guest64 tools ;;  # tests/tools builds and runs it
    runtime/guest/*|runtime/hle/*|tests/guest/*|tools/build-guest.sh|\
    tools/trace-diff.py|tools/azahar-svctrace.py|\
    tests/capture-*.py) add guest guest64 ;;  # guest64 is built from the same sources, against the 32-bit guest
    runtime/shared/*) add boundary guest guest64 app pica ;;
    tests/boundary/*) add boundary guest ;;
    tools/linux/play.sh) add app tools ;;  # tests/tools/boss-check.py runs its state command
    app/*|tests/app/*|tools/linux/*) add app ;;  # tools/linux: okarina-linux cross-build, checked in tests/app
    builder/*) add builder builder-apk ;;  # tests/builder-apk compares the Java core with it
    tests/builder/*) add builder ;;
    builder-apk/*|tests/builder-apk/*) add builder-apk ;;
    tests/tools/*|tools/device-suite.sh|tools/device-runall.sh) add tools ;;
    tools/perf-attribute.py) add app tools ;;  # round 151: tests/app reads the app's lines with it
    tools/shader-cache.sh) add tools ;;  # tests/tools/shader-cache-check.sh, a fake adb
    tools/scene-sweep.py) add tools ;;  # tests/tools/scene-sweep-check.py, synthetic inputs
    tools/shader-usage.py) add tools ;;  # tests/tools/shader-usage-check.py, synthetic inputs
    tools/boss.py) add tools ;;  # tests/tools/boss-check.py, a fake device
    tools/room-state.py) add tools ;;  # tests/tools/room-state-check.py, synthetic inputs
    tools/material-sweep.py|tools/material-judge.cpp) add tools ;;  # tests/tools/material-sweep-check.py
    tools/ctxb-decode.cpp|tools/extract-ui-assets.py) add tools ;;  # tests/tools/ctxb-decode-check.py
    docs/perf.md) add app tools ;;  # tools/perf-attribute.py reads its profiles: tests/app and tests/tools run it
    docs/assumptions.md) ;;  # tests/rom/checks/image-swp-words.sh reads row A32: the ROM stage (not docs only)
    docs/input/*) add guest app ;;
    docs/reference/*) add pica ;;
    docs/*|tests/docs/*|README.md|CLAUDE.md|.gitignore|LICENSE) ;;  # the docs area alone (always run)
    *) everything=1 ;;
  esac
done
if [ "$everything" -eq 1 ]; then
  echo "$ALL"
  exit 0
fi
out=""
for a in $ALL; do case "$sel" in *" $a "*) out="$out $a" ;; esac; done
echo "${out# }"
