#!/bin/sh
# tests/tools: the gate's stages (tools/preflight.sh, tools/test-areas.sh, hooks, driver).
# Run by tests/run.sh, or alone: sh tests/tools/run.sh
. "$(dirname "$0")/../lib.sh"

# The independent check scripts (each with its own directory under $FIX and its own output file)
# start here, at once, and are judged further down in the old order: bgwait <name> returns the
# check's exit code, its output is in $FIX/<name>.txt. A background job starts with SIGINT and
# SIGQUIT ignored, so each runs under env --default-signal (the pty and signal cases stay in the
# foreground). The gate-stamp and device-accept checks run whole, as one job each.
bgstart() { # bgstart <name> <command...>
  bg_name=$1; shift
  rm -f "$FIX/$bg_name.rc"
  ( bg_rc=0
    env --default-signal=INT,QUIT "$@" >"$FIX/$bg_name.txt" 2>&1 </dev/null || bg_rc=$?
    echo "$bg_rc" >"$FIX/$bg_name.rc.tmp"; mv "$FIX/$bg_name.rc.tmp" "$FIX/$bg_name.rc" ) &
}
bgwait() { # bgwait <name>: the job's exit code
  while [ ! -e "$FIX/$1.rc" ]; do sleep 0.1; done
  return "$(cat "$FIX/$1.rc")"
}
bgstart gate-stamp sh tests/tools/gate-stamp-check.sh "$FIX/gate-stamp"
bgstart device-accept sh tests/tools/device-accept-check.sh "$FIX/device-accept"
bgstart perf-tools python3 tests/tools/perf-tools-check.py "$FIX/perf-tools"
bgstart faultbench env FB_OUT="$FIX/faultbench" sh tools/faultbench.sh --host 256 1
bgstart device-measure sh tests/tools/device-measure-check.sh "$FIX/device-measure"
bgstart linux-measure sh tests/tools/linux-measure-check.sh "$FIX/linux-measure"
bgstart device-profile python3 tests/tools/device-profile-check.py "$FIX/device-profile"
bgstart replay-same python3 tests/tools/replay-same-check.py "$FIX/replay-same"
bgstart loop python3 tests/tools/loop-check.py "$FIX/loop"
bgstart loop-falsify python3 tests/tools/loop-falsify.py "$FIX/loop-falsify"
bgstart stop-inventory python3 tests/tools/stop-inventory-check.py "$FIX/stop-inventory"
bgstart stop-sweep python3 tests/tools/stop-sweep-check.py "$FIX/stop-sweep"
bgstart scene-sweep python3 tests/tools/scene-sweep-check.py "$FIX/scene-sweep"
bgstart room-state python3 tests/tools/room-state-check.py "$FIX/room-state"
bgstart region-match python3 tests/tools/region-match-check.py "$FIX/region-match"
bgstart material-sweep python3 tests/tools/material-sweep-check.py "$FIX/material-sweep"
bgstart ctxb-decode python3 tests/tools/ctxb-decode-check.py "$FIX/ctxb-decode"
bgstart site-render python3 tests/tools/site-render-check.py "$FIX/site-render"
bgstart site-release-json python3 tests/tools/site-release-json-check.py "$FIX/site-release-json"


# --- round 106 (docs/reviews/198): the gate's stages ----------------------------------------
# (1) The fast stage's selection (tools/test-areas.sh) fails safe: a path no rule names, or a
# change to the gate itself, runs every area; the frozen recompiler's tests run only for
# recomp/ or romtool/; the docs gates run always. Each case is the paths in, the areas out.
ta() { printf '%s\n' "$@" | sh tools/test-areas.sh; }
ALLA=$(sh tools/test-areas.sh --all)
ta_ok=1
ta_case() { # ta_case <want> <path...>
  w=$1; shift
  g=$(ta "$@")
  [ "$g" = "$w" ] || { ta_ok=0; echo "      [$*] -> [$g], want [$w]"; }
}
ta_case "$ALLA" "nowhere/new-file.txt"
ta_case "$ALLA" "runtime/hle/svc.cpp" "nowhere/new-file.txt"
ta_case "$ALLA" "tests/lib.sh"
ta_case "$ALLA" "tools/preflight.sh"
ta_case "$ALLA" "CMakeLists.txt"
ta_case "docs" "docs/reviews/198-round-106-staged-gate.md" "ROADMAP.md"
ta_case "docs" ""
ta_case "docs guest" "runtime/hle/svc.cpp"
ta_case "docs guest" "tools/build-guest.sh"
ta_case "docs guest tools" "tools/run-guest.sh"
ta_case "docs guest tools" "tests/guest/t_threads_handover.c"
ta_case "docs guest" "tests/guest/t_threads_other.c"
ta_case "docs tools" "tools/device-suite.sh" "tools/device-runall.sh"
ta_case "docs app tools" "tools/perf-attribute.py"
ta_case "docs tools" "tools/perf-check.sh"
ta_case "docs app tools" "docs/perf.md"  # tools/perf-attribute.py reads it: not docs only (round 290)
ta_case "docs" "docs/assumptions.md"  # its reader is the ROM stage, not an area
ta_case "docs tools" "tools/loop/loop.py" "tools/loop/start.sh"
ta_case "docs tools" "tools/scene-sweep.py"
ta_case "docs tools" "tools/material-sweep.py" "tools/material-judge.cpp"
ta_case "docs tools" "tools/faultbench.c" "tools/faultbench.sh"
ta_case "recomp docs" "recomp/isa.cpp"
ta_case "romtool recomp docs builder" "romtool/src/romtool.cpp"
ta_case "docs builder builder-apk" "builder/oot3d_builder/sign.py" "tests/builder/run.sh"
ta_case "docs builder" "tests/builder/run.sh"
ta_case "docs builder-apk" "builder-apk/src/dev/okarina/builder/V2Signer.java" "tests/builder-apk/run.sh"
ta_case "pica docs app guest" "runtime/pica/draw.cpp"
ta_case "pica docs app guest boundary" "runtime/shared/boundary.h"
ta_case "pica docs" "docs/reference/GPU_Internal Registers - 3dbrew.html"
if [ "$ta_ok" -eq 1 ]; then
  echo "ok:   the fast stage's area selection: unknown paths and gate files run everything, recomp only for recomp/ (27 cases)"
else
  echo "FAIL: tools/test-areas.sh selects the wrong areas"; fail=1
fi
# (2) The three lists of areas agree: tools/test-areas.sh, tests/run.sh, and the directories
# tests/<area>/run.sh (tests/rom is the ROM stage, not an area). An area added in one place only
# would never run in the fast stage, or never at all.
drv=$(sed -n 's/^ALL="\(.*\)"$/\1/p' tests/run.sh)
dirs=$(for d in tests/*/run.sh; do a=${d#tests/}; a=${a%/run.sh}; [ "$a" = rom ] || echo "$a"; done | sort | tr '\n' ' ')
sorted=$(printf '%s\n' $ALLA | sort | tr '\n' ' ')
if [ -n "$drv" ] && [ "$ALLA" = "$drv" ] && [ "$dirs" = "$sorted" ]; then
  echo "ok:   test-areas.sh, tests/run.sh and tests/*/run.sh name the same $(printf '%s\n' $ALLA | wc -l) areas"
else
  echo "FAIL: the areas differ: test-areas.sh [$ALLA], tests/run.sh [$drv], directories [$dirs]"; fail=1
fi
# (3) No tracked file of code or tests selects the docs gates alone: such a change would commit
# untested. (tests/docs is the docs area itself; tests/rom runs in the full stage only.)
nfile=0; bfile=""
for p in $(git ls-files runtime app builder-apk recomp romtool tests tools | grep -v '^tests/docs/\|^tests/rom/'); do
  nfile=$((nfile + 1))
  [ "$(ta "$p")" != docs ] || bfile="$bfile $p"
done
if [ -z "$bfile" ] && [ "$nfile" -gt 100 ]; then
  echo "ok:   every tracked file of code, tests and tools selects a test area beyond the docs gates ($nfile files)"
else
  echo "FAIL: these tracked files select only the docs gates ($nfile files looked at):$bfile"; fail=1
fi
# (4) The hooks: pre-commit runs the fast stage, pre-push the full one (the text install-hooks
# writes, printed instead of written: .git/hooks is shared by every worktree).
if sh tools/install-hooks.sh --print pre-commit | grep -qx 'exec sh tools/preflight.sh --fast' &&
   sh tools/install-hooks.sh --print pre-push | grep -qx 'exec sh tools/preflight.sh' &&
   ! sh tools/install-hooks.sh --print pre-merge >/dev/null 2>&1; then
  echo "ok:   the pre-commit hook runs preflight's fast stage, the pre-push hook its full stage"
else
  echo "FAIL: tools/install-hooks.sh does not write the two stages' hooks"; fail=1
fi
# (4a) The full stage's gate stamp (tests/tools/gate-stamp-check.sh, a scratch repository over stub
# areas): reuse on the same code state, a full run after any non-docs change, no read or write on
# a dirty tree, no stamp for a skip beyond the allowlist or a failed run, a hit that still fails,
# the age, the off switch, two worktrees. And its "docs only" is test-areas.sh's: the tracked paths
# --docs-only names select the docs area alone together, and the ROM stage's are not among them.
docsonly=$(git ls-files | sh tools/test-areas.sh --docs-only)
if [ "$(printf '%s\n' "$docsonly" | sh tools/test-areas.sh)" = docs ] && [ "$(printf '%s\n' "$docsonly" | wc -l)" -gt 100 ] &&
   [ -z "$(printf 'tests/rom/run.sh\nruntime/hle/svc.cpp\ndocs/input/x\n' | sh tools/test-areas.sh --docs-only)" ]; then
  echo "ok:   test-areas.sh --docs-only names $(printf '%s\n' "$docsonly" | wc -l) tracked paths, all selecting the docs area alone"
else
  echo "FAIL: test-areas.sh --docs-only names a path beyond the docs area, or too few"; fail=1
fi
if bgwait gate-stamp &&
   tail -n 1 "$FIX/gate-stamp.txt" | grep -q '^GATE STAMP CHECK: PASS [0-9]* cases$'; then
  echo "ok:   preflight's gate stamp: reuse, full run on code changes, dirty trees, skips, failures, age, off, worktrees: $(tail -n 1 "$FIX/gate-stamp.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the gate stamp check:"; grep -v '^ok:' "$FIX/gate-stamp.txt" | sed 's/^/      /' | tail -n 20; fail=1
fi
expect 1 "tests/run.sh refuses an area it does not have" sh tests/run.sh nosuch-area
case "$LAST_OUT" in
  *"FAIL: tests/run.sh: no area named 'nosuch-area'"*"ROMTOOL TESTS: FAIL"*) echo "ok:   the driver names the unknown area and fails" ;;
  *) echo "FAIL: the driver's answer to an unknown area: $LAST_OUT"; fail=1 ;;
