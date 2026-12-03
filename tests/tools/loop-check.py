#!/usr/bin/env python3
"""tools/loop/loop.py against a fake claude and a fake gate in a throwaway git repository.

Usage: python3 tests/tools/loop-check.py <work dir>   (last line: LOOP CHECK: PASS <n> cases)

The fake claude (written below) reads its task from the prompt, or on --resume from the session id,
and acts per task: 001 commits inside files: (merged at once), 002 misses done-when once (merged on
the second attempt), 003 always touches a path outside files: (blocked, worktree kept), 004 is a seam
whose falsifier adds a test and finds no blocker (the review branch is merged, the subject names the
seam, the body carries the verdict), 005 hits a usage limit once (resumed, merged at once), 006 makes
the gate red once (merge aborted, merged on the second attempt), 007 is a seam whose falsifier names
a blocker (blocked), 008 makes the gate exit 0 without its verdict line once (red, merged on the
second attempt). Then: a second run does nothing, a STOP file ends a run before its first task,
and `check` refuses a broken package.
"""
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LOOP = ROOT / "tools" / "loop" / "loop.py"
# Under the pre-commit hook GIT_INDEX_FILE and friends point at this repository: the throwaway
# repository's git must not see them.
for _k in ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_OBJECT_DIRECTORY", "GIT_COMMON_DIR",
           "GIT_ALTERNATE_OBJECT_DIRECTORIES", "GIT_PREFIX"):
    os.environ.pop(_k, None)
SEAM_RE = re.compile(r"Merge round \d+.*\(seams [0-9a-f]{7}")  # tests/docs/run.sh's rule

FAKE = r'''#!/usr/bin/env python3
import json, os, re, subprocess, sys
args = sys.argv[1:]
agent = args[args.index("--agent") + 1]
resume = args[args.index("--resume") + 1] if "--resume" in args else None
prompt = sys.stdin.read()
with open(os.environ["FAKE_CALLS"], "a") as f:
    f.write(json.dumps({"agent": agent, "resume": resume, "args": args, "cwd": os.getcwd()}) + "\n")
tid = re.search(r"sid-(\d+)", resume).group(1) if resume else re.search(r"Loop-Aufgabe (\d+)", prompt).group(1)
sid = f"sid-{tid}-{agent}"
retry = "Vorheriger Versuch" in prompt
def emit(text, err=False):
    print(json.dumps({"type": "system", "subtype": "init", "session_id": sid}))
    print(json.dumps({"type": "result", "subtype": "error_during_execution" if err else "success",
                      "is_error": err, "session_id": sid, "total_cost_usd": 0.5, "result": text}))
    sys.exit(1 if err else 0)
def commit(path, text, msg):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "w").write(text)
    subprocess.run(["git", "add", path], check=True)
    subprocess.run(["git", "commit", "-q", "-m", msg], check=True)
if agent == "oot-falsifier":
    commit("tests/falsify-%s.txt" % tid, "pin\n", "test: falsify")
    blk = "none" if tid == "004" else "C1 breaks on an empty list (repro: s_empty)"
    emit("Falsified: abc1234 — PASS\nClaims: C1 holds (t)\nMutations: 2/2; added tests: 1; survivors: none\n"
         "Runs: fast gate PASS\nBlockers: %s\nNon-blockers: falsifier nb %s" % (blk, tid))
if tid == "001":
    commit("src/ok.txt", "ok\n", "feat: ok")
    emit("Commit(s): x\nNon-blockers: writer nb 001")
if tid == "002":
    commit("src/fixed-002" if retry else "src/r002.txt", "x\n", "feat: 002")
    emit("done")
if tid == "003":
    commit("secret/x-%d.txt" % (2 if retry else 1), "x\n", "feat: 003")
    emit("done")
if tid in ("004", "007"):
    commit("src/seam-%s.txt" % tid, "s\n", "feat: seam %s\n\nClaims:\nC1 it holds - t_x\nNot verified: none" % tid)
    emit("done")
if tid == "005":
    if not resume:
        emit("Claude usage limit reached; resets at 5pm", err=True)
    commit("src/limit.txt", "x\n", "feat: 005")
    emit("done")
if tid == "006":
    commit("src/gate.txt", "good\n" if retry else "bad\n", "feat: 006")
    emit("done")
if tid == "008":
    commit("src/quiet.txt", "loud\n" if retry else "quiet\n", "feat: 008")
    emit("done")
emit("unknown task", err=True)
'''

