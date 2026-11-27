#!/bin/sh
# tests/tools: the overnight loop and its guard (tools/overnight.sh, tools/guard-autonomy.sh).
# Run by tests/run.sh, or alone: sh tests/tools/run.sh
. "$(dirname "$0")/../lib.sh"

# The overnight loop. An unattended session is only as safe as the gate that
# refuses its diff, so both scripts are exercised here instead of trusted: the
# whitelist says what it is, an exhausted whitelist is a normal stop rather than
# a silent no-op, and the guard refuses each thing a round may not spend.
NO_ROUNDS=$FIX/no-rounds
mkdir -p "$NO_ROUNDS"

# These check the *mechanism*, against a fixture whitelist, not the live queue: a
# drained queue is a legal state (the loop says so and stops), and a gate that needs
# a round to exist fails the day the work is finished.
printf 'round: 001\nscope: x\ncommit: y\n' >"$FIX/no-premise.md"
mkdir -p "$FIX/briefs-no-premise" "$FIX/briefs-bad-premise" "$FIX/briefs-ok-premise"
cp "$FIX/no-premise.md" "$FIX/briefs-no-premise/001-no-premise.md"
printf 'round: 001\npremise: exit 1\ncommit: y\n' >"$FIX/briefs-bad-premise/001-false-premise.md"
printf 'round: 001\npremise: true\ncommit: y\n' >"$FIX/briefs-ok-premise/001-true-premise.md"

expect 0 "overnight dry-run runs"                sh tools/overnight.sh --dry-run --briefs "$FIX/briefs-ok-premise"
case "$LAST_OUT" in
  *"would run round: "*"001-true-premise"*) echo "ok:   overnight names the whitelisted round" ;;
  *) echo "FAIL: overnight --dry-run did not name a whitelisted round"; fail=1 ;;
esac

# A brief is a claim about the queue and it rots: the first one shipped here said
# the .code payload was not ARM code, one day before a single ExHeader flag
# retired that. So a round must prove its own relevance before it may spawn, and
# a brief that cannot prove it is refused rather than trusted.

sh tools/overnight.sh --dry-run --briefs "$FIX/briefs-ok-premise" >"$FIX/dry.txt" 2>&1 || { echo "FAIL: overnight dry run failed"; fail=1; }
# The verdict is a property of the queue's current state, not of the loop: the last
# round of a queue brackets the defect it names, so every remaining premise becomes
# false together and "some premise is ok" would fail the day the queue is drained,
# which is not a defect either. So this asks only that the dry run *reports* the
# whitelisted round's premise; the three fixture briefs below own the classification.
if grep -Eq '^  premise   (ok|missing|FAILED) ' "$FIX/dry.txt"; then
  echo "ok:   overnight reports the whitelisted round's premise"
else
  echo "FAIL: overnight did not report the whitelisted round's premise"; fail=1
fi

sh tools/overnight.sh --dry-run --briefs "$FIX/briefs-no-premise" >"$FIX/dry2.txt" 2>&1 || true
if grep -q 'premise   missing' "$FIX/dry2.txt"; then
  echo "ok:   a brief with no premise is reported as missing"
else
  echo "FAIL: a brief with no premise was not flagged"; fail=1
fi

sh tools/overnight.sh --dry-run --briefs "$FIX/briefs-bad-premise" >"$FIX/dry3.txt" 2>&1 || true
if grep -q 'premise   FAILED' "$FIX/dry3.txt"; then
  echo "ok:   a brief whose premise no longer holds is refused"
else
  echo "FAIL: a failed premise was not flagged"; fail=1
fi

sh tools/overnight.sh --dry-run --briefs "$FIX/briefs-ok-premise" >"$FIX/dry4.txt" 2>&1 || true
if grep -q 'premise   ok' "$FIX/dry4.txt"; then
  echo "ok:   a holding premise passes without refusing the round"
else
  echo "FAIL: a holding premise did not pass"; fail=1
fi
expect 0 "overnight stops on an empty whitelist" sh tools/overnight.sh --dry-run --briefs "$NO_ROUNDS"
case "$LAST_OUT" in
  *"no rounds whitelisted"*) echo "ok:   an exhausted whitelist is a stop, not a failure" ;;
  *) echo "FAIL: overnight did not report an empty whitelist"; fail=1 ;;
esac

# The verdict must come from the answer, never from the instructions. The prompt
# itself lists "VERDICT: accept", "accept-with-fixes" and "reject" as the permitted
# answers, so a grep over the whole transcript reads the question and calls it the
# answer: the first live round was reported as an acceptance by a falsifier that
# had said nothing at all. These three fixtures are that failure, an answer, and a
# reviewer that hedged.
cat >"$FIX/falsifier-silent.json" <<'EOF'
[{"type": "message", "role": "user", "content": [{"type": "text", "text": "End with exactly one line: \"VERDICT: accept\", \"VERDICT: accept-with-fixes\", or \"VERDICT: reject\"."}]},
 {"type": "message", "role": "assistant", "content": [{"type": "text", "text": "Checking the first claim, then the second."}]}]