esac
# (4b) The driver over stub areas (review 198's survivor: nothing exercised its verdict): an
# area that fails, an area that exits 0 without its verdict line, and an unknown area each end
# the gate non-zero with no PASS line; a passing area alone passes (the control).
DS=$FIX/driver-stubs; rm -rf "$DS"; mkdir -p "$DS/good" "$DS/bad" "$DS/silent"
printf 'echo "ok:   stub"\necho "AREA good: PASS"\n' >"$DS/good/run.sh"
printf 'echo "FAIL: stub"\nexit 1\n' >"$DS/bad/run.sh"
printf 'echo "ok:   stub"\n' >"$DS/silent/run.sh"
drv_ok=1
drv() { # drv <want exit> <want line> <area...>
  w=$1; l=$2; shift 2
  set +e
  o=$(AREA_ROOT="$DS" AREA_LIST="good bad silent" sh tests/run.sh "$@" 2>&1); c=$?
  set -e
  if [ "$c" -ne "$w" ] || ! printf '%s\n' "$o" | grep -qx "$l"; then
    drv_ok=0; echo "      [$*]: exit $c, want $w with [$l]"
  fi
  if [ "$w" -ne 0 ] && printf '%s\n' "$o" | grep -q 'TESTS: PASS'; then
    drv_ok=0; echo "      [$*]: a PASS line although an area failed"
  fi
}
drv 0 "ROMTOOL TESTS: PASS" good
drv 1 "ROMTOOL TESTS: FAIL" good bad
drv 1 "FAIL: $DS/bad/run.sh exited 1" bad good
drv 1 "FAIL: $DS/silent/run.sh exited 0 without its verdict line" good silent
drv 1 "FAIL: tests/run.sh: no area named 'nosuch' (areas: good bad silent)" good nosuch
if [ "$drv_ok" -eq 1 ]; then
  echo "ok:   the driver fails a failing area, an area without its verdict and an unknown area, with no PASS line"
else
  echo "FAIL: tests/run.sh's verdict over stub areas"; fail=1
fi
# (4c) The fast stage takes its areas from the mapping: preflight --fast over a docs-only change
# (FAST_PATHS) runs the docs area alone and names every other area as not run.
printf 'docs/reviews/README.md\n' >"$FIX/fast-docs.paths"
expect 0 "preflight --fast over a docs-only change" env FAST_PATHS="$FIX/fast-docs.paths" sh tools/preflight.sh --fast
case "$LAST_OUT" in
  *"ok:   fixture tests, areas: docs"*"time  fast stage: "*"PREFLIGHT: PASS (skipped: test areas romtool recomp pica app builder builder-apk guest boundary tools;"*"the full stage's APK and ROM stage"*)
    echo "ok:   the fast stage runs the mapped areas and names the rest as not run" ;;
  *) echo "FAIL: preflight --fast over a docs-only change:"; printf '%s\n' "$LAST_OUT" | grep -v '^ok:' | sed 's/^/      /'; fail=1 ;;
esac
# (5) The ROM stage's run checks (ROADMAP item 79), without a ROM: a check passes only when it
# exits 0 and its last line is its `# expect:` line; a wrong line, a failed exit and a check
# with no expectation each fail the stage.
RC=$FIX/romchecks; rm -rf "$RC"; mkdir -p "$RC/ok" "$RC/bad"
printf '# expect: count 3\necho noise\necho "count 3"\n' >"$RC/ok/pass.sh"
printf '# expect: count 3\necho "count 4"\n' >"$RC/bad/wrong.sh"
printf '# expect: count 3\necho "count 3"; exit 1\n' >"$RC/bad/exit.sh"
printf 'echo "count 3"\n' >"$RC/bad/noexpect.sh"
mkdir -p "$RC/skipdir"
printf '# expect: count 3\necho "skip no reference"\n' >"$RC/skipdir/skip.sh"
expect 0 "the ROM stage runs a check that prints its expected line" env ROM_CHECKS="$RC/ok" sh tests/rom/run.sh --checks-only
case "$LAST_OUT" in
  *"ok:   ROM check pass: count 3"*"ROM checks: 1 in"*"ROM STAGE: PASS"*) echo "ok:   the ROM stage names the check and its line" ;;
  *) echo "FAIL: the ROM stage's check output: $LAST_OUT"; fail=1 ;;
esac
expect 0 "the ROM stage names a check that skips itself" env ROM_CHECKS="$RC/skipdir" sh tests/rom/run.sh --checks-only
case "$LAST_OUT" in *"skip  ROM check skip: no reference"*"ROM STAGE: PASS"*) echo "ok:   a skipping check is a named skip, not a pass" ;; *) echo "FAIL: the skipping check: $LAST_OUT"; fail=1 ;; esac
expect 1 "the ROM stage fails a wrong line, a failed exit, a missing expectation" env ROM_CHECKS="$RC/bad" sh tests/rom/run.sh --checks-only
if [ "$(printf '%s\n' "$LAST_OUT" | grep -c '^FAIL: ROM check ')" -eq 3 ]; then
  echo "ok:   each of the three bad checks is its own FAIL line"
else
  echo "FAIL: the bad ROM checks: $LAST_OUT"; fail=1
fi


# (6) The picture comparison (ROADMAP item 81, tools/route-compare.sh), on synthetic images only:
# no ROM, no build/reference; Python's standard library only, so it always runs.
RCD=$FIX/route-compare; rm -rf "$RCD"; mkdir -p "$RCD/ref" "$RCD/ours" "$RCD/noisy" "$RCD/wrong"
rcp=0
python3 - "$RCD" <<'PY' || rcp=$?
import random
import struct
import sys
import zlib
sys.path.insert(0, 'tools')
import pngread
d = sys.argv[1]
W, H = 400, 240
ref = [bytes(v for x in range(W) for v in (x % 256, y % 256, (x + y) % 256)) for y in range(H)]
pngread.write_rgb(d + '/ref/shot.png', W, H, ref)
pngread.write_rgb(d + '/ours/top-7.png', W, H, ref)
rnd = random.Random(1)  # filtering noise: +-3 on every channel
noisy = [bytes(min(255, max(0, v + rnd.randint(-3, 3))) for v in r) for r in ref]
pngread.write_rgb(d + '/noisy/top-7.png', W, H, noisy)
wrong = []  # a real difference: a 24x16 region (x 40..63, y 32..47) wrong by 120
for y, r in enumerate(ref):
    r = bytearray(r)
    if 32 <= y < 48:
        for i in range(40 * 3, 64 * 3):
            r[i] = r[i] + 120 if r[i] < 128 else r[i] - 120
    wrong.append(bytes(r))
pngread.write_rgb(d + '/wrong/top-7.png', W, H, wrong)


def png(w, h, depth, colour, rows, extra=b''):
    def ch(k, b):
        return struct.pack('>I', len(b)) + k + b + struct.pack('>I', zlib.crc32(k + b) & 0xFFFFFFFF)
    raw = b''.join(b'\x00' + r for r in rows)
    return (b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, colour, 0, 0, 0)) +
            extra + ch(b'IDAT', zlib.compress(raw)) + ch(b'IEND', b''))


# the reader's other forms (the references are 1-bit, palette, gray and RGB files)
open(d + '/bit1.png', 'wb').write(png(10, 2, 1, 0, [bytes([0b10100000, 0b01000000])] * 2))
pl = bytes([255, 0, 0, 0, 0, 255])
plte = struct.pack('>I', 6) + b'PLTE' + pl + struct.pack('>I', zlib.crc32(b'PLTE' + pl) & 0xFFFFFFFF)
open(d + '/pal4.png', 'wb').write(png(3, 1, 4, 3, [bytes([0x01, 0x10])], plte))
w, h, r = pngread.read_rgb(d + '/bit1.png')
W_ = b'\xff\xff\xff'
bits = [r[0][i * 3:i * 3 + 3] == W_ for i in range(10)]
assert (w, h) == (10, 2) and bits == [True, False, True, False, False, False, False, False, False, True], bits
w, h, r = pngread.read_rgb(d + '/pal4.png')
assert (w, h) == (3, 1) and r[0] == bytes([255, 0, 0, 0, 0, 255, 0, 0, 255]), r[0]
PY
case "$rcp" in 0) echo "ok:   pngread reads 1-bit gray and 4-bit palette images" ;; *) echo "FAIL: pngread's other forms"; fail=1 ;; esac
printf 'a 7 top shot.png 8\n' >"$RCD/cp.txt"
rcc() { env CHECKPOINTS="$RCD/cp.txt" REF="$RCD/ref" OURS="$RCD/$1" sh tools/route-compare.sh synth; }
expect 0 "route-compare: an identical frame is END" rcc ours
case "$LAST_OUT" in *"
picture: END") echo "ok:   route-compare ends with exactly picture: END" ;; *) echo "FAIL: route-compare END line: $LAST_OUT"; fail=1 ;; esac
expect 0 "route-compare: filtering noise (+-3) is within tolerance" rcc noisy
expect 1 "route-compare: a wrong region is DIFF" rcc wrong
case "$LAST_OUT" in
  *"
picture: DIFF synth a max 120 at 40,32") echo "ok:   route-compare names the wrong block: max 120 at 40,32" ;;
  *) echo "FAIL: route-compare DIFF line: $LAST_OUT"; fail=1 ;;
esac
printf 'a 7 top missing.png 8\n' >"$RCD/cp-missing.txt"
expect 2 "route-compare: a missing reference is an ERROR, not END" env CHECKPOINTS="$RCD/cp-missing.txt" REF="$RCD/ref" OURS="$RCD/ours" sh tools/route-compare.sh synth
case "$LAST_OUT" in *"picture: ERROR checkpoint a"*) echo "ok:   route-compare names the failed checkpoint" ;; *) echo "FAIL: route-compare ERROR line: $LAST_OUT"; fail=1 ;; esac

