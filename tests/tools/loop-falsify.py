#!/usr/bin/env python3
"""tools/loop/loop.py's guards against a fake claude and a fake gate, the cases its own check
(tests/tools/loop-check.py) leaves open.

Usage: python3 tests/tools/loop-falsify.py <work dir> [<loop.py>]   (last line: LOOP FALSIFY: PASS <n> cases)

The fake claude acts per task id (read from the prompt, or on --resume from the session id):
  101 renames a never-touched file (runtime/shared/x.h) into files: (src/*): blocked, the file stays;
  102 leaves the file its done-when tests untracked: not merged without it;
  103 leaves a tracked change uncommitted that done-when needs: blocked;
  104 changes runtime/shared/y.h although files: names runtime/shared/*.h: blocked;
  105 a seam whose falsifier commits runtime/shared/f.h (outside files:): f.h never reaches main;
  106 a seam whose falsifier answers `Blockers: none` without Falsified:/Mutations:: blocked;
  107 a gate that prints PREFLIGHT: PASS and exits 1 once: red, merged on the second attempt.
Then: the main checkout on another branch stops the loop with nothing merged; the loop run from a
directory outside the repository merges (the merge lock is the repository's, not the cwd's); a loop
interrupted during the gate (SIGINT, SIGTERM, SIGHUP) leaves the main checkout without a half-done merge.
"""
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
for _k in ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_OBJECT_DIRECTORY", "GIT_COMMON_DIR",
           "GIT_ALTERNATE_OBJECT_DIRECTORIES", "GIT_PREFIX"):
    os.environ.pop(_k, None)

FAKE = r'''#!/usr/bin/env python3
import json, os, re, subprocess, sys
args = sys.argv[1:]
agent = args[args.index("--agent") + 1]
resume = args[args.index("--resume") + 1] if "--resume" in args else None
prompt = sys.stdin.read()
tid = re.search(r"sid-(\d+)", resume).group(1) if resume else re.search(r"Loop-Aufgabe (\d+)", prompt).group(1)
sid = f"sid-{tid}-{agent}"
retry = "Vorheriger Versuch" in prompt
def emit(text):
    print(json.dumps({"type": "system", "subtype": "init", "session_id": sid}))
    print(json.dumps({"type": "result", "subtype": "success", "is_error": False, "session_id": sid,
                      "total_cost_usd": 0.1, "result": text}))
    sys.exit(0)
def write(path, text):
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    open(path, "w").write(text)
def commit(path, text, msg):
    write(path, text)
    subprocess.run(["git", "add", path], check=True)
    subprocess.run(["git", "commit", "-q", "-m", msg], check=True)
VERDICT = ("Falsified: abc1234 - PASS\nClaims: C1 holds (t)\nMutations: 1/1; added tests: 1; survivors: none\n"
           "Runs: fast gate PASS\nBlockers: none\nNon-blockers: none")
if agent == "oot-falsifier":
    if tid == "105":
        commit("runtime/shared/f.h", "// falsifier\n", "test: falsify, and a boundary edit")
        emit(VERDICT)
    if tid == "106":
        commit("tests/falsify-106.txt", "pin\n", "test: falsify")
        emit("Blockers: none\nNon-blockers: none")
if tid == "101" and not retry:
    os.makedirs("src", exist_ok=True)
    subprocess.run(["git", "mv", "runtime/shared/x.h", "src/x.h"], check=True)
    subprocess.run(["git", "commit", "-q", "-m", "feat: move x.h"], check=True)
    emit("done")
if tid == "101":
    emit("done")
if tid == "102":
    if not retry:
        commit("src/u.txt", "u\n", "feat: 102")
    write("src/proof.txt", "proof\n")  # never added
    emit("done")
if tid == "103":
    if not retry:
        commit("src/d.txt", "draft\n", "feat: 103")
    write("src/d.txt", "proof\n")  # never committed
    emit("done")
if tid == "104":
    if not retry:
        commit("runtime/shared/y.h", "// y\n", "feat: 104")
    emit("done")
if tid in ("105", "106"):
    commit("src/seam-%s.txt" % tid, "s\n", "feat: seam %s\n\nClaims:\nC1 it holds - t_x\nNot verified: none" % tid)
    emit("done")
if tid == "107":
    commit("src/liar.txt", "honest\n" if retry else "liar\n", "feat: 107")
    emit("done")
if tid in ("201", "301", "401", "501", "601"):
    commit("src/ok-%s.txt" % tid, "ok\n", "feat: %s" % tid)
    emit("done")
sys.exit(1)
'''

