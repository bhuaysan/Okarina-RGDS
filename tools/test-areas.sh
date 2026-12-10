#!/bin/sh
# Which test areas (tests/<area>/run.sh) a change needs: the fast stage's selection.
#
# Usage: <paths, one per line> | sh tools/test-areas.sh        (sh tools/test-areas.sh --all: every area)
# Prints the areas on one line, in tests/run.sh's order. The docs area (the cheap process gates:
# ROADMAP line cap, retros, learnings cap, ledger, CI wiring) is always in it.
#        <paths> | sh tools/test-areas.sh --docs-only
# Prints those of the paths that the docs line below claims (docs, tests/docs, .claude, the
# top-level texts): the docs area alone reads them. tools/preflight.sh leaves exactly these out
# of its gate stamp's code state, so this file stays the one definition of "docs only". A path
# of the ROM stage (tests/rom/*) selects no area either, but is not docs only: the full stage's
# ROM stage reads it.
#
# It fails safe: a path no rule below names runs every area, and so does a change to the gate
# itself (the driver, the prelude, preflight, the hooks, this file, the build). The frozen
# recompiler's tests (romtool cfg, the decoders, the differential) run only when recomp/ or
# romtool/ (where `romtool cfg` lives) or their fixtures changed. A rule lists every area that
# reads the path, not only the one named after it: runtime/pica is replayed by the guest's tests
# and linked into the app's.
set -eu
ALL="romtool recomp pica docs app builder builder-apk guest boundary tools"  # tests/run.sh's order (tests/tools checks)
mode=areas
case "${1:-}" in
  --all) echo "$ALL"; exit 0 ;;
  --docs-only) mode=docs-only ;;
  "") ;;
  *) echo "usage: sh tools/test-areas.sh [--all | --docs-only] <paths" >&2; exit 2 ;;
esac

sel=" docs "
add() { for a in "$@"; do case "$sel" in *" $a "*) ;; *) sel="$sel$a " ;; esac; done; }
everything=0
while IFS= read -r p || [ -n "$p" ]; do
  [ -n "$p" ] || continue
  docsonly=0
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
    docs/perf.md) add app tools ;;  # tools/perf-attribute.py reads its profiles: tests/app and tests/tools run it
    docs/assumptions.md) ;;  # tests/rom/checks/image-swp-words.sh reads row A32: the ROM stage (not docs only)
    docs/input/*) add guest app ;;
    docs/reference/*) add pica ;;
    docs/*|tests/docs/*|.claude/*|ROADMAP.md|AGENTS.md|PLAN.md|README.md) docsonly=1 ;;
    *) everything=1 ;;
  esac
  [ "$mode" != docs-only ] || [ "$docsonly" -eq 0 ] || printf '%s\n' "$p"
done
[ "$mode" != docs-only ] || exit 0
if [ "$everything" -eq 1 ]; then
  echo "$ALL"
  exit 0
fi
out=""
for a in $ALL; do case "$sel" in *" $a "*) out="$out $a" ;; esac; done
echo "${out# }"