# (6b) Round 149: a route started from a save (SAVE). No ROM and no game: a stand-in qemu-arm on
# PATH (tools/run-guest.sh runs the guest through it) ends with END only when its --save-dir holds
# the seed (a file and a link to it), then writes into that dir; a stand-in pica-replay writes the
# reference image as our frame. Two runs from one seed must each get a fresh copy, and the seed
# must stay byte- and time-identical. Without SAVE the same route must fail (no seed in the dir).
RCS_ROOT=$PWD; RCS=$(cd "$FIX" && pwd)/route-save; rm -rf "$RCS"; RCS_RCD=$(cd "$RCD" && pwd)
mkdir -p "$RCS/bin" "$RCS/b/guest" "$RCS/b/import" "$RCS/seed/savedata" "$RCS/other"
: >"$RCS/b/guest/guest"; : >"$RCS/b/import/code.elf"
printf 'seed 1\n' >"$RCS/seed/savedata/seed.bin"; ln -s seed.bin "$RCS/seed/savedata/link.bin"
find "$RCS/seed" -exec touch -h -d '@1000000000' {} +  # old times: any write makes them newer
: >"$RCS/marker"; cp -pR "$RCS/seed" "$RCS/pristine"
cat >"$RCS/bin/qemu-arm" <<'STUB'
#!/bin/sh
shift 2
while [ $# -gt 0 ]; do case $1 in --save-dir) d=$2; shift 2 ;; --capture) c=$2; shift 2 ;; *) shift ;; esac; done
echo "$d" >>"$RCS_LOG"
if [ "$(cat "$d/savedata/seed.bin" 2>/dev/null)" != "seed 1" ] || [ ! -L "$d/savedata/link.bin" ]; then
  echo "guest: STOP no seed in $d"; exit 3
fi
echo changed >"$d/savedata/seed.bin"; : >"$d/written.bin"
mkdir -p "$c"; echo "guest: END after 8 frames"; exit 4
STUB
cat >"$RCS/b/pica-replay" <<'STUB'
#!/bin/sh
[ "$1" = replay ] && [ -d "$2" ] && [ "$3" = 7 ] && cp "$RCS_SHOT" "$4" && cp "$RCS_SHOT" "$5"
STUB
chmod +x "$RCS/bin/qemu-arm" "$RCS/b/pica-replay"
rcs() { # rcs <SAVE or empty> [extra env...]: the synthetic route from the stand-ins
  s=$1; shift
  env PATH="$RCS/bin:$PATH" RCS_LOG="$RCS/log" RCS_SHOT="$RCS_RCD/ref/shot.png" SAVE="$s" \
    BUILD="$RCS/b" CHECKPOINTS="$RCS_RCD/cp.txt" REF="$RCS_RCD/ref" ROM=stub.bin:0:1 "$@" \
    sh "$RCS_ROOT/tools/route-compare.sh" synth
}
if unshare -Urpf true 2>/dev/null; then
  : >"$RCS/log"
  expect 0 "route-compare SAVE: a route started from the seed is END" rcs "$RCS/seed"
  r1=$LAST_OUT
  # the second run, from another directory with a relative SAVE (made absolute before the cd)
  set +e; r2=$(cd "$RCS" && rcs seed 2>&1); r2c=$?; set -e
  d1=$(sed -n 1p "$RCS/log"); d2=$(sed -n 2p "$RCS/log")
  if [ "$r2c" -eq 0 ] && [ "${r1##*
}" = "picture: END" ] && [ "${r2##*
}" = "picture: END" ] && [ "$(wc -l <"$RCS/log")" -eq 2 ] && [ -n "$d1" ] && [ "$d1" != "$d2" ] &&
     [ ! -e "$d1" ] && [ ! -e "$d2" ] && diff -r "$RCS/pristine" "$RCS/seed" >/dev/null &&
     [ -L "$RCS/seed/savedata/link.bin" ] && [ ! -e "$RCS/seed/written.bin" ] &&
     [ -z "$(find "$RCS/seed" -newer "$RCS/marker" 2>/dev/null)" ]; then
    echo "ok:   route-compare SAVE: two runs from one seed, each in a fresh copy (also a relative SAVE), the seed never written"
  else
    echo "FAIL: route-compare SAVE: [$r1] [$r2c $r2] dirs [$d1] [$d2]; seed: $(find "$RCS/seed" -newer "$RCS/marker" | tr '\n' ' ')"; fail=1
  fi
  # round 150 upkeep: the work dir (and so the save copy) is under BUILD, never in TMPDIR
  case "$d1" in
    "$RCS/b/route-compare."*/save) echo "ok:   route-compare keeps its work dir under BUILD, not /tmp" ;;
    *) echo "FAIL: route-compare work dir [$d1] is not under BUILD $RCS/b"; fail=1 ;;
  esac
  expect 2 "route-compare without SAVE: the stand-in finds no seed" rcs ""
  case "$LAST_OUT" in
    *"guest: STOP no seed in "*"picture: ERROR the guest ended with exit 3, not END after 8 frames (4)") echo "ok:   without SAVE the run starts from an empty save dir" ;;
    *) echo "FAIL: route-compare without SAVE: $LAST_OUT"; fail=1 ;;
  esac
else
  echo "skip: route-compare SAVE runs (no pid namespace here)"
fi
expect 2 "route-compare SAVE: a missing directory is an ERROR" rcs "$RCS/nosuch"
case "$LAST_OUT" in *"picture: ERROR SAVE $RCS/nosuch is not a directory") ;; *) echo "FAIL: route-compare SAVE missing: $LAST_OUT"; fail=1 ;; esac
expect 2 "route-compare SAVE: with OURS nothing runs, so it is an ERROR" rcs "$RCS/seed" OURS="$RCS_RCD/ours"
case "$LAST_OUT" in *"picture: ERROR SAVE needs a run of the real program, but OURS runs nothing") ;; *) echo "FAIL: route-compare SAVE with OURS: $LAST_OUT"; fail=1 ;; esac

# --- round 116 (findings, reviews 198/196/180): golden-check uses the build directory it is given
# (BUILD) for the guest and the ELF, and keeps its temporary files inside it, not in /tmp. No ROM,
# no game: a stub replay tool names where it was asked to write its probe image.
GCB=$FIX/gc-build
rm -rf "$GCB"; mkdir -p "$GCB/guest" "$GCB/import"
cat >"$GCB/pica-replay" <<'STUB'
#!/bin/sh
printf '%s\n' "$2" >"$(dirname "$0")/probe-path"
echo "pica-replay: GL_RENDERER stub"
STUB
chmod +x "$GCB/pica-replay"
expect 2 "golden-check: a build directory without a guest is an ERROR naming that guest" env BUILD="$GCB" sh tools/golden-check.sh "$FIX/no-golden"
case "$LAST_OUT" in
  *"golden: ERROR missing $GCB/guest/guest") echo "ok:   golden-check looks for the guest in the given BUILD, not in build/" ;;
  *) echo "FAIL: golden-check's guest lookup ignores BUILD: $LAST_OUT"; fail=1 ;;
esac
: >"$GCB/guest/guest"; : >"$GCB/import/code.elf"
expect 2 "golden-check: with the guest and ELF present it gets to the goldens" env BUILD="$GCB" sh tools/golden-check.sh "$FIX/no-golden"
case "$LAST_OUT" in
  *"golden: ERROR missing golden $FIX/no-golden/top-120.png") echo "ok:   golden-check takes the guest and the ELF from the given BUILD" ;;
  *) echo "FAIL: golden-check did not reach the goldens with BUILD=$GCB: $LAST_OUT"; fail=1 ;;
esac
# --- round 157: a kernel release alone in GL_RENDERER is not another renderer; another GPU is
GCR=$FIX/gc-renderer; rm -rf "$GCR"; mkdir -p "$GCR/build/guest" "$GCR/build/import" "$GCR/set"
: >"$GCR/build/guest/guest"; : >"$GCR/build/import/code.elf"
cat >"$GCR/build/pica-replay" <<'STUB'
#!/bin/sh
echo "pica-replay: GL_RENDERER AMD X (radeonsi, navi32, ACO, DRM 3.64, 7.3.6-200.fc44.x86_64)"
STUB
chmod +x "$GCR/build/pica-replay"
for f in 120 250 600; do : >"$GCR/set/top-$f.png"; : >"$GCR/set/bottom-$f.png"; done
echo "AMD X (radeonsi, navi32, ACO, DRM 3.64, 7.3.3-200.fc44.x86_64)" >"$GCR/set/renderer.txt"
expect 2 "golden-check: a set from another kernel release goes on past the renderer check" env BUILD="$GCR/build" ROM=/nonexistent sh tools/golden-check.sh "$GCR/set"
case "$LAST_OUT" in
  *"refusing to compare across renderers"*) echo "FAIL: golden-check refuses a set that differs only in the kernel release: $LAST_OUT"; fail=1 ;;
  *) echo "ok:   golden-check compares a set from another kernel release" ;;
esac
echo "AMD Y (radeonsi, navi31, ACO, DRM 3.64, 7.3.6-200.fc44.x86_64)" >"$GCR/set/renderer.txt"
expect 2 "golden-check: a set from another GPU is refused" env BUILD="$GCR/build" ROM=/nonexistent sh tools/golden-check.sh "$GCR/set"
case "$LAST_OUT" in
  *"refusing to compare across renderers"*) echo "ok:   golden-check still refuses another GPU" ;;
  *) echo "FAIL: golden-check compared across GPUs: $LAST_OUT"; fail=1 ;;
esac
rm -rf "$GCR"
case "$(cat "$GCB/probe-path" 2>/dev/null)" in
  "$GCB"/golden-check.*/probe.png) echo "ok:   golden-check keeps its temporary files under BUILD, not in /tmp" ;;
  *) echo "FAIL: golden-check's probe image is not under $GCB: $(cat "$GCB/probe-path" 2>/dev/null)"; fail=1 ;;
esac
[ -z "$(ls -d "$GCB"/golden-check.* 2>/dev/null)" ] &&
  echo "ok:   golden-check removes its temporary directory" ||
  { echo "FAIL: golden-check left a temporary directory in $GCB"; fail=1; }

