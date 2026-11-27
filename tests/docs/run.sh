#!/bin/sh
# tests/docs: the repository's process gates: CI wiring, ledger, reviews, retros, ROADMAP cap, learnings, session hook.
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
   grep -q "rea-vibe-config.py --check" tools/preflight.sh &&
   grep -q "cmake --build" tools/preflight.sh; then
  echo "ok:   preflight runs build plus all three gates"
else
  echo "FAIL: tools/preflight.sh lost one of the gates"; fail=1
fi

# # Assumption ledger: structural check so it cannot rot into decoration.
if python3 -c '
import re, sys
txt = open("docs/assumptions.md", encoding="utf-8").read()
rows = [l for l in txt.splitlines() if re.match(r"^\|\s*A\d+\s*\|", l)]
assert rows, "no A-rows"
allowed = {"verified", "open", "invalidated", "projection"}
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

if grep -q "keep / kill / needs-more" docs/spikes/README.md; then
  echo "ok:   spike rules present"
else
  echo "FAIL: docs/spikes/README.md missing verdict rule"; fail=1
fi

# Review process: the artifact template must keep its required fields, and the
# reviewer profile must keep the falsification contract.
if python3 -c '
txt = open("docs/reviews/README.md", encoding="utf-8").read()
need = ["Round:", "Claims under review", "## Verified", "## Not verified",
        "## Verdict", "## Plan impact", "accept-with-fixes"]
missing = [n for n in need if n not in txt]
assert not missing, missing
'; then
  echo "ok:   review artifact template complete"
else
  echo "FAIL: docs/reviews/README.md lost required fields"; fail=1
fi

if python3 -c '
import tomllib
d = tomllib.load(open(".vibe/agents/perf-verifier.toml", "rb"))
assert d["agent_type"] == "subagent"
ins = d["instructions"]
assert "FALSIFICATION" in ins and "accept-with-fixes" in ins
'; then
  echo "ok:   perf-verifier carries the falsification contract"
else
  echo "FAIL: perf-verifier.toml missing the review contract"; fail=1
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

# Session-handover hook: must emit one parseable JSON object (anything else is
# a hook "failure" that silently drops the context).
if python3 tools/session-context.py | python3 -c '
import json, sys
d = json.load(sys.stdin)
ctx = d["hook_specific_output"]["additional_context"]
assert "Derived repository state" in ctx and len(ctx) > 100
'; then
  echo "ok:   session-context hook emits valid JSON"
else
  echo "FAIL: session-context hook output is not a usable payload"; fail=1
fi

# The learnings only help if a new session receives them without being told.
if python3 tools/session-context.py | python3 -c '
import json, sys
ctx = json.load(sys.stdin)["hook_specific_output"]["additional_context"]
head = "learnings (docs/learnings.md,"
assert head in ctx, ctx
body = ctx.split(head, 1)[1].splitlines()[1:]
rules = [l for l in body if l.startswith("- ")]
assert len(rules) >= 5, f"only {len(rules)} rules reached the session"
assert not [l for l in rules if l.startswith("- - ")], "bullets are double-prefixed"
'; then
  echo "ok:   session-context injects the learnings"
else
  echo "FAIL: session-context does not inject docs/learnings.md"; fail=1
fi

# The queue head a session is handed must be the first item still open. It used
# to be the literal item 1, which stayed "next" long after it was closed. Checked
# against ROADMAP.md itself: the reported item is not marked done, and every
# top-level item before it is.
if python3 tools/session-context.py | python3 -c '
import json, re, sys
ctx = json.load(sys.stdin)["hook_specific_output"]["additional_context"]
queue = open("ROADMAP.md", encoding="utf-8").read().split("## Immediate queue", 1)[1].split("\n## ", 1)[0]
items = [(int(m.group(1)), bool(re.search(r"\*\* \*Done", m.group(2))))
         for m in (re.match(r"(\d+)\. (.*)", l) for l in queue.splitlines()) if m]
assert items, "ROADMAP.md has no numbered queue items"
still_open = [n for n, done in items if not done]
head = re.search(r"^- queue item (\d+): (.*)$", ctx, re.M)
if still_open:
    assert head, "no queue head injected although items are open"
    assert int(head.group(1)) == still_open[0], f"hook names item {head.group(1)}, first open is {still_open[0]}"
    assert "*Done" not in head.group(2), "the injected queue head is a done item"
else:
    assert not head and "every item is marked done" in ctx, "drained queue not reported as drained"
'; then
  echo "ok:   session-context names the first open queue item"
else
  echo "FAIL: session-context hands a session a queue item that is already done"; fail=1
fi

if python3 -c '
import tomllib
h = tomllib.load(open(".vibe/hooks.toml", "rb"))["hooks"]
assert any(x["type"] == "session_start" for x in h)
'; then
  echo "ok:   .vibe/hooks.toml declares a session_start hook"
else
  echo "FAIL: .vibe/hooks.toml missing or unparseable"; fail=1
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
if len(bullets) > 40:
    bad.append(f"{len(bullets)} finding lines (max 40)")
assert not bad, "; ".join(bad)
print(len(bullets), "findings ok")
'; then
  echo "ok:   docs/findings.md is tagged lines of at most 200 characters, at most 40, no blocker"
else
  echo "FAIL: docs/findings.md breaks its form (docs/findings.md header; ROADMAP item 78)"; fail=1
fi

area_done docs
