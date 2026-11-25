#!/bin/sh
# overnight.sh — the deterministic half of the overnight loop.
#
# The contract is .vibe/skills/overnight-orchestrator/SKILL.md. The loop lives
# in a script and not in the orchestrator's head on purpose: loop state belongs
# on disk, so a session that starts ten rounds does not carry ten transcripts.
#
# Per whitelisted round in docs/overnight/NNN-*.md, in filename order:
#   0. run the brief's `premise:` — if it no longer holds, refuse before spawning
#   1. cut a worktree from the task branch
#   2. spawn a fresh headless session (`vibe -p`) with the brief
#   3. re-run tools/preflight.sh there — a worker's "done" is not evidence
#   4. tools/guard-autonomy.sh may refuse the diff
#   5. an independent falsifier gets the claims, never the reasoning
#   6. only then: one commit in the worktree, task branch fast-forwarded
#   7. refused: worktree kept for inspection, task branch untouched
#
# Stops on whitelist exhausted, --hours elapsed, or .vibe/STOP present. Never
# pushes (there is no remote), never touches main, never touches the device.
#
# Usage: sh tools/overnight.sh [--hours 8] [--dry-run] [--briefs DIR]
#          [--branch NAME] [--round-seconds 3600] [--round-turns 120]
#          [--no-falsifier]
# Exit: 0 finished or nothing to do · 1 a round was refused · 2 precondition
set -eu

cd "$(dirname "$0")/.."
ROOT=$(pwd)

HOURS=8
BRIEFS=docs/overnight
BRANCH=
ROUND_SECONDS=3600
ROUND_TURNS=120
FALSIFIER=1
FALSIFY_TURNS=60
DRY=0
DATE=$(date +%Y%m%d)
RUNS=runs/night-$DATE
# Two runs on one night used to share a directory, and the second truncated the
# first one's rows.txt: the evidence of an accepted run vanished. Suffix instead.
if [ "$DRY" -eq 0 ] && [ -e "$RUNS/rows.txt" ]; then
  n=2
  while [ -e "runs/night-$DATE-r$n/rows.txt" ]; do n=$((n + 1)); done
  RUNS="runs/night-$DATE-r$n"
fi

say() { printf '%s\n' "$*"; }
die() { printf 'OVERNIGHT: %s\n' "$*" >&2; exit 2; }

while [ $# -gt 0 ]; do
  case "$1" in
    --hours) HOURS=$2; shift 2 ;;
    --briefs) BRIEFS=$2; shift 2 ;;
    --branch) BRANCH=$2; shift 2 ;;
    --round-seconds) ROUND_SECONDS=$2; shift 2 ;;
    --round-turns) ROUND_TURNS=$2; shift 2 ;;
    --falsify-turns) FALSIFY_TURNS=$2; shift 2 ;;
    --no-falsifier) FALSIFIER=0; shift ;;
    --dry-run) DRY=1; shift ;;
    -h|--help) sed -n '2,28p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) die "unknown argument: $1" ;;
  esac
done

[ -n "$BRANCH" ] || BRANCH="feat/night-$DATE"

# The whitelist. Counted before anything else so an exhausted queue is a normal
# stop with a clear message, not a silent no-op.
count=0
for brief in "$BRIEFS"/[0-9][0-9][0-9]-*.md; do
  [ -e "$brief" ] || continue
  count=$((count + 1))
done
if [ "$count" -eq 0 ]; then
  say "OVERNIGHT: no rounds whitelisted in $BRIEFS — nothing to do"
  say "OVERNIGHT: done — add docs/overnight/NNN-*.md to queue work"
  exit 0
fi