# --- round 155: --device refuses a device set taken before D33 (frames 120/250/600, now +16).
GCD=$FIX/gc-device; rm -rf "$GCD"; mkdir -p "$GCD/set" "$GCD/dev"
echo stub >"$GCD/set/renderer.txt"
expect 2 "golden-check --device: a set without frames.txt is refused" sh tools/golden-check.sh --device "$GCD/dev" "$GCD/set"
case "$LAST_OUT" in
  "golden: ERROR the device set "*"pre-D33 frames 120/250/600"*) echo "ok:   --device names the stale frames in one ERROR line" ;;
  *) echo "FAIL: --device with a stale set: $LAST_OUT"; fail=1 ;;
esac
echo "shift 16" >"$GCD/set/frames.txt"
expect 2 "golden-check: --device with a current set goes on to its next check" env BUILD="$GCB" sh tools/golden-check.sh --device "$GCD/dev" "$GCD/set"
case "$LAST_OUT" in
  *"pre-D33"*) echo "FAIL: --device refuses a set marked shift 16: $LAST_OUT"; fail=1 ;;
  *) echo "ok:   a set marked shift 16 is not refused as stale" ;;
esac
# round 156: a shifted set holds its files under the frames they were taken at (136 266 616), and
# so does the frames-dir; synthetic 4x4 PNGs (never game frames).
gc_png() { # gc_png <file> <grey>: a 4x4 RGB image of one grey value
  python3 -c '
import struct, sys, zlib
g = int(sys.argv[2])
raw = b"".join(b"\0" + bytes([g, g, g]) * 4 for _ in range(4))
def ck(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
open(sys.argv[1], "wb").write(b"\x89PNG\r\n\x1a\n" + ck(b"IHDR", struct.pack(">IIBBBBB", 4, 4, 8, 2, 0, 0, 0)) + ck(b"IDAT", zlib.compress(raw)) + ck(b"IEND", b""))
' "$1" "$2"
}
GCS=$FIX/gc-shifted; rm -rf "$GCS"; mkdir -p "$GCS/set" "$GCS/dev" "$GCS/old"
echo "shift 16" >"$GCS/set/frames.txt"; echo stub >"$GCS/set/renderer.txt"
for f in 136 266 616; do for s in top bottom; do
  gc_png "$GCS/set/$f-$s-device.png" 90; gc_png "$GCS/dev/$f-$s-device.png" 90
done; done
for f in 120 250 600; do for s in top bottom; do gc_png "$GCS/old/$f-$s-device.png" 90; done; done
expect 0 "golden-check --device: a shifted set and frames named 136/266/616 compare" env BUILD="$GCB" PICA_REPLAY="$GCB/pica-replay" sh tools/golden-check.sh --device "$GCS/dev" "$GCS/set"
case "$LAST_OUT" in
  "golden: PASS 6 device images, max difference 0 "*) echo "ok:   --device compares the files named by the frames they were taken at" ;;
  *) echo "FAIL: --device with a shifted set: $LAST_OUT"; fail=1 ;;
esac
expect 2 "golden-check --device: frames named 120/250/600 are not the shifted frames" env BUILD="$GCB" PICA_REPLAY="$GCB/pica-replay" sh tools/golden-check.sh --device "$GCS/old" "$GCS/set"
case "$LAST_OUT" in
  "golden: ERROR missing "*"/136-top-device.png") echo "ok:   --device names the missing 136 frame" ;;
  *) echo "FAIL: --device with unshifted frame names: $LAST_OUT"; fail=1 ;;
esac
gc_png "$GCS/dev/266-bottom-device.png" 200
expect 1 "golden-check --device: a differing frame 266 is a FAIL" env BUILD="$GCB" PICA_REPLAY="$GCB/pica-replay" sh tools/golden-check.sh --device "$GCS/dev" "$GCS/set"
case "$LAST_OUT" in
  "golden: FAIL frame 266 bottom (device)"*) echo "ok:   --device names the differing frame by its taken-at number" ;;
  *) echo "FAIL: --device with a differing frame: $LAST_OUT"; fail=1 ;;
esac

# --- round 122 (findings, round 116's reviews 180-198) ----------------------------------------
# (a) Outside a git checkout golden-check prints its own error first: no git "fatal:" line before
# it. The script is copied into a tree git cannot see (the ceiling stops git's upward search).
GCN=$FIX/gc-nogit; rm -rf "$GCN"; mkdir -p "$GCN/tools"
cp tools/golden-check.sh "$GCN/tools/golden-check.sh"
expect 2 "golden-check: outside a git checkout it is an ERROR" env -u GIT_DIR -u GIT_WORK_TREE -u GIT_INDEX_FILE -u GIT_COMMON_DIR GIT_CEILING_DIRECTORIES="$(cd "$FIX" && pwd)" sh "$GCN/tools/golden-check.sh"
case "$LAST_OUT" in
  "golden: ERROR not a git checkout"*) echo "ok:   golden-check's own error comes first, with no git error before it" ;;
  *) echo "FAIL: golden-check outside git: $LAST_OUT"; fail=1 ;;
esac
# (b) The probe and each replay are processes of their own, so no GL context is shared between
# them. A stub tool logs "<subcommand> <pid>" and passes a whole run (goldens and capture given).
GCP=$FIX/gc-pids; rm -rf "$GCP"; mkdir -p "$GCP/b/guest" "$GCP/b/import" "$GCP/gold" "$GCP/cap"
cat >"$GCP/b/pica-replay" <<'STUB'
#!/bin/sh
echo "$1 $$" >>"$(dirname "$0")/calls"
case "$1" in
  clear) echo "pica-replay: GL_RENDERER stub" ;;
  replay) : >"$4"; : >"$5" ;;
  compare) echo "pica-replay: SAME max difference 0 (tolerance 0)" ;;
esac
STUB
chmod +x "$GCP/b/pica-replay"
: >"$GCP/b/guest/guest"; : >"$GCP/b/import/code.elf"; echo stub >"$GCP/gold/renderer.txt"
for f in 120 250 600; do : >"$GCP/gold/top-$f.png"; : >"$GCP/gold/bottom-$f.png"; done
gcpids() { # gcpids <script>: run it over the stub, print the verdict line
  rm -f "$GCP/b/calls"
  env BUILD="$GCP/b" sh "$1" "$GCP/gold" "$GCP/cap" 2>&1 | tail -n 1
}
gcpids_ok() { # the probe and the three replays: four different processes
  [ "$(gcpids "$1")" = "golden: PASS 6 images, max difference 0 (tolerance 0)" ] &&
    [ "$(grep -c '^clear \|^replay ' "$GCP/b/calls")" -eq 4 ] &&
    [ "$(grep '^clear \|^replay ' "$GCP/b/calls" | cut -d' ' -f2 | sort -u | wc -l)" -eq 4 ]
}
if gcpids_ok tools/golden-check.sh; then
  echo "ok:   golden-check runs its probe and each replay as a process of its own (no shared GL context)"
else
  echo "FAIL: golden-check's probe and replays share a process: $(cat "$GCP/b/calls" 2>/dev/null | tr '\n' ';')"; fail=1
fi

# (c) One PNG unfilter loop: tools/pngread.py's, which app/screen-check.py imports. A synthetic
# RGBA image whose rows use all five filter types, encoded here by its own filter code (not
# pngread's), is read back exactly by both, and screen-check names the one wrong pixel.
UFD=$FIX/unfilter; rm -rf "$UFD"; mkdir -p "$UFD"
ufp=0
python3 - "$UFD" <<'PY' || ufp=$?
import struct
import sys
import zlib
d = sys.argv[1]
W, H, BPP = 9, 10, 4
px = [bytes(((x * 29 + y * 7 + c * 61) * (y + 3)) % 256 for c in range(4)) for y in range(H) for x in range(W)]
rows = [b''.join(px[y * W:(y + 1) * W]) for y in range(H)]


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def filt(f, row, prev):
    out = bytearray()
    for i, v in enumerate(row):
        a = row[i - BPP] if i >= BPP else 0
        b = prev[i]
        c = prev[i - BPP] if i >= BPP else 0
        pr = (0, a, b, (a + b) // 2, paeth(a, b, c))[f]
        out.append((v - pr) & 0xFF)
    return bytes([f]) + bytes(out)


def png(path, rows):
    def ch(k, b):
        return struct.pack('>I', len(b)) + k + b + struct.pack('>I', zlib.crc32(k + b) & 0xFFFFFFFF)
    prev, raw = bytes(W * BPP), b''
    for y, r in enumerate(rows):
        raw += filt(y % 5, r, prev)
        prev = r
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 6, 0, 0, 0)) +
                           ch(b'IDAT', zlib.compress(raw)) + ch(b'IEND', b''))


png(d + '/a.png', rows)
bad = list(rows)
r = bytearray(bad[7]); r[5 * BPP + 1] ^= 0x08; bad[7] = bytes(r)
png(d + '/b.png', bad)
sys.path.insert(0, 'tools')
import pngread
w, h, got = pngread.read_rgb(d + '/a.png')
want = [b''.join(r[i:i + 3] for i in range(0, W * BPP, BPP)) for r in rows]
assert (w, h) == (W, H) and got == want, 'pngread differs from the encoder input'
PY
case "$ufp" in 0) echo "ok:   pngread unfilters all five filter types to the encoder's pixels" ;; *) echo "FAIL: pngread's unfilter over the five filter types"; fail=1 ;; esac
expect 0 "screen-check: an image equals itself" python3 app/screen-check.py "$UFD/a.png" "$UFD/a.png" 0 0 0
expect 1 "screen-check: one pixel off by 8 is a FAIL" python3 app/screen-check.py "$UFD/a.png" "$UFD/b.png" 0 0 5
case "$LAST_OUT" in
  *"SCREEN CHECK: FAIL max 8, 1 pixels past the tolerance 5 (allowed 0), first at 5,7") echo "ok:   screen-check reads the five filter types and names the wrong pixel (5,7)" ;;
  *) echo "FAIL: screen-check's verdict over the filtered image: $LAST_OUT"; fail=1 ;;
esac
if ! grep -q 'line\[i\] = (line\[i\] + ' app/screen-check.py && grep -q 'pngread.unfilter' app/screen-check.py; then
  echo "ok:   app/screen-check.py has no unfilter loop of its own, it calls pngread.unfilter"
else
  echo "FAIL: app/screen-check.py carries its own unfilter loop"; fail=1
fi

