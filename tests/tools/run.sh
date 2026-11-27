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


area_done tools