if [ "$DRY" -eq 0 ]; then
  [ -f .vibe/STOP ] && die "STOP sentinel present (.vibe/STOP) — remove it to run"
  command -v vibe >/dev/null 2>&1 || die "vibe is not on PATH"
  [ -z "$(git status --porcelain)" ] || die "working tree is dirty; commit or stash first"
  cur=$(git rev-parse --abbrev-ref HEAD)
  [ "$cur" != "$BRANCH" ] || die "$BRANCH is checked out here; switch to another branch first"
  if git show-ref --verify --quiet "refs/heads/$BRANCH"; then
    git merge-base --is-ancestor "$BRANCH" HEAD ||
      die "$BRANCH has commits that HEAD does not; refusing to reuse it"
    git branch -f "$BRANCH" HEAD || die "cannot fast-forward $BRANCH to HEAD"
  else
    git branch "$BRANCH" HEAD || die "cannot create $BRANCH"
  fi
fi

start=$(date +%s)
refused=0
if [ "$DRY" -eq 0 ]; then
  mkdir -p "$RUNS"
  : >"$RUNS/rows.txt"
  : >"$RUNS/needs.txt"
fi

for brief in "$BRIEFS"/[0-9][0-9][0-9]-*.md; do
  [ -e "$brief" ] || continue

  if [ "$DRY" -eq 0 ] && [ -f .vibe/STOP ]; then
    say "OVERNIGHT: .vibe/STOP appeared — stopping before $(basename "$brief")"
    break
  fi
  now=$(date +%s)
  if [ "$DRY" -eq 0 ] && [ $((now - start)) -ge $((HOURS * 3600)) ]; then
    say "OVERNIGHT: ${HOURS}h elapsed — stopping before $(basename "$brief")"
    break
  fi

  round=$(basename "$brief" .md)
  wt=".night-worktrees/$round"
  wtbranch="night/$DATE-$round"
  run="$RUNS/$round"

  # 0. The premise. A brief is a claim about the queue, and claims rot: the
  # first brief this loop shipped asserted the .code payload was not ARM code,
  # and one ExHeader flag retired it a day later. A round whose premise no
  # longer holds is a round that spends tokens on an answered question, so it is
  # refused before anything is spawned.
  premise=$(sed -n 's/^premise: //p' "$brief" | head -1)
  if [ -z "$premise" ]; then
    premise_state="missing"
    premise_rc=1
    premise_out="no \`premise:\` line, so the brief cannot show it is still worth running"
  else
    set +e
    premise_out=$(sh -c "$premise" 2>&1)
    premise_rc=$?
    set -e
    if [ "$premise_rc" -eq 0 ]; then premise_state=ok; else premise_state=FAILED; fi
  fi

  if [ "$DRY" -eq 1 ]; then
    say "would run round: $brief"
    say "  premise   $premise_state   $premise"
    say "  worktree  $wt   branch $wtbranch   from $BRANCH"
    say "  spawn     vibe -p --workdir $wt --trust --auto-approve --output json"
    say "            --prompt-file $run/worker-prompt.md --output-dir $run/worker"
    say "            --max-turns $ROUND_TURNS --time-limit $ROUND_SECONDS"
    say "  then      tools/preflight.sh · guard-autonomy.sh · $([ "$FALSIFIER" -eq 1 ] && echo falsifier || echo 'no falsifier')"
    say "  evidence  $run/"
    continue
  fi

  if [ "$premise_rc" -ne 0 ]; then
    refused=$((refused + 1))
    premise_note=$(printf '%s' "$premise_out" | head -1)
    [ -n "$premise_note" ] || premise_note="printed nothing, exit $premise_rc"
    say "OVERNIGHT: round $round REFUSED — premise $premise_state: \`$premise\` — $premise_note"
    printf '| %s | refused | premise %s: `%s` — %s |\n' "$round" "$premise_state" \
      "$premise" "$premise_note" >>"$RUNS/rows.txt"
    printf -- '- `%s` refused: its `premise:` no longer holds — `%s` gave: %s. Retire the brief, or rewrite the premise to the fact that now makes it worth running.\n' \
      "$round" "$premise" "$premise_note" >>"$RUNS/needs.txt"
    continue
  fi

  say "OVERNIGHT: round $round — starting"
  mkdir -p "$run"
  printf '%s\n' "$premise" >"$run/premise.txt"
  [ -e "$wt" ] && die "worktree $wt already exists; a previous run left it — inspect and remove it"

  git worktree add -b "$wtbranch" "$wt" "$BRANCH" >"$run/worktree.log" 2>&1 ||
    die "cannot create worktree $wt (see $run/worktree.log)"

  # The brief says what to build; the driver appends what is true of every
  # round, so a brief cannot forget an invariant by being written badly.
  {
    cat "$brief"
    printf '\n---\n\n## Loop invariants (appended by tools/overnight.sh)\n\n'
    printf 'You are one round of an unattended run. This worktree is yours alone.\n'
    printf -- '- Do not commit and do not push. The orchestrator commits once, after\n'
    printf '  the gate and an independent review; a commit from you would bypass both.\n'
    printf -- '- Do not run adb, rea setup, or install a package. Those are AGENTS.md\n'
    printf '  section 7 stops and a human decision, not a round.\n'
    printf -- '- Do not touch AGENTS.md, PLAN.md, docs/learnings.md, .vibe/**, or a\n'
    printf '  public runtime/ header: tools/guard-autonomy.sh refuses that diff.\n'
    printf -- '- Never put ROM-derived byte ranges, hashes or sizes into docs or a\n'
    printf '  commit message. Cite offsets and types, or use the fixtures.\n'
    printf -- '- Write docs/reviews/NNN-<slug>.md for this round in the same change:\n'
    printf '  contract (what the commands showed), falsification (what would make it\n'
    printf '  false), blast radius. tools/guard-autonomy.sh refuses a round without it.\n'
    printf -- '- Finish by writing .night/claims.md in the worktree root. If you could\n'
    printf '  not settle the round, say so there instead of widening the change.\n'
  } >"$run/worker-prompt.md"

  set +e
  vibe --prompt-file "$ROOT/$run/worker-prompt.md" --workdir "$wt" --trust \
    --auto-approve --output json --output-dir "$run/worker" \
    --max-turns "$ROUND_TURNS" --time-limit "$ROUND_SECONDS" \
    >"$run/worker.json" 2>"$run/worker.err"
  wrc=$?
  set -e

  # 3. The gate, re-run here. The worker's summary is not evidence.
  set +e
  ( cd "$wt" && sh tools/preflight.sh ) >"$run/preflight.txt" 2>&1
  prc=$?
  set -e
  if ! grep -qF 'PREFLIGHT: PASS' "$run/preflight.txt"; then prc=1; fi

  # 4. Authority: the diffs nobody may commit unattended.
  set +e
  sh tools/guard-autonomy.sh --worktree "$wt" --since "$BRANCH" >"$run/guard.txt" 2>&1
  grc=$?
  set -e

  # 5. Falsification with the claims only — a reviewer handed your reasoning
  # agrees with it, so it gets claims.md and the diff and nothing else.
  verdict='VERDICT: skipped'
  if [ "$FALSIFIER" -eq 1 ]; then
    if [ -s "$wt/.night/claims.md" ]; then
      {
        printf '# Independent falsification pass — round %s\n\n' "$round"
        printf 'You did not write this change. Your job is to make its claims false.\n\n'
        printf 'Check every claim against the artifact: run the command, read the file,\n'
        printf 're-measure. Look for wrong units, a fixture constant quoted as a real\n'
        printf 'fact, a test that shares the code'"'"'s assumption, and "verified" claims\n'
        printf 'with no command behind them. Do not edit the worktree.\n\n'
        printf '## Claims under review\n\n'
        cat "$wt/.night/claims.md"
        printf '\n## The diff\n\n```diff\n'
        git -C "$wt" diff "$BRANCH" | head -700
        printf '\n```\n\nBudget your turns: you have %s. If you cannot check every claim,\n' "$FALSIFY_TURNS"
        printf 'say which ones you did not check and still deliver the verdict - a pass\n'
        printf 'with no verdict line is recorded as a refusal, and the round is wasted.\n\n'
        printf 'End with exactly one line, alone: "VERDICT: accept",\n'
        printf '"VERDICT: accept-with-fixes", or "VERDICT: reject".\n'
      } >"$run/falsify-prompt.md"
      set +e
      vibe --prompt-file "$ROOT/$run/falsify-prompt.md" --workdir "$wt" --trust \
        --auto-approve --output json --output-dir "$run/falsifier" \
        --max-turns "$FALSIFY_TURNS" --time-limit 1800 >"$run/falsifier.out" 2>"$run/falsifier.err"
      set -e
      # Read the verdict from the *answer*, never from the transcript at large:
      # the prompt lists the three permitted verdicts as examples, so a grep over
      # the whole file lifts "accept" out of the instructions. The first live
      # round was reported as an acceptance by a falsifier that had said nothing.
      # tools/verdict.py returns none/ambiguous for the cases that must refuse.
      verdict=$(python3 tools/verdict.py "$run/falsifier.out" 2>"$run/verdict.err" || true)
      [ -n "$verdict" ] || verdict='VERDICT: none'
    else
      verdict='VERDICT: no-claims'
    fi
  fi

  ok=0
  case "$wrc:$prc:$grc:$verdict" in
    0:0:0:"VERDICT: accept"|0:0:0:"VERDICT: accept-with-fixes"|0:0:0:"VERDICT: skipped") ok=1 ;;
  esac

  if [ "$ok" -ne 1 ]; then
    refused=$((refused + 1))
    say "OVERNIGHT: round $round REFUSED (worker=$wrc gate=$prc guard=$grc $verdict)"
    printf '| %s | refused | worker %s · gate %s · guard %s · %s |\n' \
      "$round" "$wrc" "$prc" "$grc" "$verdict" >>"$RUNS/rows.txt"
    printf -- '- `%s` refused (%s %s %s %s) — inspect `%s`\n' \
      "$round" "worker=$wrc" "gate=$prc" "guard=$grc" "$verdict" "$wt" >>"$RUNS/needs.txt"
    stop_reason=$(grep -o 'Stopped: [a-z_]*' "$run/worker.err" 2>/dev/null | head -1 || true)
    if [ -n "$stop_reason" ]; then
      printf -- '  worker said: %s. If it was cut off mid-work, raise --round-turns.\n' \
        "$stop_reason" >>"$RUNS/needs.txt"
    fi
    say "  worktree kept: $wt   evidence: $run/"
    continue
  fi

  subj=$(sed -n 's/^commit: //p' "$brief" | head -1)
  [ -n "$subj" ] || subj="chore(night): $round"
  {
    printf '%s\n\n' "$subj"
    printf 'Round %s of the overnight loop (%s).\n\n' "$round" "$DATE"
    printf 'Gate: PREFLIGHT: PASS · guard-autonomy: ok · falsifier: %s\n\n' \
      "$(printf '%s' "$verdict" | sed 's/^VERDICT: //')"
    printf 'Generated by Mistral Vibe.\nCo-Authored-By: Mistral Vibe <vibe@mistral.ai>\n'
  } >"$run/commit-msg.txt"

  # The falsifier runs with tool access, so it can leave files behind: one round
  # committed a __pycache__/*.pyc the guard had never seen, because the guard ran
  # before the falsifier did. Re-check the diff that is actually about to land.
  set +e
  sh tools/guard-autonomy.sh --worktree "$wt" --since "$BRANCH" >"$run/guard-final.txt" 2>&1
  gfc=$?
  set -e
  if [ "$gfc" -ne 0 ]; then
    refused=$((refused + 1))
    say "OVERNIGHT: round $round refused - the worktree changed after the guard (see $run/guard-final.txt)"
    printf '| %s | refused | guard re-check failed after the falsifier |\n' "$round" >>"$RUNS/rows.txt"
    printf -- '- `%s` left changes after the guard step, so nothing was committed - see `%s`\n' \
      "$round" "$run/guard-final.txt" >>"$RUNS/needs.txt"
    continue
  fi
  if [ "$verdict" = "VERDICT: accept-with-fixes" ]; then
    printf -- '- `%s` accepted **with fixes**: the reviewer found defects that are now committed. Read `%s` before trusting the round, and brief the fixes.\n' \
      "$round" "$run/falsifier.out" >>"$RUNS/needs.txt"
  fi
  git -C "$wt" add -A
  # Absolute, because `git -C <worktree>` resolves a relative -F against the
  # worktree: every round died here with "could not read commit-msg.txt".
  if ! git -C "$wt" commit -F "$ROOT/$run/commit-msg.txt" >"$run/commit.log" 2>&1; then
    refused=$((refused + 1))
    say "OVERNIGHT: round $round refused — commit failed (see $run/commit.log)"
    printf '| %s | refused | commit failed, tree left in %s |\n' "$round" "$wt" >>"$RUNS/rows.txt"
    printf -- '- `%s` passed every gate but the commit failed — see `%s`\n' "$round" "$run/commit.log" >>"$RUNS/needs.txt"
    continue
  fi

  head=$(git -C "$wt" rev-parse HEAD)
  base=$(git -C "$ROOT" rev-parse "$BRANCH")
  if git -C "$ROOT" merge-base --is-ancestor "$base" "$head" &&
     git -C "$ROOT" branch -f "$BRANCH" "$head"; then
    say "OVERNIGHT: round $round accepted — $BRANCH now $(git -C "$ROOT" rev-parse --short "$BRANCH")"
    printf '| %s | accepted | %s |\n' "$round" "$(git -C "$ROOT" rev-parse --short "$BRANCH")" >>"$RUNS/rows.txt"
  else
    refused=$((refused + 1))
    say "OVERNIGHT: round $round committed but could not fast-forward $BRANCH"
    printf '| %s | orphan commit | %s |\n' "$round" "$wtbranch" >>"$RUNS/rows.txt"
    printf -- '- `%s` committed on `%s` but %s did not fast-forward — merge by hand\n' \
      "$round" "$wtbranch" "$BRANCH" >>"$RUNS/needs.txt"
  fi