# Drift guard: per group, the option names tools/device-runall.sh passes to the guest equal those
# tests/guest/run-one.sh passes (its run() adds --title usa to every call). The one declared
# difference: c_* also gets --save-dir on the device (the host's default save directory is not
# writable there). RUNONE / RUNALL name the files, so a revert experiment can point at mutated copies.
dg_opts() { grep -o -e '--[a-z-]*' | sort -u | tr '\n' ' '; }
dg_ro=${RUNONE:-tests/guest/run-one.sh}; dg_ra=${RUNALL:-tools/device-runall.sh}
dg_ok=1; dg_n=0
for g in t s f c; do
  dg_n=$((dg_n+1))
  h=$( { grep -e '^run() .*--title usa' "$dg_ro"
         awk -v g="$g" '$0 ~ "^  " g "_[*]\\)" {on=1; next} /^  [a-z_]*[*]\)|^  [*]\)/ {on=0} on && /run / {print}' "$dg_ro"
         [ "$g" = c ] && echo '--save-dir'; } | dg_opts)
  d=$(grep -a '[.]/guest ' "$dg_ra" | grep -v '^#' | sed -n "${dg_n}p" | sed 's/[$]inp/--input-script/' | dg_opts)
  if [ -z "$h" ] || [ "$h" != "$d" ]; then echo "FAIL: group $g: host passes [$h] device passes [$d]"; dg_ok=0; fi
done
if [ $dg_ok = 1 ]; then
  echo "ok:   device-runall passes each group the option names run-one.sh passes (--title usa for all; c_* adds --save-dir)"
else fail=1; fi

# --- tools/device-suite.sh: the device run's lists come from the program sources -------------
# Synthetic sources and stand-in build files; each list line must be what tests/guest/run.sh
# would read from the same source, x_ is not staged, and a missing first line is refused.
DS=$(mktemp -d); mkdir -p "$DS/src" "$DS/b"
printf '// expect-stop: svc 0x99 unknown\n// save-fifo: fifo.bin\n' >"$DS/src/s_a.c"
printf '// frames: 7\n// romfs: tree\n' >"$DS/src/f_b.c"; printf '1 A\n' >"$DS/src/f_b.input"
printf '// frames: 3\n' >"$DS/src/f_c.c"
printf '// save-file: hello 1\n// save-link: link.bin\n' >"$DS/src/t_d.c"
printf '// vram\n' >"$DS/src/c_e.c"; printf '// fails\n' >"$DS/src/x_f.c"; printf '// needs the app\n' >"$DS/src/b_h.c"
printf '#include "x.h"\n' >"$DS/src/t_g.c"
for f in t_g.elf guest romfs.bin romfs-tree.bin romfs-tree.range s_a.elf f_b.elf f_c.elf t_d.elf c_e.elf; do : >"$DS/b/$f"; done
ds_out=$(SRC="$DS/src" sh tools/device-suite.sh "$DS/st" "$DS/b" 2>&1) || true
if [ "$ds_out" = "device-suite: STAGED $DS/st t 2 s 1 f 2 c 1 not-staged 2" ] &&
   [ "$(cat "$DS/st/expect.lst")" = "s_a|svc 0x99 unknown" ] &&
   [ "$(cat "$DS/st/frames.lst")" = "$(printf 'f_b|7|tree\nf_c|3|')" ] &&
   [ "$(cat "$DS/st/save.lst")" = "$(printf 't_d|hello 1|link.bin|\ns_a|||fifo.bin')" ] &&
   [ ! -e "$DS/st/title.lst" ] && [ "$(cat "$DS/st/nostage.lst")" = "$(printf 'b_h\nx_f')" ] &&
   [ -e "$DS/st/f_b.input" ] && [ -e "$DS/st/runall.sh" ] && [ ! -e "$DS/st/x_f.elf" ] && [ ! -e "$DS/st/b_h.elf" ] &&
   sh -n tools/device-runall.sh && ! grep -Eq 'grep +-[a-zA-Z]+ .*\\\|' tools/device-runall.sh; then
  echo "ok:   device-suite stages expect-stop, frames, romfs tree, save fixtures and inputs from the sources, counts b_ and x_ as not staged; runall uses no BRE alternation (toybox)"
else
  echo "FAIL: device-suite staging: $ds_out"; fail=1
fi
printf '// no stop line\n' >"$DS/src/s_a.c"
ds_rc=0; ds_out=$(SRC="$DS/src" sh tools/device-suite.sh "$DS/st2" "$DS/b" 2>&1) || ds_rc=$?
ds_rc2=0; ds_out2=$(SRC="$DS/src" sh tools/device-suite.sh "$DS/st" "$DS/b" 2>&1) || ds_rc2=$?
case "$ds_rc $ds_out|$ds_rc2 $ds_out2" in
  "2 device-suite: ERROR $DS/src/s_a.c has no first-line '// expect-stop: <text>'|2 device-suite: ERROR $DS/st exists; stage into a new directory")
    echo "ok:   device-suite refuses a program without its first line, and an existing stage directory" ;;
  *) echo "FAIL: device-suite refusals: [$ds_rc $ds_out] [$ds_rc2 $ds_out2]"; fail=1 ;;
esac
# tools/device-runall.sh's judging, over the stage above with a stand-in "guest" (a shell script,
# not the guest): each program's stand-in only succeeds when it got the arguments and save
# fixtures tests/guest/run.sh would give it, and t_bad prints PASS and FAIL in one run, which must
# count as a failed run (on the RG DS, toybox grep once let that pass).
printf '0x200:0x350\n' >"$DS/st/romfs-tree.range"; : >"$DS/st/t_bad.elf"
# One wrong-exit-code program per group, and an s_ program that prints PASS: each is otherwise
# right, so only the exit-code check (0/3/4/139) or the s_ "no PASS/FAIL" check can fail it.
: >"$DS/st/t_rc.elf"; : >"$DS/st/s_rc.elf"; : >"$DS/st/s_pass.elf"; : >"$DS/st/f_rc.elf"; : >"$DS/st/c_rc.elf"
printf 's_rc|svc 0x99 unknown\ns_pass|svc 0x99 unknown\n' >>"$DS/st/expect.lst"
printf 'f_rc|2|\n' >>"$DS/st/frames.lst"
# Round 149: one program per group that is right except that it never prints the seccomp line
# (each must fail and count seccomp=0/1), and t_tail, whose failing run's FAILRUN line must carry
# its last 6 lines without the "svc " trace lines.
for f in t_nosec s_nosec f_nosec c_nosec c_none c_two c_other t_tail; do : >"$DS/st/$f.elf"; done
printf 's_nosec|svc 0x99 unknown\n' >>"$DS/st/expect.lst"
printf 'f_nosec|2|\n' >>"$DS/st/frames.lst"
# s_in only succeed when handed their .input script (as hung s_apt_* did on the device).
: >"$DS/st/s_in.elf"; : >"$DS/st/s_in.input"; 
printf 's_in|svc 0x99 unknown\n' >>"$DS/st/expect.lst"
cat >"$DS/st/guest" <<'STUB'
#!/bin/sh
case $1 in *_nosec.elf) ;; *) echo "guest: net seccomp=on" ;; esac
case $1 in
  t_nosec.elf) echo "debug: PASS nosec"; exit 0 ;;
  s_nosec.elf) echo "guest: STOP svc 0x99 unknown"; exit 3 ;;
  f_nosec.elf) echo "debug: PASS nosec"; echo "guest: END after 2 frames"; exit 4 ;;
  c_nosec.elf) echo "debug: VRAM read"; echo "guest: STOP data abort at pc 0x00100010 (guest code), address 0x00000000, lr 0x00100004, thread slot 0 (SIGSEGV)"; kill -SEGV $$ ;;
  t_tail.elf) for k in 1 2 3 4 5 6 7 8; do echo "line $k"; echo "svc 0x0$k trace"; done; exit 5 ;;
  t_d.elf) [ "$(cat "$5/savedata/read.bin")" = "hello 1" ] && [ -L "$5/savedata/link.bin" ] && echo "debug: PASS d"; exit 0 ;;
  t_g.elf) [ "$*" = "t_g.elf --romfs romfs.bin:0x1000:0x1800 --save-dir $5 --title usa" ] && echo "debug: PASS g"; exit 0 ;;
  t_bad.elf) echo "debug: PASS bad"; echo "debug: FAIL t_bad.c:1"; exit 0 ;;
  s_a.elf) [ -p "$5/savedata/fifo.bin" ] && echo "guest: STOP svc 0x99 unknown"; exit 3 ;;
  f_b.elf) [ "$*" = "f_b.elf --romfs romfs-tree.bin:0x200:0x350 --save-dir $5 --frames 7 --input-script f_b.input --title usa" ] &&
           echo "debug: PASS b"; echo "guest: END after 7 frames"; exit 4 ;;
  f_c.elf) echo "debug: PASS c"; echo "guest: END after 3 frames"; exit 4 ;;
  c_e.elf) [ "$*" = "c_e.elf --save-dir $3 --title usa" ] && echo "debug: VRAM read"; echo "guest: STOP data abort at pc 0x00100010 (guest code), address 0x00000000, lr 0x00100004, thread slot 0 (SIGSEGV)"; kill -SEGV $$ ;;
  c_none.elf) echo "debug: VRAM read"; kill -SEGV $$ ;;
  c_two.elf) echo "debug: VRAM read"; echo "guest: STOP data abort at pc 0x00100010 (guest code), address 0x00000000, lr 0x00100004, thread slot 0 (SIGSEGV)"; echo "guest: STOP data abort at pc 0x00100010 (guest code), address 0x00000000, lr 0x00100004, thread slot 0 (SIGSEGV)"; kill -SEGV $$ ;;
  c_other.elf) echo "debug: VRAM read"; echo "guest: STOP svc 0x99 unknown"; kill -SEGV $$ ;;
  t_rc.elf) echo "debug: PASS rc"; exit 1 ;;
  s_in.elf) [ "$4" = "--save-dir" ] && [ "$6" = "--input-script" ] && [ "$7" = "s_in.input" ] && echo "guest: STOP svc 0x99 unknown"; exit 3 ;;
  s_rc.elf) echo "guest: STOP svc 0x99 unknown"; exit 4 ;;
  s_pass.elf) echo "guest: STOP svc 0x99 unknown"; echo "debug: PASS s"; exit 3 ;;
  f_rc.elf) echo "debug: PASS rc"; echo "guest: END after 2 frames"; exit 0 ;;
  c_rc.elf) echo "debug: VRAM read"; echo "guest: STOP data abort at pc 0x00100010 (guest code), address 0x00000000, lr 0x00100004, thread slot 0 (SIGSEGV)"; exit 1 ;;