EOF
cat >"$FIX/falsifier-accept.json" <<'EOF'
[{"type": "message", "role": "user", "content": [{"type": "text", "text": "End with \"VERDICT: reject\" if it is false."}]},
 {"type": "message", "role": "assistant", "content": [{"type": "text", "text": "Re-measured the count.\n\nVERDICT: accept"}]}]
EOF
cat >"$FIX/falsifier-hedged.json" <<'EOF'
[{"type": "message", "role": "user", "content": [{"type": "text", "text": "One verdict line."}]},
 {"type": "message", "role": "assistant", "content": [{"type": "text", "text": "VERDICT: accept-with-fixes\n\nActually: VERDICT: reject"}]}]
EOF

expect 0 "verdict reads the answer, not the prompt" python3 tools/verdict.py "$FIX/falsifier-silent.json"
case "$LAST_OUT" in
  "VERDICT: none") echo "ok:   a silent falsifier is a refusal, not an acceptance" ;;
  *) echo "FAIL: a silent falsifier did not report none (got: $LAST_OUT)"; fail=1 ;;
esac
expect 0 "verdict reads an answer" python3 tools/verdict.py "$FIX/falsifier-accept.json"
case "$LAST_OUT" in
  "VERDICT: accept") echo "ok:   an answered verdict is reported" ;;
  *) echo "FAIL: an answered verdict was not reported (got: $LAST_OUT)"; fail=1 ;;
esac
expect 0 "verdict refuses a hedged answer" python3 tools/verdict.py "$FIX/falsifier-hedged.json"
case "$LAST_OUT" in
  "VERDICT: ambiguous") echo "ok:   two different verdicts are ambiguous, not the first one" ;;
  *) echo "FAIL: a hedged verdict was resolved by position (got: $LAST_OUT)"; fail=1 ;;
esac
printf 'not a transcript\n' >"$FIX/falsifier-broken.json"
expect 2 "verdict treats a broken transcript as a harness fault" python3 tools/verdict.py "$FIX/falsifier-broken.json"

# A dry run that says "nothing was created" must have created nothing: the first
# version wrote runs/<date>/ before it printed that line. Only checked when no
# evidence directory is present, so a real night run does not fail the gate.
if [ -d runs ]; then
  echo "skip  overnight creates no state on a dry run (runs/ already present)"
else
  sh tools/overnight.sh --dry-run >/dev/null 2>&1 || { echo "FAIL: overnight dry run failed"; fail=1; }
  if [ -e runs ]; then
    echo "FAIL: overnight --dry-run created runs/ while claiming it created nothing"; fail=1
  else
    echo "ok:   overnight --dry-run creates no state"
  fi
fi

# A round carries its review artifact: AGENTS.md section 8, checked by the guard
# because six rounds landed without one while the rule lived only in prose.
cat >"$FIX/d-good.diff" <<'EOF'
diff --git a/docs/rom-layout.md b/docs/rom-layout.md
--- a/docs/rom-layout.md
+++ b/docs/rom-layout.md
@@ -1,2 +1,3 @@
 intro
+a new line
diff --git a/docs/reviews/099-fixture.md b/docs/reviews/099-fixture.md
--- /dev/null
+++ b/docs/reviews/099-fixture.md
@@ -0,0 +1 @@
+# 099 - fixture
EOF
cat >"$FIX/d-no-review.diff" <<'EOF'
diff --git a/romtool/src/romtool.cpp b/romtool/src/romtool.cpp
--- a/romtool/src/romtool.cpp
+++ b/romtool/src/romtool.cpp
@@ -1,2 +1,3 @@
 int main() {
+  return 0;
 }
