#!/bin/sh
# tests/docs: the repository's process gates: CI wiring, ledger, reviews, retros, ROADMAP cap, learnings.
# Run by tests/run.sh, or alone: sh tests/docs/run.sh
. "$(dirname "$0")/../lib.sh"

# CI wiring: the workflow must call the one preflight script and may only name
# scripts that exist. An earlier ci.yml named romtool/tests/run.sh and
# tests/isa/run.sh behind `if [ -f ... ]` guards; neither ever existed, so the
# job passed while testing nothing.
if python3 -c '
import pathlib, re
raw = pathlib.Path(".github/workflows/ci.yml").read_text(encoding="utf-8")
wf = "\n".join(l.split("#", 1)[0] for l in raw.splitlines())  # live YAML only
named = set(re.findall(r"[A-Za-z0-9_./-]*(?:tools|tests|romtool)/[A-Za-z0-9_./-]+\.(?:sh|py)", wf))
missing = sorted(p for p in named if not pathlib.Path(p).exists())
assert not missing, f"ci.yml names scripts that do not exist: {missing}"
assert "tools/preflight.sh" in named, "ci.yml does not call tools/preflight.sh"
assert "if [ -f" not in wf, "ci.yml still guards steps with `if [ -f`, which hides a missing script"
print(f"{len(named)} script(s) named, all present")
'; then
  echo "ok:   CI calls preflight and names only existing scripts"
else
  echo "FAIL: CI wiring (.github/workflows/ci.yml)"; fail=1
fi

if grep -q "tests/run.sh" tools/preflight.sh &&
   grep -q "guard-repo.sh" tools/preflight.sh &&
   grep -q "cmake --build" tools/preflight.sh; then
  echo "ok:   preflight runs build plus the gates"
else
  echo "FAIL: tools/preflight.sh lost one of the gates"; fail=1
fi

# HLE status lives at the handler (ROADMAP D28): every SVC() line of runtime/hle/svc_list.inc ends
# with its status, every service srv: hands out has one `// HLE-STATUS [<name>]` line, and every
# kernel call of docs/hle-services.md is in svc_list.inc. tools/hle-status.py prints the table.
if res=$(python3 tools/hle-status.py --check 2>&1); then
  echo "ok:   HLE status lines at the handlers: $res"
else
  echo "FAIL: HLE status lines (tools/hle-status.py --check): $res"; fail=1
fi

# The public mirror (tools/publish/export.sh) carries no process files: no ROADMAP.md, no
# ledgers, reviews or retros, no .claude/ (tools/publish/public-paths.txt). Every check below
# reads one of them, so there the area ends here with a named skip, which tools/preflight.sh
# prints. Both must be missing, so a working checkout that lost only one still fails below.
if [ ! -f ROADMAP.md ] && [ ! -d .claude ]; then
  echo "skip docs-process: the process ledgers, reviews and agent hooks are not in this checkout (public mirror)"
  # The gate stamp leaves the docs-only paths out of its code state (tools/test-areas.sh --docs-only): no
# test of another area or tool may read one (round 290: docs/perf.md, read by tests/tools/perf-tools-check.py).
if res=$(python3 tests/docs/docs-only-readers.py 2>&1); then
  echo "ok:   no docs-only path is read outside the docs area: $res"
else
  echo "FAIL: a docs-only path is read by another area (tests/docs/docs-only-readers.py):"; echo "$res"; fail=1
fi

area_done docs
  exit 0
fi

# # Assumption ledger: structural check so it cannot rot into decoration.
if python3 -c '
import re, sys
txt = open("docs/assumptions.md", encoding="utf-8").read()
rows = [l for l in txt.splitlines() if re.match(r"^\|\s*A\d+\s*\|", l)]
assert rows, "no A-rows"
allowed = {"verified", "open", "invalidated", "projection", "check"}
bad = []
for r in rows:
    cells = [c.strip() for c in r.strip().strip("|").split("|")]
    if len(cells) != 6 or not all(cells):
        bad.append((cells[0] if cells else "?", "column count/empties"))
        continue
    status = re.sub(r"[*_`]", "", cells[2]).split()[0].lower()
    if status not in allowed:
        bad.append((cells[0], "status " + status))
assert not bad, bad
assert any("invalidated" in r for r in rows), "no invalidated row recorded"
print(f"ledger: {len(rows)} rows ok")
'; then
  echo "ok:   assumption ledger is well-formed"
else
  echo "FAIL: docs/assumptions.md malformed"; fail=1
fi

# Checks before rows (ROADMAP item 79): the ledger's row length, no row lost, and docs/perf.md's
# fixed columns and named profiles. The parts and their ratchets are in tests/docs/ledger-gate.py.
for part in rows count perf; do
  if res=$(python3 tests/docs/ledger-gate.py "$part" 2>&1); then
    echo "ok:   ledger/perf format ($part): $res"
  else
    echo "FAIL: ledger/perf format ($part): $res"; fail=1
  fi