esac
exit 1
STUB
chmod +x "$DS/st/guest"
REPS=1 sh "$DS/st/runall.sh" >/dev/null 2>&1 || true
ra_got=$(grep -E '^(T|S|F|C) |^DONE$' "$DS/st/rr.txt" 2>/dev/null | tr '\n' ';')
ra_want="T t_bad pass=0/1 seccomp=1/1;T t_d pass=1/1 seccomp=1/1;T t_g pass=1/1 seccomp=1/1;T t_nosec pass=0/1 seccomp=0/1;T t_rc pass=0/1 seccomp=1/1;T t_tail pass=0/1 seccomp=1/1;S s_a pass=1/1 seccomp=1/1;S s_rc pass=0/1 seccomp=1/1;S s_pass pass=0/1 seccomp=1/1;S s_nosec pass=0/1 seccomp=0/1;S s_in pass=1/1 seccomp=1/1;F f_b pass=1/1 seccomp=1/1;F f_c pass=1/1 seccomp=1/1;F f_rc pass=0/1 seccomp=1/1;F f_nosec pass=0/1 seccomp=0/1;C c_e killed=1/1 seccomp=1/1;C c_none killed=0/1 seccomp=1/1;C c_nosec killed=0/1 seccomp=0/1;C c_other killed=0/1 seccomp=1/1;C c_rc killed=0/1 seccomp=1/1;C c_two killed=0/1 seccomp=1/1;DONE;"
if [ "$ra_got" = "$ra_want" ]; then
  echo "ok:   device-runall judges t/s/f/c like the host suite (c: exactly one data abort line; none, two, or another STOP fails): fixtures, tree RomFS, input, FAIL beside PASS fails, no seccomp line fails"
else
  echo "FAIL: device-runall verdicts: [$ra_got]"; fail=1
fi
# Round 149: the FAILRUN lines. Exactly the failing runs have one (seccomp=off on the four
# without the line), and t_tail's is followed by its last 6 output lines, no svc trace lines.
ra_fr=$(grep '^FAILRUN ' "$DS/st/rr.txt" 2>/dev/null | cut -d' ' -f2-4 | sort | tr '\n' ';')
ra_frw="c_none run1 rc=139;c_nosec run1 rc=139;c_other run1 rc=139;c_rc run1 rc=1;c_two run1 rc=139;f_nosec run1 rc=4;f_rc run1 rc=0;s_nosec run1 rc=3;s_pass run1 rc=3;s_rc run1 rc=4;t_bad run1 rc=0;t_nosec run1 rc=0;t_rc run1 rc=1;t_tail run1 rc=5;"
ra_off=$(grep -c '^FAILRUN [a-z]_nosec run1 rc=[0-9]* seccomp=off' "$DS/st/rr.txt" 2>/dev/null || true)
ra_tail=$(sed -n '/^FAILRUN t_tail run1 rc=5 $/,/^T t_tail /p' "$DS/st/rr.txt" 2>/dev/null | tr '\n' ';')
if [ "$ra_fr" = "$ra_frw" ] && [ "$ra_off" -eq 4 ] &&
   [ "$(grep -c ' seccomp=off' "$DS/st/rr.txt")" -eq 4 ] &&
   [ "$ra_tail" = "FAILRUN t_tail run1 rc=5 ;line 3;line 4;line 5;line 6;line 7;line 8;T t_tail pass=0/1 seccomp=1/1;" ]; then
  echo "ok:   device-runall writes a FAILRUN line per failing run (seccomp=off without the line) with the run's last 6 lines, no svc trace"
else
  echo "FAIL: device-runall FAILRUN lines: [$ra_fr] seccomp=off $ra_off, t_tail [$ra_tail]"; fail=1
fi
rm -rf "$DS"

# --- round 289: tools/device-accept.sh against a fake adb, stub builds and a scratch checkout -------
# (tests/tools/device-accept-check.sh): PASS end to end, a 9/10 suite line, DONE missing, differing
# real logs, END read != published, a wrong depthcheck line, an existing run directory, a dirty tree
# and the 25-line cap.
if bgwait device-accept &&
   tail -n 1 "$FIX/device-accept.txt" | grep -q '^DEVICE ACCEPT CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/device-accept.sh against a fake adb: $(tail -n 1 "$FIX/device-accept.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the device-accept check:"; sed 's/^/      /' "$FIX/device-accept.txt" | tail -n 12; fail=1
fi

# --- round 133: tools/run-guest.sh under a pty -------------------------------------------------
# A terminal's ^C or hangup must end the guest, not only the tool beside it (timeout without
# --foreground makes its own process group, which the terminal never signals); the time limit
# must still end a hung guest. tests/tools/pty-intr.py, over tests/tools/hang.s (a guest that
# loops without end), once per case.
GUEST_NDK=${ANDROID_NDK:-$HOME/Tools/android-sdk/ndk/27.2.12479018}
PTY=$FIX/pty-intr; rm -rf "$PTY"; mkdir -p "$PTY"
if [ -x "$GUEST_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang" ] &&
   command -v qemu-arm >/dev/null 2>&1 && unshare -Urpf true 2>/dev/null; then
  PTY_GUEST=$PTY/guest
  if sh tools/build-guest.sh "$PTY" >"$PTY/build.txt" 2>&1 &&
     "$GUEST_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang" --target=armv6k-none-eabi -mfpu=vfp \
       -mfloat-abi=softfp -marm -nostdlib -static -fuse-ld=lld -Wl,-Ttext=0x100000,-n,--build-id=none \
       -Wl,-z,stack-size=0x4000 -o "$PTY/hang.elf" tests/tools/hang.s >>"$PTY/build.txt" 2>&1; then
    for c in intr hangup limit; do
      set +e
      timeout -s KILL 60 python3 tests/tools/pty-intr.py "$PTY/hang.elf" "$PTY_GUEST" "$c" >"$PTY/$c.txt" 2>&1; rc=$?
      set -e
      if [ "$rc" -eq 0 ] && grep -q "^PASS $c " "$PTY/$c.txt"; then
        echo "ok:   run-guest.sh under a pty, case $c: $(tail -n 1 "$PTY/$c.txt")"
      else
        echo "FAIL: run-guest.sh under a pty, case $c (exit $rc):"; sed 's/^/      /' "$PTY/$c.txt" | tail -n 5; fail=1
      fi
    done
  else
    echo "FAIL: the pty test's guest or hang program does not build:"; tail -n 5 "$PTY/build.txt"; fail=1
  fi
  # --- the guest's --lever <mask> (ROADMAP D39) and run-guest.sh's GUEST_LEVER ------------------
  # (tests/guest/run.sh was another round's): a mask is a decimal number of known lever bits
  # (runtime/hle/ipc.h kLeversKnown: none; bits 0 and 1 are retired, so 1, 2 and 3 are refused, and
  # so is 4, a bit no lever has), given once; GUEST_LEVER appends it to every run; a lever changes no line of the log (smoke.s with and without
  # --lever 0). The two runs that are compared get a --save-dir of their own: without one the guest
  # takes the default save directory's lock, and a run beside it (another worktree's gate) adds
  # "guest: FS waiting for another guest's lock on --save-dir" to one log (round 294).
  LV=$PTY/lever; mkdir -p "$LV/save-off" "$LV/save-zero"
  if "$GUEST_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang" --target=armv6k-none-eabi -mfpu=vfp \
       -mfloat-abi=softfp -marm -nostdlib -static -fuse-ld=lld -Wl,-Ttext=0x100000,-n,--build-id=none \
       -Wl,-z,stack-size=0x4000 -o "$LV/smoke.elf" tests/guest/smoke.s >"$LV/build.txt" 2>&1; then
    lv_ok=1
    for bad in x "" 1000000000 -1 1 2 3 4 4294967295; do
      set +e
      sh tools/run-guest.sh "$LV/smoke.elf" 30 "$PTY_GUEST" --lever "$bad" >"$LV/bad.txt" 2>&1; rc=$?
      set -e
      if [ "$rc" -ne 2 ] || ! grep -q '^guest: FAIL lever: ' "$LV/bad.txt" || grep -q '^guest: enter' "$LV/bad.txt"; then
        echo "      --lever '$bad': exit $rc, $(tail -n 1 "$LV/bad.txt")"; lv_ok=0
      fi
    done
    set +e
    sh tools/run-guest.sh "$LV/smoke.elf" 30 "$PTY_GUEST" --lever 0 --lever 0 >"$LV/twice.txt" 2>&1; r1=$?
    GUEST_LEVER=x sh tools/run-guest.sh "$LV/smoke.elf" 30 "$PTY_GUEST" >"$LV/env.txt" 2>&1; r2=$?
    sh tools/run-guest.sh "$LV/smoke.elf" 30 "$PTY_GUEST" --save-dir "$LV/save-off" >"$LV/off.txt" 2>&1; r3=$?
    GUEST_LEVER=0 sh tools/run-guest.sh "$LV/smoke.elf" 30 "$PTY_GUEST" --save-dir "$LV/save-zero" >"$LV/zero.txt" 2>&1; r4=$?
    set -e
    if [ "$lv_ok" -eq 1 ] && [ "$r1" -eq 2 ] && grep -q '^usage: guest <code.elf> .*\[--lever <mask>\]' "$LV/twice.txt" &&
       [ "$r2" -eq 2 ] && grep -q '^guest: FAIL lever: not a whole number from 0 to 999999999$' "$LV/env.txt" &&
       [ "$r3" -eq 0 ] && [ "$r4" -eq 0 ] && grep -q '^guest: EXIT ExitProcess$' "$LV/off.txt" &&
       cmp -s "$LV/off.txt" "$LV/zero.txt"; then
      echo "ok:   the guest's --lever: a bad or second mask refused, GUEST_LEVER passed on by run-guest.sh, --lever 0 changes no line of the log"
    else
      echo "FAIL: the guest's --lever (exit $r1 $r2 $r3 $r4):"; tail -n 2 "$LV/twice.txt" "$LV/env.txt" "$LV/zero.txt" | sed 's/^/      /'; fail=1
    fi
    # A hand-over wakes only the new owner (runtime/hle/threads.cpp): tests/guest/t_threads_handover.c,
    # built as tests/guest/build.sh builds a t_ program, passes and prints no "guest: hand-over:"
    # line (a woken non-owner; a lone spurious wake-up is harmless to the run, so the guest does
    # not call it FAIL, and the guest suite alone would not see it).
    if (cd tests/guest && "$GUEST_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang" --target=armv6k-none-eabi \
          -mfpu=vfp -mfloat-abi=softfp -marm -nostdlib -static -fuse-ld=lld -Wl,-Ttext=0x100000,-n,--build-id=none \
          -Wl,-N -Wl,-z,stack-size=0x4000 -O1 -ffreestanding -fno-builtin -Wall -Wextra -Werror \
          -o "$OLDPWD/$LV/t_threads_handover.elf" rt.s t_threads_handover.c rt_mem.c) >>"$LV/build.txt" 2>&1; then
      mkdir -p "$LV/save-ho"
      set +e
      sh tools/run-guest.sh "$LV/t_threads_handover.elf" 30 "$PTY_GUEST" --save-dir "$LV/save-ho" >"$LV/handover.txt" 2>&1; rc=$?
      set -e
      if [ "$rc" -eq 0 ] && grep -q '^debug: PASS threads_handover$' "$LV/handover.txt" &&
         ! grep -q 'FAIL\|STOP\|^guest: hand-over:' "$LV/handover.txt"; then
        echo "ok:   t_threads_handover: a hand-over wakes only the new owner (no guest: hand-over line)"
      else
        echo "FAIL: t_threads_handover (exit $rc):"; grep -a 'FAIL\|STOP\|PASS\|hand-over' "$LV/handover.txt" | sed 's/^/      /' | head -n 4; fail=1
      fi
    else
      echo "FAIL: t_threads_handover does not build:"; tail -n 5 "$LV/build.txt"; fail=1
    fi
    # Falsification 162: t_lever_handover's hand-overs come from events and the virtual clock's
    # wake times only. An owner chosen by an idle VBlank pair (idle_vblank) or an audio frame
    # (idle_audio), D33, takes the same single signal in hand_over(); these programs reach both
    # with guest threads blocked on them (t_clock_sleep_grid, t_wait_timeout_audio: timed waits
    # across both, D30), and must pass; since 5052d82 the one-owner wake is always on (--lever 1 is refused), so one run each.
    lv_ok=1
    for p in t_clock_sleep_grid t_gsp_vblank t_dsp_sleep_wake t_wait_timeout_audio t_wait_timeout_vblank t_threads; do
      if ! (cd tests/guest && "$GUEST_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang" --target=armv6k-none-eabi \
            -mfpu=vfp -mfloat-abi=softfp -marm -nostdlib -static -fuse-ld=lld -Wl,-Ttext=0x100000,-n,--build-id=none \
            -Wl,-N -Wl,-z,stack-size=0x4000 -O1 -ffreestanding -fno-builtin -Wall -Wextra -Werror \
            -o "$OLDPWD/$LV/$p.elf" rt.s "$p.c" rt_mem.c) >>"$LV/build.txt" 2>&1; then
        echo "      $p does not build: $(tail -n 1 "$LV/build.txt")"; lv_ok=0; continue
      fi
      for l in 0; do
        rm -rf "$LV/save-$p-$l"; mkdir -p "$LV/save-$p-$l"
        set +e
        sh tools/run-guest.sh "$LV/$p.elf" 30 "$PTY_GUEST" --save-dir "$LV/save-$p-$l" --lever "$l" >"$LV/$p-$l.txt" 2>&1; echo "$?" >"$LV/$p-$l.rc"
        set -e
      done
      if [ "$(cat "$LV/$p-0.rc")" -ne 0 ] || ! grep -aq '^debug: PASS ' "$LV/$p-0.txt" ||
         grep -aq 'FAIL\|STOP' "$LV/$p-0.txt"; then
        echo "      $p (exit $(cat "$LV/$p-0.rc")): $(grep -a 'FAIL\|STOP' "$LV/$p-0.txt" | head -n 1)"; lv_ok=0
      fi
    done
    if [ "$lv_ok" -eq 1 ]; then
      echo "ok:   lever bit 0: owners chosen by a VBlank pair, an audio frame or a timeout are woken - six programs pass with the one-owner wake"
    else
      echo "FAIL: lever bit 0 with VBlank, audio-frame and timeout hand-overs (falsification 162)"; fail=1
    fi
  else
    echo "FAIL: the --lever test's smoke program does not build:"; tail -n 5 "$LV/build.txt"; fail=1
  fi