GATE = r'''#!/bin/sh
if [ -n "${GATE_MARK:-}" ]; then : > "$GATE_MARK"; sleep 5; fi
if grep -q liar src/liar.txt 2>/dev/null; then echo "PREFLIGHT: PASS"; echo "a step after the verdict failed"; exit 1; fi
echo "PREFLIGHT: PASS"
'''

TASKS = {
    "101-rename": ("rename task", "plain", "true", "src/*"),
    "102-untracked": ("untracked task", "plain", "test -f src/proof.txt", "src/*"),
    "103-uncommitted": ("uncommitted task", "plain", "grep -q proof src/d.txt", "src/*"),
    "104-never": ("never task", "plain", "true", "src/* runtime/shared/*.h"),
    "105-falsifier-path": ("falsifier path task", "seam", "true", "src/* tests/*"),
    "106-no-verdict": ("no verdict task", "seam", "true", "src/* tests/*"),
    "107-liar-gate": ("liar gate task", "plain", "true", "src/*"),
}

cases = 0
fails = []


def check(cond, label):
    global cases
    cases += 1
    if not cond:
        fails.append(label)
        print(f"FAIL: {label}")


def git(repo, *a, check=True):
    return subprocess.run(["git", *a], cwd=repo, capture_output=True, text=True, check=check).stdout


def package(work, name, tasks):
    pkg = work / name
    (pkg / "tasks").mkdir(parents=True)
    for tname, (title, kind, done, files) in tasks.items():
        (pkg / "tasks" / f"{tname}.md").write_text(
            f"---\ntitle: {title}\nkind: {kind}\ndone-when: {done}\nfiles: {files}\n---\nDo {tname}.\n")
    return pkg


def state(pkg):
    p = pkg / "state.json"
    return json.loads(p.read_text()) if p.exists() else {}