done

if grep -q "keep / kill / needs-more" docs/spikes/README.md; then
  echo "ok:   spike rules present"
else
  echo "FAIL: docs/spikes/README.md missing verdict rule"; fail=1
fi

# Review process (ROADMAP D28): the rules page must keep the claim and verdict forms, and a merge
# of a risky round on this branch's first-parent history must carry the falsifier's verdict. The
# form "(seams <hash>" in a merge subject started with D28, so older merges are not read. GIT_LOG
# overrides the history (a file of `git log --format=%s%x1f%b%x1e` output), for the experiments.
if python3 -c '
txt = open("docs/reviews/README.md", encoding="utf-8").read()
need = ["Claims:", "Not verified:", "Falsified:", "Mutations:", "Blockers:", "Non-blockers:",
        "(seams <hash>", "PASS | FAIL"]
missing = [n for n in need if n not in txt]
assert not missing, missing
'; then
  echo "ok:   review rules keep the claim and verdict forms"
else
  echo "FAIL: docs/reviews/README.md lost the claim or verdict form (ROADMAP D28)"; fail=1
fi

if log=$(if [ -n "${GIT_LOG:-}" ]; then cat "$GIT_LOG"; else
          git log --merges --first-parent --format='%s%x1f%b%x1e' HEAD 2>/dev/null; fi) &&
   printf '%s' "$log" | python3 -c '
import re, sys
recs = [r for r in sys.stdin.read().split("\x1e") if r.strip()]
bad, n = [], 0
for r in recs:
    subj, _, body = r.strip("\n").partition("\x1f")
    if not re.match(r"Merge round \d+.*\(seams [0-9a-f]{7}", subj):
        continue
    n += 1
    lines = [l.strip() for l in body.splitlines()]
    for key in ("Falsified:", "Mutations:"):
        if not any(l.startswith(key) for l in lines):
            bad.append(f"{subj[:60]}: no {key} line")
assert not bad, "; ".join(bad[:4])
print(n)
' >/dev/null; then
  echo "ok:   every merge of a risky round carries the falsifier verdict"
else
  echo "FAIL: a merge whose subject names seams lacks its Falsified:/Mutations: lines (docs/reviews/README.md)"; fail=1
fi

# Milestone retro gate: every phase ROADMAP.md marks done must have a retro,
# the retro must keep its four headings and stay within 20 lines, and the
# always-injected learnings file must stay within 10 rules. The caps only hold
# because they fail here.
if python3 -c '
import glob, re, sys
rows, closed = [], []
for line in open("ROADMAP.md", encoding="utf-8").read().splitlines():
    if not line.startswith("| **P"):
        continue
    cells = [c.strip() for c in line.strip().strip("|").split("|")]
    pid = cells[0].replace("*", "").split()[0]
    rows.append(pid)
    if "done" in cells[-1].replace("*", "").lower():
        closed.append(pid)
assert rows, "no phase rows parsed from ROADMAP.md - parser out of date"
missing = [p for p in closed if not glob.glob(f"docs/retros/{p}-*.md")]
assert not missing, f"closed phases without a retro: {missing}"
heads = ["## What cost the most time",
         "## What a future implementer would get wrong",
         "## Rule change", "## Skip next time"]
for f in sorted(glob.glob("docs/retros/P*-*.md")):
    txt = open(f, encoding="utf-8").read()
    n = len(txt.splitlines())
    assert n <= 20, f"{f}: {n} lines, cap is 20"
    assert not [h for h in heads if h not in txt], f"{f}: lost headings"
print(f"{len(closed)} closed phase(s), {len(rows)} tracked")
'; then
  echo "ok:   closed phases carry a retro within the line cap"
else
  echo "FAIL: retro gate (docs/retros/README.md)"; fail=1
fi

# ROADMAP.md is the state file, not the history (ROADMAP D19). It had grown to 1094 lines,
# most of them closed queue items and review findings that every session then read. Closed
# items are in git log, non-blockers in docs/findings.md. The cap only holds because it
# fails here.
roadmap_lines=$(wc -l <ROADMAP.md)
if [ "$roadmap_lines" -le 320 ] && [ -f docs/findings.md ]; then
  echo "ok:   ROADMAP.md is a state file within its line cap"
else
  echo "FAIL: ROADMAP.md has $roadmap_lines lines (cap 320) or docs/findings.md is missing - history goes to docs/roadmap-archive.md, findings to docs/findings.md"; fail=1
fi

if python3 -c '
lines = [l for l in open("docs/learnings.md", encoding="utf-8").read().splitlines()
         if l.startswith("- ")]
assert 0 < len(lines) <= 10, f"{len(lines)} rules, cap is 10"
for l in lines:
    assert len(l) <= 160, f"rule too long ({len(l)} chars): {l[:40]}..."