EOF
cat >"$FIX/d-data.diff" <<'EOF'
diff --git a/assets/kokiri.zar b/assets/kokiri.zar
--- /dev/null
+++ b/assets/kokiri.zar
@@ -0,0 +1 @@
+not really
EOF
cat >"$FIX/d-iface.diff" <<'EOF'
diff --git a/runtime/guest/guest.h b/runtime/guest/guest.h
--- a/runtime/guest/guest.h
+++ b/runtime/guest/guest.h
@@ -1,2 +1,2 @@
-bool guest_range_ok(uint32_t addr, uint32_t len);
+bool guest_range_ok(uint32_t addr, uint32_t len, int prot);
EOF
# The other direction: a header inside runtime/hle is internal. The guard may refuse this
# diff for other reasons (it carries no review artifact), but not as an interface change.
cat >"$FIX/d-hle-header.diff" <<'EOF'
diff --git a/runtime/hle/handles.h b/runtime/hle/handles.h
--- a/runtime/hle/handles.h
+++ b/runtime/hle/handles.h
@@ -1,2 +1,2 @@
-uint32_t handle_create(int kind);
+uint32_t handle_create(ObjKind kind);
EOF
cat >"$FIX/d-authority.diff" <<'EOF'
diff --git a/AGENTS.md b/AGENTS.md
--- a/AGENTS.md
+++ b/AGENTS.md
@@ -1,2 +1,2 @@
-# AGENTS.md
+# AGENTS.md (edited at 03:00)
EOF
cat >"$FIX/d-status.diff" <<'EOF'
diff --git a/ROADMAP.md b/ROADMAP.md
--- a/ROADMAP.md
+++ b/ROADMAP.md
@@ -1,2 +1,2 @@
-| **P1** | | blocked on P0.5 |
+| **P1** | | done |
EOF
{
  printf 'diff --git a/docs/big.md b/docs/big.md\n'
  printf -- '--- a/docs/big.md\n+++ b/docs/big.md\n@@ -0,0 +1,401 @@\n'
  i=0
  while [ "$i" -lt 401 ]; do printf '+line %s\n' "$i"; i=$((i + 1)); done
} >"$FIX/d-big.diff"
: >"$FIX/d-empty.diff"

expect 0 "guard-autonomy accepts a small docs change" sh tools/guard-autonomy.sh --diff-file "$FIX/d-good.diff"
case "$LAST_OUT" in
  *"GUARD-AUTONOMY: ok"*) echo "ok:   guard-autonomy states a usable verdict" ;;
  *) echo "FAIL: guard-autonomy printed no verdict"; fail=1 ;;
esac
expect 1 "guard-autonomy refuses game data"      sh tools/guard-autonomy.sh --diff-file "$FIX/d-data.diff"
expect 1 "guard-autonomy refuses the public runtime header" sh tools/guard-autonomy.sh --diff-file "$FIX/d-iface.diff"
if sh tools/guard-autonomy.sh --diff-file "$FIX/d-hle-header.diff" 2>&1 | grep -q 'public runtime interface'; then
  echo "FAIL: guard-autonomy treats an internal HLE header as the public interface"; fail=1
else
  echo "ok:   guard-autonomy lets a round change an internal HLE header"
fi
expect 1 "guard-autonomy refuses authority files" sh tools/guard-autonomy.sh --diff-file "$FIX/d-authority.diff"
expect 1 "guard-autonomy refuses a status line with no review" sh tools/guard-autonomy.sh --diff-file "$FIX/d-status.diff"
expect 1 "guard-autonomy refuses an oversized round" sh tools/guard-autonomy.sh --diff-file "$FIX/d-big.diff"
expect 1 "guard-autonomy refuses an empty diff"  sh tools/guard-autonomy.sh --diff-file "$FIX/d-empty.diff"

# A binary can enter a round *after* the guard has approved it: the falsifier runs
# with tool access, and its python runs wrote a __pycache__/*.pyc into one worktree,
# which the commit then swept in. The driver re-runs the guard before committing;
# this is the check that the guard refuses that diff at all.
cat >"$FIX/d-binary.diff" <<'EOF'
diff --git a/tests/fixtures/__pycache__/make_fixture.cpython-314.pyc b/tests/fixtures/__pycache__/make_fixture.cpython-314.pyc
new file mode 100644
index 0000000..1b2c3d4
Binary files /dev/null and b/tests/fixtures/__pycache__/make_fixture.cpython-314.pyc differ
EOF
expect 1 "guard-autonomy refuses a binary change" sh tools/guard-autonomy.sh --diff-file "$FIX/d-binary.diff"
expect 1 "guard-autonomy refuses a round with no review artifact" sh tools/guard-autonomy.sh --diff-file "$FIX/d-no-review.diff"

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
ta_case "docs tools" ".vibe/STOP"
if [ "$ta_ok" -eq 1 ]; then
  echo "ok:   the fast stage's area selection: unknown paths and gate files run everything, recomp only for recomp/ (15 cases)"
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
# untested. (tests/docs is the docs area itself, tools/session-context.py one of its gates;
# tests/rom runs in the full stage only.)
nfile=0; bfile=""
for p in $(git ls-files runtime app recomp romtool tests tools | grep -v '^tests/docs/\|^tests/rom/\|^tools/session-context.py$'); do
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
  *"ok:   fixture tests, areas: docs"*"time  fast stage: "*"PREFLIGHT: PASS (skipped: test areas romtool recomp pica app guest boundary tools;"*"the full stage's APK, REA drift and ROM stage"*)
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

area_done tools
