#!/bin/sh
# tests/tools: the gate's stages (tools/preflight.sh, tools/test-areas.sh, hooks, driver).
# Run by tests/run.sh, or alone: sh tests/tools/run.sh
. "$(dirname "$0")/../lib.sh"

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
ta_case "recomp docs" "recomp/isa.cpp"
ta_case "romtool recomp docs" "romtool/src/romtool.cpp"
ta_case "pica docs app guest" "runtime/pica/draw.cpp"
ta_case "pica docs app guest boundary" "runtime/shared/boundary.h"
ta_case "pica docs" "docs/reference/GPU_Internal Registers - 3dbrew.html"
if [ "$ta_ok" -eq 1 ]; then
  echo "ok:   the fast stage's area selection: unknown paths and gate files run everything, recomp only for recomp/ (14 cases)"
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
for p in $(git ls-files runtime app recomp romtool tests tools | grep -v '^tests/docs/\|^tests/rom/'); do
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
  *"ok:   fixture tests, areas: docs"*"time  fast stage: "*"PREFLIGHT: PASS (skipped: test areas romtool recomp pica app guest boundary tools;"*"the full stage's APK and ROM stage"*)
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
case "$(cat "$GCB/probe-path" 2>/dev/null)" in
  "$GCB"/golden-check.*/probe.png) echo "ok:   golden-check keeps its temporary files under BUILD, not in /tmp" ;;
  *) echo "FAIL: golden-check's probe image is not under $GCB: $(cat "$GCB/probe-path" 2>/dev/null)"; fail=1 ;;
esac
[ -z "$(ls -d "$GCB"/golden-check.* 2>/dev/null)" ] &&
  echo "ok:   golden-check removes its temporary directory" ||
  { echo "FAIL: golden-check left a temporary directory in $GCB"; fail=1; }

area_done tools
