#!/bin/sh
# Which test areas (tests/<area>/run.sh) a change needs: the fast stage's selection.
#
# Usage: <paths, one per line> | sh tools/test-areas.sh        (sh tools/test-areas.sh --all: every area)
# Prints the areas on one line, in tests/run.sh's order. The docs area (the cheap process gates:
# ROADMAP line cap, retros, learnings cap, ledger, CI wiring) is always in it.
#
# It fails safe: a path no rule below names runs every area, and so does a change to the gate
# itself (the driver, the prelude, preflight, the hooks, this file, the build). The frozen
# recompiler's tests (romtool cfg, the decoders, the differential) run only when recomp/ or
# romtool/ (where `romtool cfg` lives) or their fixtures changed. A rule lists every area that
# reads the path, not only the one named after it: runtime/pica is replayed by the guest's tests
# and linked into the app's.
set -eu
ALL="romtool recomp pica docs app builder builder-apk guest boundary tools"  # tests/run.sh's order (tests/tools checks)
[ "${1:-}" != --all ] || { echo "$ALL"; exit 0; }

sel=" docs "
add() { for a in "$@"; do case "$sel" in *" $a "*) ;; *) sel="$sel$a " ;; esac; done; }
everything=0
while IFS= read -r p || [ -n "$p" ]; do
  [ -n "$p" ] || continue
  case "$p" in
    tests/run.sh|tests/lib.sh|tools/preflight.sh|tools/install-hooks.sh|tools/test-areas.sh|\
    CMakeLists.txt|.github/*) everything=1 ;;
    tests/rom/*) ;;  # the ROM stage: the full stage only (it needs the owner's ROM)
    recomp/*|tests/recomp/*|tests/cfg-check.py) add recomp ;;
    romtool/*|tests/fixtures/*) add romtool recomp builder ;;  # tests/builder runs romtool on make_fixture's images
    tests/romtool/*|tests/elf-symtab.py) add romtool ;;
    runtime/pica/*|tests/pica/*|tools/gen-pica-names.py) add pica guest app ;;
    tools/run-guest.sh) add guest tools ;;  # round 133: tests/tools runs it under a pty
    tests/guest/t_threads_handover.c) add guest tools ;;  # tests/tools builds and runs it
    runtime/guest/*|runtime/hle/*|tests/guest/*|tools/build-guest.sh|\
    tools/trace-diff.py|tools/azahar-svctrace.py|\
    tests/capture-*.py) add guest ;;
    runtime/shared/*) add boundary guest app pica ;;
    tests/boundary/*) add boundary guest ;;
    app/*|tests/app/*|tools/linux/*) add app ;;  # tools/linux: okarina-linux cross-build, checked in tests/app
    builder/*) add builder builder-apk ;;  # tests/builder-apk compares the Java core with it
    tests/builder/*) add builder ;;
    builder-apk/*|tests/builder-apk/*) add builder-apk ;;
    tests/tools/*|tools/device-suite.sh|tools/device-runall.sh|tools/device-accept.sh|tools/faultbench.*) add tools ;;
    tools/perf-attribute.py) add app tools ;;  # round 151: tests/app reads the app's lines with it
    tools/perf-check.sh) add tools ;;
    tools/heavy.sh) add tools ;;  # tests/tools runs it against a scratch lock
    tools/loop/*) add tools ;;  # tests/tools/loop-check.py runs the loop against a fake claude
    tools/scene-sweep.py) add tools ;;  # tests/tools/scene-sweep-check.py, synthetic inputs
    tools/room-state.py) add tools ;;  # tests/tools/room-state-check.py, synthetic inputs
    tools/region-match.py) add tools ;;  # tests/tools/region-match-check.py, synthetic ELFs
    tools/material-sweep.py|tools/material-judge.cpp) add tools ;;  # tests/tools/material-sweep-check.py
    tools/ctxb-decode.cpp|tools/extract-ui-assets.py) add tools ;;  # tests/tools/ctxb-decode-check.py
    docs/input/*) add guest app ;;
    docs/reference/*) add pica ;;
    docs/*|tests/docs/*|.claude/*|ROADMAP.md|AGENTS.md|PLAN.md|README.md) ;;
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