print(f"{len(lines)} rules")
'; then
  echo "ok:   learnings capped at 10 one-line rules"
else
  echo "FAIL: docs/learnings.md over the cap - merge or delete a rule"; fail=1
fi

# docs/findings.md holds non-blockers only (ROADMAP item 78, D26): one finding per line,
# `- [tag] text (source)`, at most 200 characters, tag test/perf/doc/decision, at most 40
# lines. A blocker (crash, deadlock, data loss, security, flaky test, wrong result reported as
# success) is a ROADMAP queue item, so a blocker tag or such wording is refused. FINDINGS
# overrides the path, for the experiments.
if FINDINGS="${FINDINGS:-docs/findings.md}" python3 -c '
import os, re
lines = open(os.environ["FINDINGS"], encoding="utf-8").read().splitlines()
bullets = [(n, l) for n, l in enumerate(lines, 1) if l.startswith("- [")]
bad = []
for n, l in bullets:
    m = re.match(r"- \[([a-z-]+)\] \S.* \(\S.*\)$", l)
    if not m:
        bad.append(f"line {n}: not `- [tag] text (source)`")
        continue
    if m.group(1) not in ("test", "perf", "doc", "decision"):
        bad.append(f"line {n}: tag [{m.group(1)}] (a blocker is a ROADMAP queue item)"
                   if m.group(1) in ("crash", "deadlock", "data-loss", "security", "flaky", "wrong-result")
                   else f"line {n}: unknown tag [{m.group(1)}]")
    if len(l) > 200:
        bad.append(f"line {n}: {len(l)} characters (max 200)")
    if re.search(r"crash|deadlock|data[- ]loss|security|flaky|wrong result", l, re.I):
        bad.append(f"line {n}: blocker wording (a blocker is a ROADMAP queue item)")
stray = [n for n, l in enumerate(lines, 1) if l.startswith("- ") and not l.startswith("- [") and n > 17]
bad += [f"line {n}: a bullet without a tag" for n in stray]
rounds = {}
for n, l in bullets:
    m = re.search(r"\(round (\d+)\)$", l)
    if m:
        if m.group(1) in rounds:
            bad.append(f"line {n}: round {m.group(1)} has a line already (line {rounds[m.group(1)]}): one line per round (D28)")
        rounds.setdefault(m.group(1), n)
if len(bullets) > 40:
    bad.append(f"{len(bullets)} finding lines (max 40)")
assert not bad, "; ".join(bad)
print(len(bullets), "findings ok")
'; then
  echo "ok:   docs/findings.md is tagged lines of at most 200 characters, at most 40, no blocker"
else
  echo "FAIL: docs/findings.md breaks its form (docs/findings.md header; ROADMAP item 78)"; fail=1
fi

# AGENTS.md references: a page that names an AGENTS.md section must name one that exists (round 127).
if res=$(python3 tests/docs/agents-refs.py 2>&1); then
  echo "ok:   $res"
else
  echo "FAIL: stale AGENTS.md reference (tests/docs/agents-refs.py):"; echo "$res"; fail=1
fi

# The clean-room hook (AGENTS.md "Two teams", ROADMAP D54): .claude/settings.json runs it, it refuses
# the oracle's tree to everyone but the oracle, and it refuses the oracle every write but a note.
if res=$(python3 tests/docs/clean-room-guard-check.py 2>&1); then
  echo "ok:   the clean-room hook: $res"
else
  echo "FAIL: the clean-room hook (tests/docs/clean-room-guard-check.py):"; echo "$res"; fail=1
fi

# The device hook (AGENTS.md §1, Device): .claude/settings.json runs it, and it refuses rm -r, pm
# clear, flashing, the system partition, the owner's player app and pushes outside our directory.
if res=$(python3 tests/docs/device-guard-check.py 2>&1); then
  echo "ok:   the device hook: $res"
else
  echo "FAIL: the device hook (tests/docs/device-guard-check.py):"; echo "$res"; fail=1
fi

# The writer's cut (briefs/round.md §2): .claude/settings.json runs the hook after every tool call,
# and it speaks at calls 100, 120 and every 20th after, to writers only.
if res=$(python3 tests/docs/writer-limit-check.py 2>&1); then
  echo "ok:   the writer-limit hook: $res"
else
  echo "FAIL: the writer-limit hook (tests/docs/writer-limit-check.py):"; echo "$res"; fail=1
fi

# The gate stamp leaves the docs-only paths out of its code state (tools/test-areas.sh --docs-only): no
# test of another area or tool may read one (round 290: docs/perf.md, read by tests/tools/perf-tools-check.py).
if res=$(python3 tests/docs/docs-only-readers.py 2>&1); then
  echo "ok:   no docs-only path is read outside the docs area: $res"
else
  echo "FAIL: a docs-only path is read by another area (tests/docs/docs-only-readers.py):"; echo "$res"; fail=1
fi

area_done docs