else
  echo "skip: run-guest.sh under a pty and the guest's --lever (no NDK, qemu-arm or pid namespace here)"
fi

# --- round 151 (ROADMAP item 106): tools/perf-attribute.py on synthetic logs --------------------
# (tests/tools/perf-tools-check.py): END and SLOW by D31 - the worse screen, late by 2+, the
# silence, underruns only in load-pause seconds - the worst second and its largest stage of the
# app's and the guest's, a round-150 log by D31's stand-in, a window ended early, a bad profile
# and a log with no WINDOW line refused with no perf: line; perf-check.sh against a synthetic
# perf.md: same, worse, better, and the last row of the profile the one compared.
if bgwait perf-tools &&
   tail -n 1 "$FIX/perf-tools.txt" | grep -q '^PERF TOOLS CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/perf-attribute.py and tools/perf-check.sh on synthetic logs: $(tail -n 1 "$FIX/perf-tools.txt" | sed 's/.*PASS //')"
  grep '^skip ' "$FIX/perf-tools.txt" || true
else
  echo "FAIL: the perf tools' check:"; sed 's/^/      /' "$FIX/perf-tools.txt" | tail -n 12; fail=1
fi

# --- round 164 (ROADMAP item 107): tools/faultbench.c, the write fault's cost, on the host --------
# --host builds and runs it with the host's cc: the eight lines, each a positive number, and the
# faults it counted equal the pages it wrote (the program exits 2 otherwise).
if bgwait faultbench &&
   [ "$(grep -c '^faultbench: ' "$FIX/faultbench.txt")" = 9 ] &&
   awk '/^faultbench: (fault_|guard_|memcmp_)/ { if (!($3 > 0)) bad = 1; n++ } END { exit (bad || n != 8) }' "$FIX/faultbench.txt"; then
  echo "ok:   tools/faultbench.sh --host: eight positive timings, the faults counted as written"
else
  echo "FAIL: tools/faultbench.sh --host:"; sed 's/^/      /' "$FIX/faultbench.txt" | tail -n 12; fail=1
fi

# --- round 152 (ROADMAP item 112): tools/device-measure.sh against a fake adb ---------------------
# (tests/tools/device-measure-check.sh): one device found / none / two, force-stop, wake, unlock and
# stayon in order and the stayon restored at exit (also after a failed run and on TERM), the thermal
# wait passing and giving up, END ok pulling both files, FAIL marking the run failed, the retry, --apk.
if bgwait device-measure &&
   tail -n 1 "$FIX/device-measure.txt" | grep -q '^DEVICE MEASURE CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/device-measure.sh against a fake adb: $(tail -n 1 "$FIX/device-measure.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the device-measure check:"; sed 's/^/      /' "$FIX/device-measure.txt" | tail -n 12; fail=1
fi

# --- item 147 slice 2c (D63): tools/linux-measure.sh without a device -----------------------------
# (tests/tools/linux-measure-check.sh): its refusals by name and a scene's steps as --dry-run prints them.
if bgwait linux-measure &&
   tail -n 1 "$FIX/linux-measure.txt" | grep -q '^LINUX MEASURE CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/linux-measure.sh without a device: $(tail -n 1 "$FIX/linux-measure.txt" | sed 's/.*PASS //'): the refusals by name, a scene's steps over SSH in order with the device's state before and after the run (--dry-run), tools/linux-state.py's line"
else
  echo "FAIL: the linux-measure check:"; sed 's/^/      /' "$FIX/linux-measure.txt" | tail -n 12; fail=1
fi

# --- round 160 (ROADMAP item 116): tools/device-profile.sh and .py without a device -------------
# (tests/tools/device-profile-check.py): code.elf's symbols from an ELF32, the summary's buckets,
# shares, top list and counters per VBlank on synthetic samples, every missing input an ERROR line,
# the device watcher (fake logcat and simpleperf) attaching to the measured run's pid only, and the
# whole script against a fake adb.
if bgwait device-profile &&
   tail -n 1 "$FIX/device-profile.txt" | grep -q '^DEVICE PROFILE CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/device-profile.sh and .py on synthetic inputs: $(tail -n 1 "$FIX/device-profile.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the device-profile check:"; sed 's/^/      /' "$FIX/device-profile.txt" | tail -n 12; fail=1
fi

# --- round 161 (ROADMAP item 119, D38): tools/replay-same.sh on synthetic recordings --------------
# (tests/tools/replay-same-check.py): the same build is SAME; a pica-replay changed on purpose (a
# wrapper rewriting one frame's bottom screen) is EQUIVALENT for one channel by 3, DIFFERENT for one
# by 40 and for an 8x8 block by 8, and a missing capture or binary, an unknown ref, frames only one
# build shows and a stopped replay are ERROR (exit 3), never SAME.
if bgwait replay-same &&
   tail -n 1 "$FIX/replay-same.txt" | grep -q '^REPLAY SAME CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/replay-same.sh: SAME, EQUIVALENT, DIFFERENT, ERROR on synthetic recordings: $(tail -n 1 "$FIX/replay-same.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the replay-same check:"; sed 's/^/      /' "$FIX/replay-same.txt" | tail -n 12; fail=1
fi

# --- the task loop (tools/loop/loop.py) against a fake claude and a fake gate ------------------
# (tests/tools/loop-check.py): a task merged at once, one after a missed done-when, one blocked for a
# path outside files:, a seam merged with its falsifier's verdict and test, a usage limit resumed in
# the same session, a red gate and a gate without its verdict line aborting the merge, a falsifier
# blocker blocking; a finished package starts nothing, a STOP file ends the run, check refuses a
# broken package.
if bgwait loop &&
   tail -n 1 "$FIX/loop.txt" | grep -q '^LOOP CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/loop/loop.py: merge, retry, blocked, seam verdict, resume, red gate on a fake claude: $(tail -n 1 "$FIX/loop.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the loop check:"; sed 's/^/      /' "$FIX/loop.txt" | tail -n 12; fail=1