def main(work, loop):
    work = Path(work).resolve()
    shutil.rmtree(work, ignore_errors=True)
    repo = work / "repo"
    (repo / "runtime" / "shared").mkdir(parents=True)
    git(repo, "init", "-q", "-b", "main")
    git(repo, "config", "user.name", "t")
    git(repo, "config", "user.email", "t@example.invalid")
    (repo / ".gitignore").write_text(".claude/\nbuild/\n")
    (repo / "runtime" / "shared" / "x.h").write_text("// x\n")
    git(repo, "add", ".")
    git(repo, "commit", "-q", "-m", "Merge round 41: seed (plain)")
    fake, gate = work / "fake-claude", work / "gate.sh"
    fake.write_text(FAKE)
    fake.chmod(0o755)
    gate.write_text(GATE)
    env = dict(os.environ, LOOP_REPO=str(repo), LOOP_CLAUDE=str(fake), LOOP_GATE=f"sh '{gate}'",
               LOOP_LIMIT_SLEEP="0")
    env.pop("GATE_MARK", None)

    # The guards, run from inside the main checkout.
    pkg = package(work, "pkg", TASKS)
    r = subprocess.run([sys.executable, loop, "run", str(pkg)], cwd=repo, env=env, capture_output=True, text=True)
    check(r.returncode == 0, f"run exits 0 (exit {r.returncode}): {r.stdout[-600:]} {r.stderr[-600:]}")
    st = state(pkg)
    files = set(git(repo, "ls-tree", "-r", "--name-only", "main").split())
    check(st.get("101", {}).get("status") == "blocked" and "runtime/shared/x.h" in files,
          f"101: a rename out of runtime/shared/ into files: is blocked, x.h stays: {st.get('101', {}).get('status')}, "
          f"x.h on main {'runtime/shared/x.h' in files}")
    check(st.get("102", {}).get("status") != "merged" or "src/proof.txt" in files,
          f"102: a task whose done-when passes only on an untracked file is not merged without it: "
          f"{st.get('102', {}).get('status')}, proof on main {'src/proof.txt' in files}")
    check(st.get("103", {}).get("status") == "blocked" and "src/d.txt" not in files,
          f"103: an uncommitted tracked change blocks: {st.get('103', {}).get('status')}")
    check(st.get("104", {}).get("status") == "blocked" and "runtime/shared/y.h" not in files,
          f"104: runtime/shared/ blocks although files: names it: {st.get('104', {}).get('status')}")
    check("runtime/shared/f.h" not in files,
          f"105: a falsifier commit outside files: never reaches main: {st.get('105', {}).get('status')}")
    check(st.get("106", {}).get("status") == "blocked" and "src/seam-106.txt" not in files,
          f"106: a verdict without Falsified:/Mutations: blocks: {st.get('106', {}).get('status')}")
    check((st.get("107", {}).get("status"), st.get("107", {}).get("attempts")) == ("merged", 2)
          and (repo / "src" / "liar.txt").read_text() == "honest\n",
          f"107: a gate that prints PREFLIGHT: PASS and exits 1 is red: {st.get('107')}")
    check(git(repo, "status", "--porcelain").strip() == "", "the main checkout is clean after the run")

    # The main checkout on another branch: the loop stops, nothing is merged anywhere.
    main_head = git(repo, "rev-parse", "main").strip()
    git(repo, "checkout", "-q", "-b", "other")
    pkg3 = package(work, "pkg3", {"301-ok": ("ok task", "plain", "true", "src/*")})
    subprocess.run([sys.executable, loop, "run", str(pkg3)], cwd=repo, env=env, capture_output=True, text=True)
    check(git(repo, "rev-parse", "other").strip() == main_head and git(repo, "rev-parse", "main").strip() == main_head,
          "the main checkout on another branch: nothing merged into it or into main")
    git(repo, "checkout", "-q", "main")
    git(repo, "branch", "-q", "-D", "other")

    # Run from a directory outside the repository (tmux's pane, a worktree, a cron job).
    outside = work / "elsewhere"
    outside.mkdir()
    pkg2 = package(work, "pkg2", {"201-ok": ("ok task", "plain", "true", "src/*")})
    r = subprocess.run([sys.executable, loop, "run", str(pkg2)], cwd=outside, env=env, capture_output=True, text=True)
    check(r.returncode == 0 and state(pkg2).get("201", {}).get("status") == "merged",
          f"the loop run from outside the repository merges: exit {r.returncode}, "
          f"{state(pkg2).get('201', {}).get('status')}: {r.stderr.strip().splitlines()[-1:] if r.stderr else ''}")

    # Interrupted while the gate runs on the merged tree: Ctrl-C in its tmux pane (SIGINT), the
    # pane or session killed (SIGHUP), a kill or shutdown (SIGTERM).
    for sig, tid in ((signal.SIGINT, "401"), (signal.SIGTERM, "501"), (signal.SIGHUP, "601")):
        mark = work / f"gate-started-{tid}"
        pkgi = package(work, f"pkg{tid}", {f"{tid}-ok": ("ok task", "plain", "true", "src/*")})
        p = subprocess.Popen([sys.executable, loop, "run", str(pkgi)], cwd=repo,
                             env=dict(env, GATE_MARK=str(mark)), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        t0 = time.time()
        while not mark.exists() and p.poll() is None and time.time() - t0 < 30:
            time.sleep(0.05)
        p.send_signal(sig)
        p.wait(timeout=30)
        time.sleep(6)  # the gate (its own session) ends
        merging = (Path(git(repo, "rev-parse", "--absolute-git-dir").strip()) / "MERGE_HEAD").exists()
        check(mark.exists() and not merging and git(repo, "status", "--porcelain", "--untracked-files=no").strip() == "",
              f"{sig.name} during the gate leaves no half-done merge in the main checkout: MERGE_HEAD {merging}")
        git(repo, "merge", "--abort", check=False)

    if fails:
        print(f"LOOP FALSIFY: FAIL {len(fails)} of {cases}")
        return 1
    print(f"LOOP FALSIFY: PASS {cases} cases")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else str(ROOT / "tools" / "loop" / "loop.py")))