done

if [ "$DRY" -eq 1 ]; then
  say "OVERNIGHT: dry run — $count round(s) would run, nothing was created"
  exit 0
fi

{
  printf '# Night run %s\n\n' "$DATE"
  printf 'Task branch `%s` · %s round(s) whitelisted · %sh ceiling\n\n' \
    "$BRANCH" "$count" "$HOURS"
  printf '| round | outcome | detail |\n| --- | --- | --- |\n'
  cat "$RUNS/rows.txt"
  printf '\n## What needs you\n\n'
  if [ -s "$RUNS/needs.txt" ]; then
    cat "$RUNS/needs.txt"
  else
    printf 'Nothing refused. Review the accepted rounds against `docs/reviews/README.md`.\n'
  fi
  printf '\n## Not verified by this run\n\n'
  printf 'A round is checked against its own brief by an independent pass, which\n'
  printf 'cannot check that the brief asked the right question. A refused round was\n'
  printf 'not checked at all. Both remain a human read.\n'
  printf '\nWorktrees are kept under `.night-worktrees/` for inspection; remove one\n'
  printf 'with `git worktree remove .night-worktrees/<round>` once reviewed.\n'
} >"$RUNS/handover.md"

say "OVERNIGHT: done — handover at $RUNS/handover.md"
[ "$refused" -eq 0 ] || exit 1
exit 0