fi
# (tests/tools/loop-falsify.py): the guards the loop check leaves open - a rename out of a
# never-touched path, an untracked or uncommitted file done-when needs, runtime/shared/ named in
# files:, a falsifier commit outside files:, a verdict without its lines, a gate that prints PASS and
# exits 1, the main checkout on another branch, a run from outside the repository, an interrupted gate.
if bgwait loop-falsify &&
   tail -n 1 "$FIX/loop-falsify.txt" | grep -q '^LOOP FALSIFY: PASS [0-9]* cases$'; then
  echo "ok:   tools/loop/loop.py's guards on a fake claude: $(tail -n 1 "$FIX/loop-falsify.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the loop's guards:"; sed 's/^/      /' "$FIX/loop-falsify.txt" | tail -n 12; fail=1
fi

# --- tools/stop-inventory.py implemented (tests/tools/stop-inventory-check.py) -----------------
# The SVC, IPC command, service, PICA handler and expect-stop lines of a synthetic tree, line for
# line; an unknown make_table() statement or a missing file refused; every kind non-empty on the
# real tree.
if bgwait stop-inventory &&
   tail -n 1 "$FIX/stop-inventory.txt" | grep -q '^STOP INVENTORY CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/stop-inventory.py implemented: $(tail -n 1 "$FIX/stop-inventory.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the stop inventory check:"; sed 's/^/      /' "$FIX/stop-inventory.txt" | tail -n 12; fail=1
fi

# --- tools/stop-sweep.py static (tests/tools/stop-sweep-check.py) ------------------------------
# Synthetic objdump text against a synthetic inventory: an svc gap, an svc above 0xFF dropped, an
# unused todo, ipc headers via movw/movt, a literal and TLS+0x80, a store at another offset ignored,
# a known header; the real ELF's summary when build/import/code.elf exists.
if bgwait stop-sweep &&
   tail -n 1 "$FIX/stop-sweep.txt" | grep -q '^STOP SWEEP CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/stop-sweep.py static: $(tail -n 1 "$FIX/stop-sweep.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the stop sweep check:"; sed 's/^/      /' "$FIX/stop-sweep.txt" | tail -n 12; fail=1
fi

# --- tools/scene-sweep.py (tests/tools/scene-sweep-check.py, ROADMAP item 132 sweep a) ---------
# A synthetic ELF and savestate: each scene's first entrance from the entrance table, an image with
# another table refused, the play state found by its two entries, the patch writing exactly the
# trigger and the s16 entrance (a page the state did not store gets a record of its own), the
# report grouping a stop over its frame numbers.
if bgwait scene-sweep &&
   tail -n 1 "$FIX/scene-sweep.txt" | grep -q '^SCENE SWEEP CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/scene-sweep.py: $(tail -n 1 "$FIX/scene-sweep.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the scene sweep check:"; sed 's/^/      /' "$FIX/scene-sweep.txt" | tail -n 12; fail=1
fi

# --- tools/room-state.py (tests/tools/room-state-check.py): a savestate starting in a chosen room ---
# A synthetic ELF and savestate: the entrance and age written, exactly the loaded scene's record
# zeroed, the HID record script-free with its other fields kept, HIDANCHOR dropped, --scene's
# entrance, a HID record of another size refused; push against a fake adb.
if bgwait room-state &&
   tail -n 1 "$FIX/room-state.txt" | grep -q '^ROOM STATE CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/room-state.py: $(tail -n 1 "$FIX/room-state.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the room state check:"; sed 's/^/      /' "$FIX/room-state.txt" | tail -n 12; fail=1
fi

# --- tools/region-match.py (tests/tools/region-match-check.py, spike S38, ROADMAP item 145) -------
# Two synthetic ELFs, the target's code moved by 8 words: a site with a moved BL and a moved code
# literal found at +32, a site whose near words repeat found only at a wider window, an
# overwritten site absent, a table as data, a .bss address through its literals.
if bgwait region-match &&
   tail -n 1 "$FIX/region-match.txt" | grep -q '^REGION MATCH CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/region-match.py: $(tail -n 1 "$FIX/region-match.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the region match check:"; sed 's/^/      /' "$FIX/region-match.txt" | tail -n 12; fail=1
fi

# --- tools/material-sweep.py (tests/tools/material-sweep-check.py, ROADMAP item 132 sweep c) ------
# Synthetic models, loose, in a ZAR and in room .zsi files (mesh kinds 0 and 2): each material's
# register words as worked out by hand, each verdict as build/material-judge gives it through the
# renderer's own checks (OK, a SOURCE stop, the lighting-off refusal, BLEND_FUNC, UNDECODED), and
# the renderer override's words.
if bgwait material-sweep &&
   tail -n 1 "$FIX/material-sweep.txt" | grep -q '^MATERIAL SWEEP CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/material-sweep.py: $(tail -n 1 "$FIX/material-sweep.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the material sweep check:"; sed 's/^/      /' "$FIX/material-sweep.txt" | tail -n 12; fail=1
fi

# --- tools/ctxb-decode.cpp + tools/extract-ui-assets.py (tests/tools/ctxb-decode-check.py) ------
# Synthetic .ctxb files: texel values and tiled order through the renderer's decoder, the game's
# format map (a pair it does not list, or a size that is not one level, is refused), and the driver
# keeping ROM-derived output under build/.
if bgwait ctxb-decode &&
   tail -n 1 "$FIX/ctxb-decode.txt" | grep -q '^CTXB DECODE CHECK: PASS [0-9]* cases$'; then
  echo "ok:   tools/ctxb-decode: $(tail -n 1 "$FIX/ctxb-decode.txt" | sed 's/.*PASS //')"
else
  echo "FAIL: the ctxb decode check:"; sed 's/^/      /' "$FIX/ctxb-decode.txt" | tail -n 12; fail=1
fi

# tools/heavy.sh: one heavy run at a time. A second run waits for the first (it sees the first's
# last file), a nested run inside a held lock does not deadlock, the exit code passes through, and
# the full preflight takes the lock. A scratch lock file, never the machine's.
HV="$FIX/heavy"; rm -rf "$HV"; mkdir -p "$HV"
HL="$PWD/$HV/lock"
OOT_HEAVY_HELD= OOT_HEAVY_LOCK="$HL" sh tools/heavy.sh sh -c "touch '$HV/a'; sleep 2; touch '$HV/b'" &
hv_pid=$!
n=0; while [ ! -e "$HV/a" ] && [ $n -lt 100 ]; do sleep 0.1; n=$((n + 1)); done
hv_second=0
OOT_HEAVY_HELD= OOT_HEAVY_LOCK="$HL" timeout 30 sh tools/heavy.sh sh -c "test -e '$HV/b'" >"$HV/second.txt" 2>&1 || hv_second=$?
wait "$hv_pid" || true
hv_nested=0; hv_code=0
OOT_HEAVY_HELD= OOT_HEAVY_LOCK="$HL" timeout 10 sh tools/heavy.sh sh tools/heavy.sh true || hv_nested=$?
OOT_HEAVY_HELD= OOT_HEAVY_LOCK="$HL" sh tools/heavy.sh sh -c 'exit 3' || hv_code=$?
if [ -e "$HV/a" ] && [ "$hv_second" -eq 0 ] && grep -q '^heavy: waiting for the lock' "$HV/second.txt" &&
   [ "$hv_nested" -eq 0 ] && [ "$hv_code" -eq 3 ] &&
   grep -q '^  exec sh tools/heavy.sh sh tools/preflight.sh$' tools/preflight.sh; then
  echo "ok:   tools/heavy.sh: a second heavy run waits for the first, nested runs do not deadlock, exit codes pass, the full gate takes the lock"
else
  echo "FAIL: tools/heavy.sh (second $hv_second, nested $hv_nested, exit $hv_code):"
  sed 's/^/      /' "$HV/second.txt" 2>/dev/null | tail -n 6; fail=1
fi

# tools/loop/start.sh against a fake tmux: a package dir with a space and a dot starts one session
# named oot-loop-<name with both turned into ->, running loop.py on that package (the first version's
# `tr` range '_-\n' was invalid and ended the script before tmux).
LS="$FIX/loop-start"; rm -rf "$LS"; mkdir -p "$LS/bin" "$LS/my pkg.2/tasks"
printf -- '---\ntitle: t\nkind: plain\ndone-when: true\nfiles: src/*\n---\nDo it.\n' >"$LS/my pkg.2/tasks/001-t.md"
printf '#!/bin/sh\nprintf "%%s\\n" "$@" >>"%s/tmux.args"\n[ "$1" = has-session ] && exit 1\nexit 0\n' "$PWD/$LS" >"$LS/bin/tmux"
chmod +x "$LS/bin/tmux"
if PATH="$PWD/$LS/bin:$PATH" sh tools/loop/start.sh "$LS/my pkg.2" >"$LS/out.txt" 2>&1 &&
   grep -qx 'oot-loop-my-pkg-2' "$LS/tmux.args" && grep -q "loop.py run '.*/my pkg.2'" "$LS/tmux.args"; then
  echo "ok:   tools/loop/start.sh names the tmux session from the package and runs loop.py on it (fake tmux)"
else
  echo "FAIL: tools/loop/start.sh with a fake tmux:"; sed 's/^/      /' "$LS/out.txt" "$LS/tmux.args" 2>/dev/null | tail -n 12; fail=1
fi

# tools/site-render.py (item 159, the download page): a good release fills every value of
# site/index.html; a bad fact or a left-over sample value stops the render with nothing written.
if bgwait site-render; then
  cat "$FIX/site-render.txt"
else
  echo "FAIL: tests/tools/site-render-check.py:"; sed 's/^/      /' "$FIX/site-render.txt" | tail -n 12; fail=1
fi

# tools/site-release-json.py (the Pages workflow): the newest published release's APK gives the
# page's file, size and hash; a missing or ambiguous fact stops with nothing written.
if bgwait site-release-json; then
  cat "$FIX/site-release-json.txt"
else
  echo "FAIL: tests/tools/site-release-json-check.py:"; sed 's/^/      /' "$FIX/site-release-json.txt" | tail -n 12; fail=1
fi

area_done tools