GATE = r'''#!/bin/sh
if grep -q quiet src/quiet.txt 2>/dev/null; then echo "a gate that ends 0 without its verdict"; exit 0; fi
if grep -q bad src/gate.txt 2>/dev/null; then echo "FAIL: gate.txt is bad"; echo "PREFLIGHT: FAIL"; exit 1; fi
echo "PREFLIGHT: PASS"
'''

TASKS = {
    "001-ok": ("ok task", "plain", "test -f src/ok.txt", "src/*"),
    "002-retry": ("retry task", "plain", "test -f src/fixed-002", "src/*"),
    "003-bad": ("bad task", "plain", "true", "src/*"),
    "004-seam": ("seam task", "seam", "true", "src/* tests/*"),
    "005-limit": ("limit task", "plain", "test -f src/limit.txt", "src/*"),
    "006-gate": ("gate task", "plain", "true", "src/*"),
    "007-blocker": ("blocker task", "seam", "true", "src/*"),
    "008-quiet": ("quiet gate task", "plain", "true", "src/*"),
}

cases = 0
fails = []


def check(cond, label):
    global cases
    cases += 1
    if not cond:
        fails.append(label)
        print(f"FAIL: {label}")


def git(repo, *a):
    return subprocess.run(["git", *a], cwd=repo, capture_output=True, text=True, check=True).stdout


