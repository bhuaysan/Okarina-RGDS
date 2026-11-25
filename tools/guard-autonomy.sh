#!/bin/sh
# guard-autonomy.sh — refuse the diff the overnight loop may not commit.
#
# The loop's stop conditions (AGENTS.md section 7) are prose, and a rule no gate
# enforces is decoration. This is the gate: one diff in, one verdict out, on the
# changes an unattended session has no authority to make.
#
# Usage:
#   sh tools/guard-autonomy.sh --worktree DIR --since REF   # the loop's use
#   sh tools/guard-autonomy.sh --diff-file FILE            # tests and review
#   ... [--limit N]  changed-line cap, default 400
#
# Worktree mode stages everything first (`git add -A`), so new files are in the
# diff, and also runs tools/guard-repo.sh inside that worktree.
#
# It does not read the worker's summary, only the diff: a claim cannot satisfy
# a gate, a byte range can.
#
# Exit: 0 the diff may be committed unattended · 1 refused · 2 misuse
set -u

cd "$(dirname "$0")/.."

LIMIT=400
WT=
SINCE=
DIFF_FILE=

while [ $# -gt 0 ]; do
  case "$1" in
    --worktree) WT=$2; shift 2 ;;
    --since) SINCE=$2; shift 2 ;;
    --diff-file) DIFF_FILE=$2; shift 2 ;;
    --limit) LIMIT=$2; shift 2 ;;
    -h|--help) sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) printf 'guard-autonomy: unknown argument %s\n' "$1" >&2; exit 2 ;;
  esac
done

tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT

fail=0
refuse() { printf 'refuse: %s\n' "$*" >&2; fail=1; }

if [ -n "$DIFF_FILE" ]; then
  [ -f "$DIFF_FILE" ] || { printf 'guard-autonomy: no such diff file: %s\n' "$DIFF_FILE" >&2; exit 2; }
  cat "$DIFF_FILE" >"$tmp/diff"
elif [ -n "$WT" ]; then
  [ -d "$WT" ] || { printf 'guard-autonomy: no such worktree: %s\n' "$WT" >&2; exit 2; }
  [ -n "$SINCE" ] || { printf 'guard-autonomy: --worktree needs --since REF\n' >&2; exit 2; }
  repo_out=$( cd "$WT" && sh tools/guard-repo.sh 2>&1 )
  repo_rc=$?
  if [ "$repo_rc" -ne 0 ] || ! printf '%s' "$repo_out" | grep -qF 'GUARD: ok'; then
    refuse "tools/guard-repo.sh in the worktree: $(printf '%s' "$repo_out" | tr '\n' ' ')"
  fi
  git -C "$WT" add -A >/dev/null 2>&1 || true
  git -C "$WT" diff --cached "$SINCE" >"$tmp/diff" 2>"$tmp/err" ||
    { printf 'guard-autonomy: git diff failed: %s\n' "$(cat "$tmp/err")" >&2; exit 2; }
else
  printf 'guard-autonomy: need --worktree DIR --since REF, or --diff-file FILE\n' >&2
  exit 2
fi

# An empty diff is a failure, not a pass: the repository already shipped one
# gate that exited 0 while doing nothing, and this one must not repeat it.
if [ ! -s "$tmp/diff" ]; then
  refuse "the diff is empty — nothing to commit, so nothing was done"
  printf 'GUARD-AUTONOMY: FAILED\n'
  exit 1
fi

sed -n -e 's|^+++ b/||p' -e 's|^--- a/||p' "$tmp/diff" |
  grep -v '^/dev/null$' | grep -v '^$' | sort -u >"$tmp/files"

# 1. Authority files. Process rules are the human's to change, at a desk.
bad=$(grep -E '^(AGENTS\.md|PLAN\.md|docs/learnings\.md)$|^\.vibe/' "$tmp/files" || true)
[ -n "$bad" ] && refuse "authority files are the human's, not a round's: $(printf '%s' "$bad" | tr '\n' ' ')"

# 2. The public interface in runtime/ (AGENTS.md section 7, stop condition). Two things
#    are public: runtime/guest/guest.h, whose GuestCpu layout the assembly reads by fixed
#    offsets, and everything in runtime/shared/, the contract between the two processes.
#    Headers inside runtime/hle/ are internal - a round adding a kernel call must be able
#    to declare its helpers, or no such round could ever land.
bad=$(grep -E '^runtime/(guest/guest\.h|shared/.*\.h)$' "$tmp/files" || true)
[ -n "$bad" ] && refuse "public runtime interface changed: $(printf '%s' "$bad" | tr '\n' ' ')"

# 3. Game data and derived artifacts (AGENTS.md section 1, legal hygiene).
bad=$(grep -Ei '\.(cci|cia|cxi|3ds|app|ncch|romfs|zar|shbin|bcsar|bcstm|bffnt|zsi|sav)$|^(build|gen|extracted|assets|romfs|recomp/out|runtime/gen)/' "$tmp/files" || true)
[ -n "$bad" ] && refuse "ROM-derived or build output in the diff: $(printf '%s' "$bad" | tr '\n' ' ')"

# 4. A binary change cannot be reviewed, so it cannot be accepted at night.
if grep -qE '^(Binary files |GIT binary patch)' "$tmp/diff"; then
  refuse "the diff contains a binary change"
fi

# 5. Size: docs/reviews/README.md caps a reviewable round at ~400 changed lines,
#    because an unreviewable diff gets rubber-stamped.
read -r added removed <<EOF
$(awk '/^\+\+\+|^---/{next} /^\+/{a++} /^-/{d++} END{printf "%d %d\n", a+0, d+0}' "$tmp/diff")
EOF
changed=$((added + removed))
if [ "$changed" -gt "$LIMIT" ]; then
  refuse "$changed changed lines, cap is $LIMIT — split the round"
fi

# 6. A status line without a review artifact is how "done" becomes decoration.
if grep -qx 'ROADMAP.md' "$tmp/files"; then
  grep -qE '^docs/reviews/[0-9]{3}-.*\.md$' "$tmp/files" ||
    refuse "ROADMAP.md advanced without a docs/reviews/ artifact in the same diff"
fi

# 7. AGENTS.md section 8: an implementation round is closed by a review artifact,
#    not an opinion. Rule 6 above only catches a ROADMAP status line; this is the
#    rule itself, and its absence is how six rounds landed unreviewed.
if ! grep -qE '^docs/reviews/[0-9]{3}-.+\.md$' "$tmp/files"; then
  refuse "no docs/reviews/NNN-*.md artifact: AGENTS.md section 8 closes every round with one, and six rounds landed without it"
fi

if [ "$fail" -ne 0 ]; then
  printf 'GUARD-AUTONOMY: FAILED\n'
  exit 1
fi
printf 'GUARD-AUTONOMY: ok (%s file(s), %s changed lines)\n' "$(wc -l <"$tmp/files" | tr -d ' ')" "$changed"