def main(work):
    work = Path(work).resolve()
    shutil.rmtree(work, ignore_errors=True)
    repo, pkg = work / "repo", work / "pkg"
    repo.mkdir(parents=True)
    git(repo, "init", "-q", "-b", "main")
    git(repo, "config", "user.name", "t")
    git(repo, "config", "user.email", "t@example.invalid")
    (repo / ".gitignore").write_text(".claude/\nbuild/\n")
    (repo / "README").write_text("x\n")
    git(repo, "add", ".")
    git(repo, "commit", "-q", "-m", "Merge round 41: seed (plain)\n\nA body may name round 999 as an example.")
    fake, gate, calls = work / "fake-claude", work / "gate.sh", work / "calls.jsonl"
    fake.write_text(FAKE)
    fake.chmod(0o755)
    gate.write_text(GATE)
    (pkg / "tasks").mkdir(parents=True)
    for name, (title, kind, done, files) in TASKS.items():
        (pkg / "tasks" / f"{name}.md").write_text(
            f"---\ntitle: {title}\nkind: {kind}\ndone-when: {done}\nfiles: {files}\n---\nDo {name}.\n")
    env = dict(os.environ, LOOP_REPO=str(repo), LOOP_CLAUDE=str(fake), LOOP_GATE=f"sh '{gate}'",
               LOOP_LIMIT_SLEEP="0", FAKE_CALLS=str(calls))

    r = subprocess.run([sys.executable, str(LOOP), "check", str(pkg)], env=env, capture_output=True, text=True)
    check(r.returncode == 0, f"check accepts the package: {r.stdout}")
    r = subprocess.run([sys.executable, str(LOOP), "run", str(pkg)], env=env, capture_output=True, text=True)
    check(r.returncode == 0, f"run exits 0 (exit {r.returncode}): {r.stdout[-800:]} {r.stderr[-800:]}")
    state = json.loads((pkg / "state.json").read_text())
    want = {"001": ("merged", 1), "002": ("merged", 2), "003": ("blocked", 2), "004": ("merged", 1),
            "005": ("merged", 1), "006": ("merged", 2), "007": ("blocked", 1),
            "008": ("merged", 2)}
    for tid, (status, att) in want.items():
        s = state.get(tid, {})
        check((s.get("status"), s.get("attempts")) == (status, att),
              f"task {tid}: {status} after {att} attempts, got {s.get('status')} after {s.get('attempts')}"
              f" ({s.get('note', '')[:120]})")
    rounds = [state[t]["round"] for t in sorted(state)]
    check(rounds == list(range(42, 50)), f"rounds 42..49 in order, one per task: {rounds}")

    log = git(repo, "log", "--first-parent", "--format=%s%x1f%b%x1e", "main")
    merges = [r.strip("\n").partition("\x1f") for r in log.split("\x1e") if r.strip()]
    subjects = [m[0] for m in merges]
    check(sum(s.startswith("Merge round") for s in subjects) == 7,
          f"six loop merges plus the seed on main's first-parent line: {subjects}")
    check("Merge round 42: ok task (plain)" in subjects, "a plain task's merge subject")
    seam = [m for m in merges if m[0].startswith("Merge round 45:")]
    check(bool(seam) and SEAM_RE.match(seam[0][0]) is not None,
          f"the seam merge names its seam commit as tests/docs requires: {seam[:1]}")
    body = seam[0][2] if seam else ""
    check("Falsified:" in body and "Mutations:" in body and "Blockers: none" in body,
          "the seam merge body carries the falsifier's verdict")
    check((repo / "tests" / "falsify-004.txt").exists(), "the falsifier's test reached main with the review branch")
    check(not (repo / "src" / "seam-007.txt").exists() and not (repo / "secret").exists(),
          "nothing of a blocked task reached main")
    check((repo / "src" / "gate.txt").read_text() == "good\n", "the red gate's merge was aborted, the fixed one merged")
    check((repo / "src" / "quiet.txt").read_text() == "loud\n",
          "a gate that exits 0 without PREFLIGHT: PASS is red, not green")
    check(git(repo, "status", "--porcelain").strip() == "", "the main checkout is clean after the run")

    wts = git(repo, "worktree", "list", "--porcelain")
    # Anchored at the line's end: run inside a loop worktree, the throwaway repository's own path
    # holds ".../worktrees/loop-round-NNN/..." too.
    kept = sorted(re.findall(r"^worktree .*/(loop-(?:round|review)-\d+)$", wts, re.M))
    check(kept == ["loop-review-48", "loop-round-44", "loop-round-48"],
          f"only the blocked tasks' worktrees are kept: {kept}")
    branches = git(repo, "for-each-ref", "--format=%(refname:short)", "refs/heads/").split()
    check(sorted(branches) == ["feat/loop-round-44", "feat/loop-round-48", "main", "review/round-48"],
          f"merged tasks' branches are deleted: {branches}")

    nb = (pkg / "nonblockers.md").read_text()
    check("writer nb 001" in nb and "falsifier nb 004" in nb, f"Non-blockers lines collected: {nb!r}")
    prog = (pkg / "fortschritt.md").read_text()
    check(prog.count(" merged (") == 6 and prog.count(" blocked (") == 2, "fortschritt has one end line per task")

    cl = [json.loads(l) for l in calls.read_text().splitlines()]
    check(all("Bash(git push:*)" in c["args"] and "--permission-mode" in c["args"] for c in cl),
          "every claude run gets the deny list and the permission mode")
    check(any(c["resume"] == "sid-005-oot-writer" for c in cl), "the usage limit resumed the same session")
    check(all("/.claude/worktrees/loop-" in c["cwd"] for c in cl),
          "every claude run works in a loop worktree, never in the main checkout")
    fals = [c for c in cl if c["agent"] == "oot-falsifier"]
    check(len(fals) == 2 and all("opus" in c["args"] for c in fals), "two falsifier runs, both opus")

    n_calls = len(cl)
    r = subprocess.run([sys.executable, str(LOOP), "run", str(pkg)], env=env, capture_output=True, text=True)
    check(r.returncode == 0 and len(calls.read_text().splitlines()) == n_calls,
          "a second run of a finished package starts no claude")

    pkg2 = work / "pkg2"
    (pkg2 / "tasks").mkdir(parents=True)
    shutil.copy(pkg / "tasks" / "001-ok.md", pkg2 / "tasks" / "001-ok.md")
    (pkg2 / "STOP").write_text("")
    subprocess.run([sys.executable, str(LOOP), "run", str(pkg2)], env=env, capture_output=True, text=True)
    st2 = json.loads((pkg2 / "state.json").read_text()) if (pkg2 / "state.json").exists() else {}
    check(st2.get("001", {}).get("status", "pending") == "pending" and len(calls.read_text().splitlines()) == n_calls,
          "a STOP file ends the run before its first task")

    bad = work / "bad"
    (bad / "tasks").mkdir(parents=True)
    (bad / "tasks" / "001-x.md").write_text("---\ntitle: x\nkind: odd\nfiles: runtime/*\n---\n\n")
    r = subprocess.run([sys.executable, str(LOOP), "check", str(bad)], env=env, capture_output=True, text=True)
    errs = r.stdout
    check(r.returncode == 1 and "done-when" in errs and "kind must be" in errs and "never-touched" in errs
          and "brief is empty" in errs, f"check refuses a broken package: {errs}")

    if fails:
        print(f"LOOP CHECK: FAIL {len(fails)} of {cases}")
        return 1
    print(f"LOOP CHECK: PASS {cases} cases")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
