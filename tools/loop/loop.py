#!/usr/bin/env python3
"""The task loop: works through a package of cut tasks, one fresh headless `claude -p` per task.

The shell decides the flow, the model only does the work. Per task, in order:
  1. a worktree `.claude/worktrees/loop-round-NNN` on a new branch `feat/loop-round-NNN` from main
     (NNN: the next round number, `git log --all`, AGENTS.md / oot-orchestrate reference.md §B);
  2. the writer: `claude -p --agent oot-writer` in that worktree, the brief on stdin;
  3. the loop's own checks: at least one commit, a clean tree, every changed path inside the task's
     `files:` and none of the never-touched paths, the task's `done-when:` command exits 0;
  4. a `kind: seam` task: `claude -p --agent oot-falsifier` on `review/round-NNN`; its verdict
     (docs/reviews/README.md) must say `Blockers: none`, else the task is blocked (review cap: one
     falsification, its blockers go to the integrator);
  5. the merge in the main checkout, under a lock: `git merge --no-ff --no-commit`, the full gate
     (`sh tools/preflight.sh`, exit 0 and `PREFLIGHT: PASS`), then the merge commit
     `Merge round NNN: <title> (plain|seams <hash>…)` with the verdict in its body;
  6. worktrees and branches removed; one line in `fortschritt.md`, the writer's and the
     falsifier's `Non-blockers:` lines in `nonblockers.md` (the integrator triages them).
A failed check, a merge conflict or a red gate retries the writer once (fresh session, same branch,
the failure in its brief); after `max-attempts` the task is `blocked` and its worktree is kept.
A usage limit sleeps and resumes the same session (`--resume`). The loop never touches the device,
ROADMAP.md or docs/findings.md; the package's ROADMAP item is the integrator's bookkeeping.

Package: runs/loop/<name>/ (gitignored). tasks/<id>-<slug>.md, a header and the brief:
  ---
  title: dsp: PULSE events signalled   (the merge subject's goal)
  kind: plain                          (plain | seam)
  done-when: sh tests/run.sh guest     (a shell command in the worktree, exit 0 = done)
  files: runtime/hle/* tests/guest/* docs/hle-services.md   (fnmatch patterns, space separated)
  model: sonnet                        (optional; default sonnet for plain, opus for seam)
  effort: medium                       (optional)
  budget: 20                           (optional, USD per claude run; default 25)
  ---
  <the round-specific brief: work-source line, goal, what is known, design decisions>
The loop writes state.json, log/, fortschritt.md and nonblockers.md next to tasks/. A file named
STOP in the package ends the loop after the running task.

Usage:
  python3 tools/loop/loop.py init <package>     create the package dir with one example task
  python3 tools/loop/loop.py check <package>    parse every task, print errors (exit 1 on any)
  python3 tools/loop/loop.py run <package>      the loop (sh tools/loop/start.sh runs it in tmux)
  python3 tools/loop/loop.py status <package>   one line per task and the last log lines
Environment (tests and tuning): LOOP_REPO (the main checkout; default: this repository),
LOOP_CLAUDE (the claude binary), LOOP_GATE (the full gate command), LOOP_LIMIT_SLEEP (seconds,
default 1800), LOOP_MAX_RESUMES (default 6), LOOP_TASK_TIMEOUT (seconds per claude run, default
10800), LOOP_DONE_TIMEOUT (seconds for done-when, default 3600), LOOP_MAX_ATTEMPTS (default 2).
"""
import fcntl
import fnmatch
import json
import os
import re
import signal
import subprocess
import sys
import time
from pathlib import Path

# A git hook (the pre-commit gate runs this file's test) exports variables that point every git
# below at the hook's repository and index; the loop names its repository by path instead.
for _k in ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_OBJECT_DIRECTORY", "GIT_COMMON_DIR",
           "GIT_ALTERNATE_OBJECT_DIRECTORIES", "GIT_PREFIX"):
    os.environ.pop(_k, None)
HERE = Path(__file__).resolve().parent
REPO = Path(os.environ.get("LOOP_REPO") or HERE.parent.parent).resolve()
CLAUDE = os.environ.get("LOOP_CLAUDE", "claude")
GATE = os.environ.get("LOOP_GATE", "sh tools/preflight.sh")
LIMIT_SLEEP = int(os.environ.get("LOOP_LIMIT_SLEEP", "1800"))
MAX_RESUMES = int(os.environ.get("LOOP_MAX_RESUMES", "6"))
TASK_TIMEOUT = int(os.environ.get("LOOP_TASK_TIMEOUT", "10800"))
DONE_TIMEOUT = int(os.environ.get("LOOP_DONE_TIMEOUT", "3600"))
MAX_ATTEMPTS = int(os.environ.get("LOOP_MAX_ATTEMPTS", "2"))

# Paths no loop task may change (AGENTS.md §8: guest.h is the owner's, runtime/shared/ the
# integrator's; ROADMAP.md and docs/findings.md are the integrator's bookkeeping).
NEVER = ["runtime/guest/guest.h", "runtime/shared/*", "ROADMAP.md", "docs/findings.md"]
# The device stays with the orchestrator and the owner (AGENTS.md §1 Device); no push, no
# sub-agents. Passed to every claude run; the brief says the same in words.
DENY = ["Agent", "Workflow", "Skill", "Artifact", "ArtifactData", "ArtifactComments",
        "Bash(adb:*)", "Bash(" + os.path.expanduser("~/Tools/android-sdk/platform-tools/adb") + ":*)",
        "Bash(make device-info:*)", "Bash(git push:*)", "Bash(git checkout main:*)",
        "Bash(git switch main:*)"]
LIMIT_RE = re.compile(r"usage limit|rate.limit|limit reached|overloaded|\b429\b|\b529\b", re.I)
HEADER_KEYS = {"title", "kind", "done-when", "files", "model", "effort", "budget"}
VERDICT_KEYS = ("Falsified:", "Claims:", "Mutations:", "Runs:", "Blockers:", "Non-blockers:")


def now():
    return time.strftime("%Y-%m-%d %H:%M")


def git(*args, cwd=REPO, check=True):
    r = subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True)
    if check and r.returncode != 0:
        raise RuntimeError(f"git {' '.join(args)}: {r.stderr.strip() or r.stdout.strip()}")
    return r


def run_cmd(cmd, cwd, log, timeout, stdin_text=None):
    """Runs cmd (a list, or a string for sh -c) in its own process group; output to log.
    Returns the exit code, 124 on timeout (the whole group is killed)."""
    if isinstance(cmd, str):
        cmd = ["sh", "-c", cmd]
    with open(log, "a", encoding="utf-8") as out:
        p = subprocess.Popen(cmd, cwd=cwd, stdout=out, stderr=subprocess.STDOUT,
                             stdin=subprocess.PIPE if stdin_text is not None else subprocess.DEVNULL,
                             text=True, start_new_session=True)
        try:
            if stdin_text is not None:
                p.stdin.write(stdin_text)
                p.stdin.close()
            return p.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            os.killpg(p.pid, signal.SIGKILL)
            p.wait()
            out.write(f"\nloop: killed after {timeout} s\n")
            return 124
        except BaseException:
            # The child runs in its own session, so the loop's end (Ctrl-C, SIGTERM, the tmux pane
            # closed) would leave it working on unattended: take its whole group down too.
            try:
                os.killpg(p.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            raise


def tail(path, n=60):
    try:
        lines = Path(path).read_text(encoding="utf-8", errors="replace").splitlines()
    except FileNotFoundError:
        return ""
    return "\n".join(lines[-n:])


# --- the package -----------------------------------------------------------------------------

def parse_task(path):
    """Returns (task dict, errors)."""
    text = path.read_text(encoding="utf-8")
    errs = []
    m = re.match(r"---\n(.*?)\n---\n(.*)", text, re.S)
    if not m:
        return None, [f"{path.name}: no '---' header"]
    hdr = {}
    for line in m.group(1).splitlines():
        if not line.strip():
            continue
        k, sep, v = line.partition(":")
        k = k.strip()
        if not sep or k not in HEADER_KEYS:
            errs.append(f"{path.name}: unknown header line '{line}'")
            continue
        hdr[k] = v.strip()
    for k in ("title", "kind", "done-when", "files"):
        if not hdr.get(k):
            errs.append(f"{path.name}: '{k}:' missing")
    kind = hdr.get("kind", "")
    if kind and kind not in ("plain", "seam"):
        errs.append(f"{path.name}: kind must be plain or seam, not '{kind}'")
    files = hdr.get("files", "").split()
    for f in files:
        if any(fnmatch.fnmatch(n.rstrip("*"), f) or f == n for n in NEVER):
            errs.append(f"{path.name}: files: '{f}' reaches a never-touched path ({' '.join(NEVER)})")
    try:
        budget = float(hdr.get("budget", "25"))
    except ValueError:
        errs.append(f"{path.name}: budget must be a number")
        budget = 25.0
    tid = path.stem.split("-", 1)[0]
    task = {"id": tid, "file": path.name, "title": hdr.get("title", ""), "kind": kind,
            "done_when": hdr.get("done-when", ""), "files": files,
            "model": hdr.get("model") or ("opus" if kind == "seam" else "sonnet"),
            "effort": hdr.get("effort", ""), "budget": budget, "brief": m.group(2).strip()}
    if not m.group(2).strip():
        errs.append(f"{path.name}: the brief is empty")
    return task, errs


def load_tasks(pkg):
    tasks, errs, ids = [], [], set()
    tdir = pkg / "tasks"
    if not tdir.is_dir():
        return [], [f"{tdir}: no tasks directory"]
    for p in sorted(tdir.glob("*.md")):
        t, e = parse_task(p)
        errs += e
        if t:
            if t["id"] in ids:
                errs.append(f"{p.name}: id {t['id']} used twice")
            ids.add(t["id"])
            tasks.append(t)
    if not tasks and not errs:
        errs.append(f"{tdir}: no task files")
    return tasks, errs


class State:
    def __init__(self, pkg):
        self.path = pkg / "state.json"
        self.d = json.loads(self.path.read_text()) if self.path.exists() else {}

    def get(self, tid):
        return self.d.setdefault(tid, {"status": "pending", "attempts": 0, "cost": 0.0})

    def save(self):
        tmp = self.path.with_suffix(".tmp")
        tmp.write_text(json.dumps(self.d, indent=1, sort_keys=True))
        tmp.replace(self.path)


def note(pkg, line):
    with open(pkg / "fortschritt.md", "a", encoding="utf-8") as f:
        f.write(f"- {now()} {line}\n")
    print(f"loop: {line}", flush=True)


# --- claude ----------------------------------------------------------------------------------

def read_result(log):
    """The last result event of a stream-json log: (dict or None, session id or None)."""
    res, sid = None, None
    try:
        for line in Path(log).read_text(encoding="utf-8", errors="replace").splitlines():
            if not line.startswith("{"):
                continue
            try:
                e = json.loads(line)
            except ValueError:
                continue
            sid = e.get("session_id") or sid
            if e.get("type") == "result":
                res = e
    except FileNotFoundError:
        pass
    return res, sid


def claude(task, agent, prompt, cwd, log_base, st):
    """One claude run, resumed across usage limits. Returns (ok, result text)."""
    sid = None
    for n in range(MAX_RESUMES + 1):
        log = f"{log_base}-{n}.jsonl"
        cmd = [CLAUDE, "-p", "--agent", agent, "--model", task["model"], "--permission-mode", "auto",
               "--output-format", "stream-json", "--verbose", "--max-budget-usd", str(task["budget"])]
        if task["effort"]:
            cmd += ["--effort", task["effort"]]
        if sid:
            cmd += ["--resume", sid]
        cmd += ["--disallowedTools", *DENY]
        text = prompt if not sid else "Weiter: setze die Aufgabe dort fort, wo du unterbrochen wurdest."
        rc = run_cmd(cmd, cwd, log, TASK_TIMEOUT, stdin_text=text)
        res, sid2 = read_result(log)
        sid = sid2 or sid
        st["session"] = sid
        if res is not None:
            st["cost"] = round(st.get("cost", 0.0) + float(res.get("total_cost_usd") or 0.0), 4)
        body = (res or {}).get("result") or ""
        if res is not None and not res.get("is_error") and rc == 0:
            return True, body
        if LIMIT_RE.search(body) or LIMIT_RE.search(tail(log, 20)):
            if not sid:
                return False, f"usage limit before a session existed (exit {rc})"
            print(f"loop: usage limit in {agent}, sleeping {LIMIT_SLEEP} s, then --resume {sid}", flush=True)
            time.sleep(LIMIT_SLEEP)
            continue
        return False, f"{agent} ended with exit {rc}, {(res or {}).get('subtype', 'no result')}: {body[-1500:]}"
    return False, f"{agent}: still limited after {MAX_RESUMES} resumes"


def field(text, key):
    for line in (text or "").splitlines():
        s = line.strip().lstrip("-* ").strip("`")
        if s.startswith(key):
            return s[len(key):].strip()
    return None


# --- one task --------------------------------------------------------------------------------

def next_round(state):
    """One past every round named in history, in a branch name or already given out by this package
    (a blocked task keeps its round and branch, and its commits need not name it)."""
    # Subjects only, as reference.md §B counts: a body may mention a round as an example ("round 999").
    out = git("log", "--all", "--format=%s").stdout + "\n"
    out += git("for-each-ref", "--format=%(refname:short)", "refs/heads/").stdout
    nums = [int(n) for n in re.findall(r"round[ -](\d+)", out)]
    nums += [s["round"] for s in state.d.values() if s.get("round")]
    return max(nums, default=0) + 1


def writer_prompt(task, pkg, st, failure):
    r = st["round"]
    lines = [
        f"Loop-Aufgabe {task['id']} aus Paket {pkg.name} (Round {r}). Ein Durchlauf der tmux-Schleife "
        "`tools/loop/loop.py`: Niemand liest deinen Bericht live; die Schleife prüft selbst.",
        f"- Basis: main bei {st['base']}. Du bist schon auf Branch `{st['branch']}` in diesem Worktree "
        "(nicht wechseln, keinen neuen Branch).",
        f"- Ziel: {task['title']}",
        f"- Fertig wenn: `{task['done_when']}` im Worktree mit Exit 0 endet (die Schleife führt das aus).",
        f"- Erlaubte Pfade (fnmatch): {' '.join(task['files'])}. Alles andere bricht die Aufgabe ab; "
        f"nie: {' '.join(NEVER)}.",
        f"- Art: {task['kind']}." + (" Seam-Commits tragen ihren `Claims:`-Block (docs/reviews/README.md); "
                                    "ein unabhängiger Falsifier prüft sie danach." if task["kind"] == "seam" else
                                    " Kein Seam: wenn sich einer zeigt, STOP und im Bericht melden."),
        "- Alles committen (ein Commit pro Schritt mit Test, Hooks an, nie --no-verify); "
        "nichts mergen, nicht pushen, kein Gerät (kein adb), ROADMAP.md und docs/findings.md nicht ändern.",
        f"- Scratch: `build/loop-scratch/` im Worktree. Die Bauordner des Worktrees sind deine.",
        "- Review-Regel: eine Prüfung, eine Nachprüfung, danach nur Blocker. Nicht-Blocker gehören in die "
        "Zeile `Non-blockers:` deines Berichts.",
        "- Ende: der Bericht in der Form aus briefs/common.md (≤ 14 Zeilen).",
        "", "Brief:", task["brief"]]
    if failure:
        lines += ["", "Vorheriger Versuch gescheitert (die Commits auf dem Branch sind noch da; "
                  "baue darauf auf oder korrigiere sie):", "```", failure[-4000:], "```"]
    return "\n".join(lines)


def falsifier_prompt(task, pkg, st, seams):
    r = st["round"]
    return "\n".join([
        f"Loop-Aufgabe {task['id']} aus Paket {pkg.name}, Round {r}. Du bist der Falsifier.",
        f"- Du bist schon auf Branch `review/round-{r}` in diesem Worktree (vom Ende des Slices); "
        "merge zuerst `main` hinein (briefs/falsify.md, Setup).",
        f"- Seam-Commits: {', '.join(seams)}. Ziel des Slices: {task['title']}.",
        "- Kein Gerät (kein adb), nichts pushen, nichts nach main mergen.",
        "- Review-Regel: eine Falsifikation, keine weitere Runde; Nicht-Blocker in die Zeile `Non-blockers:`.",
        "- Antworte am Ende nur mit dem Urteil (≤ 12 Zeilen, Form aus docs/reviews/README.md), "
        "jede Zeile beginnt mit ihrem Feldnamen."])


def path_problem(base, head, cwd, allowed):
    """'' or why base..head changes a never-touched path or one outside allowed. --no-renames: a
    rename lists its old path too, so moving a never-touched file away is seen as touching it."""
    changed = [p for p in git("diff", "--no-renames", "--name-only", f"{base}..{head}", cwd=cwd).stdout.split("\n")
               if p]
    never = [p for p in changed if any(fnmatch.fnmatch(p, g) for g in NEVER)]
    if never:
        return f"verbotene Pfade geändert: {' '.join(never)}"
    outside = [p for p in changed if not any(fnmatch.fnmatch(p, g) for g in allowed)]
    if outside:
        return f"Pfade außerhalb von files: ({' '.join(allowed)}): {' '.join(outside)}"
    return ""


def check_branch(task, st, wt, log):
    """The loop's own checks after the writer. Returns '' or the failure text."""
    base = st["base"]
    n = int(git("rev-list", "--count", f"{base}..HEAD", cwd=wt).stdout.strip() or 0)
    if n == 0:
        return "keine Commits auf dem Branch"
    # Untracked files count: done-when runs on this tree, and a file it needs that was never
    # committed would pass here and be missing on main.
    dirty = git("status", "--porcelain", cwd=wt).stdout.strip()
    if dirty:
        return f"nicht committete oder nicht getrackte Dateien:\n{dirty}"
    bad = path_problem(base, "HEAD", wt, task["files"])
    if bad:
        return bad
    Path(log).write_text("")
    rc = run_cmd(task["done_when"], wt, log, DONE_TIMEOUT)
    if rc != 0:
        return f"done-when `{task['done_when']}` endete mit Exit {rc}:\n{tail(log, 60)}"
    return ""


def merge(task, st, src, body, log):
    """Merges src into main in the main checkout under the lock, the full gate on the merged tree.
    Returns '' or the failure text."""
    # --git-common-dir may be relative (".git"): relative to REPO, never to the process's cwd.
    lock = open((REPO / git("rev-parse", "--git-common-dir").stdout.strip()).resolve() / "oot-loop-merge.lock", "w")
    fcntl.flock(lock, fcntl.LOCK_EX)
    started = committed = False
    try:
        head = git("symbolic-ref", "--short", "HEAD", check=False).stdout.strip()
        if head != "main":
            raise SystemExit(f"loop: the main checkout {REPO} is on '{head}', not main — stopping")
        r = git("merge", "--no-ff", "--no-commit", src, check=False)
        started = True
        if r.returncode != 0:
            git("merge", "--abort", check=False)
            return f"Merge von {src} in main scheitert (main ist weitergelaufen?): {r.stdout.strip()} {r.stderr.strip()}\n" \
                   "Merge `main` in deinen Branch und löse die Konflikte."
        Path(log).write_text("")
        rc = run_cmd(GATE, REPO, log, DONE_TIMEOUT)
        out = Path(log).read_text(encoding="utf-8", errors="replace")
        if rc != 0 or not re.search(r"^PREFLIGHT: PASS", out, re.M):
            git("merge", "--abort", check=False)
            fails = "\n".join(l for l in out.splitlines() if l.startswith(("FAIL", "PREFLIGHT")))
            return f"das volle Gate auf dem gemergten Baum ist rot (Exit {rc}):\n{fails or tail(log, 40)}"
        r = subprocess.run(["git", "commit", "-q", "-F", "-"], cwd=REPO, input=body,
                           capture_output=True, text=True)
        if r.returncode != 0:
            git("merge", "--abort", check=False)
            return f"der Merge-Commit scheitert: {r.stdout.strip()} {r.stderr.strip()}"
        committed = True
        return ""
    finally:
        # An interrupt (Ctrl-C, the tmux pane closed) during the gate leaves no half-done merge.
        if started and not committed:
            git("merge", "--abort", check=False)
        fcntl.flock(lock, fcntl.LOCK_UN)
        lock.close()


def remove_worktree(path, branch):
    if path and Path(path).exists():
        git("worktree", "remove", "-f", "-f", str(path), check=False)
    if branch:
        git("branch", "-d", branch, check=False)


def do_task(task, pkg, state):
    st = state.get(task["id"])
    logs = pkg / "log"
    logs.mkdir(exist_ok=True)
    if not st.get("round"):
        st["round"] = next_round(state)
        st["base"] = git("rev-parse", "main").stdout.strip()
        st["branch"] = f"feat/loop-round-{st['round']}"
        st["worktree"] = str(REPO / ".claude" / "worktrees" / f"loop-round-{st['round']}")
        state.save()
    r, wt = st["round"], Path(st["worktree"])
    if not wt.exists():
        git("worktree", "add", "-q", "-b", st["branch"], str(wt), st["base"])
        imp = REPO / "build" / "import"
        if imp.exists():
            (wt / "build").mkdir(exist_ok=True)
            (wt / "build" / "import").symlink_to(imp)
    st["status"], t0 = "running", time.time()
    state.save()
    failure = st.get("failure", "")
    while st["attempts"] < MAX_ATTEMPTS:
        st["attempts"] += 1
        a = st["attempts"]
        state.save()
        ok, report = claude(task, "oot-writer", writer_prompt(task, pkg, st, failure), wt,
                            logs / f"{task['id']}-{a}-writer", st)
        state.save()
        failure = "" if ok else f"der Writer endete nicht sauber: {report}"
        if not failure:
            failure = check_branch(task, st, wt, logs / f"{task['id']}-{a}-done.txt")
        if failure:
            st["failure"] = failure
            note(pkg, f"task {task['id']} round {r} attempt {a}: {failure.splitlines()[0][:160]}")
            continue
        verdict, src, seams = "", st["branch"], []
        if task["kind"] == "seam":
            seams = [h[:7] for h in git("log", "--format=%H", "--grep=^Claims:", f"{st['base']}..HEAD",
                                        cwd=wt).stdout.split()]
            if not seams:
                st["failure"] = failure = "kind: seam, aber kein Commit mit `Claims:`-Block"
                note(pkg, f"task {task['id']} round {r} attempt {a}: {failure}")
                continue
            seams.reverse()
            rwt = REPO / ".claude" / "worktrees" / f"loop-review-{r}"
            st["review_worktree"], st["review_branch"] = str(rwt), f"review/round-{r}"
            if not rwt.exists():
                git("worktree", "add", "-q", "-b", st["review_branch"], str(rwt), st["branch"])
                imp = REPO / "build" / "import"
                if imp.exists():
                    (rwt / "build").mkdir(exist_ok=True)
                    (rwt / "build" / "import").symlink_to(imp)
            fsk = dict(task, model="opus", effort="high")
            ok, verdict = claude(fsk, "oot-falsifier", falsifier_prompt(task, pkg, st, seams), rwt,
                                 logs / f"{task['id']}-falsifier", st)
            state.save()
            blockers = field(verdict, "Blockers:")
            if not ok or field(verdict, "Falsified:") is None or field(verdict, "Mutations:") is None:
                return finish(task, pkg, state, st, "blocked", t0,
                              f"kein Urteil des Falsifiers: {verdict[-300:]}")
            if not re.match(r"none\b", blockers or "", re.I):
                return finish(task, pkg, state, st, "blocked", t0, f"Falsifier-Blocker: {blockers}")
            bad = path_problem(st["base"], st["review_branch"], wt, task["files"] + ["tests/*"])
            if bad:
                return finish(task, pkg, state, st, "blocked", t0, f"der Falsifier-Branch: {bad}")
            src = st["review_branch"]
            verdict = "\n".join(l.strip().lstrip("-* ").strip("`") for l in verdict.splitlines()
                                if l.strip().lstrip("-* ").strip("`").startswith(VERDICT_KEYS))
        subject = f"Merge round {r}: {task['title']} " + (f"(seams {', '.join(seams)})" if seams else "(plain)")
        body = "\n".join([subject, "", *( [verdict, ""] if verdict else []),
                          f"Loop: package {pkg.name}, task {task['file']}, attempts {a}, "
                          f"cost ${st['cost']:.2f}; done-when `{task['done_when']}` exit 0; "
                          "the full gate PASS on this tree.", "",
                          "Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>", ""])
        failure = merge(task, st, src, body, logs / f"{task['id']}-{a}-gate.txt")
        if failure:
            st["failure"] = failure
            note(pkg, f"task {task['id']} round {r} attempt {a}: {failure.splitlines()[0][:160]}")
            if st.get("review_worktree"):  # the next attempt is falsified again on a fresh branch
                remove_worktree(st.pop("review_worktree"), None)
                git("branch", "-D", st.pop("review_branch"), check=False)
            continue
        nb = [x for x in (field(report, "Non-blockers:"), field(verdict, "Non-blockers:")) if x]
        if nb:
            with open(pkg / "nonblockers.md", "a", encoding="utf-8") as f:
                for x in nb:
                    f.write(f"- round {r} ({task['file']}): {x}\n")
        remove_worktree(st.get("review_worktree"), st.get("review_branch"))
        remove_worktree(st["worktree"], st["branch"])
        return finish(task, pkg, state, st, "merged", t0,
                      git("rev-parse", "--short", "HEAD").stdout.strip())
    return finish(task, pkg, state, st, "blocked", t0, f"nach {MAX_ATTEMPTS} Versuchen: "
                  f"{st.get('failure', '').splitlines()[0][:200] if st.get('failure') else '?'}")


def finish(task, pkg, state, st, status, t0, what):
    st["status"], st["note"] = status, what
    state.save()
    mins = int((time.time() - t0) / 60)
    kept = f"; worktree kept: {st['worktree']}" if status == "blocked" else ""
    note(pkg, f"task {task['id']} round {st['round']} {status} ({task['kind']}) attempts {st['attempts']} "
              f"cost ${st['cost']:.2f} {mins} min: {what}{kept}")
    return status


# --- commands --------------------------------------------------------------------------------

EXAMPLE = """---
title: <service>: <command> answered
kind: plain
done-when: sh tests/run.sh guest
files: runtime/hle/* tests/guest/* docs/hle-services.md
---
Work source: `guest: STOP <the line>` (from <where it was seen>).
Goal: <one sentence>. Evidence: <the saved page or the game call site>.
"""


def cmd_init(pkg):
    (pkg / "tasks").mkdir(parents=True, exist_ok=True)
    ex = pkg / "tasks" / "001-example.md"
    if not ex.exists():
        ex.write_text(EXAMPLE)
    print(f"loop: package {pkg} ready; edit {ex}, then: python3 tools/loop/loop.py check {pkg}")
    return 0


def cmd_check(pkg):
    tasks, errs = load_tasks(pkg)
    for e in errs:
        print(f"ERROR: {e}")
    if not errs:
        print(f"loop: {len(tasks)} tasks ok")
    return 1 if errs else 0


def cmd_run(pkg):
    tasks, errs = load_tasks(pkg)
    if errs:
        for e in errs:
            print(f"ERROR: {e}")
        return 2
    state = State(pkg)
    # SIGTERM / SIGHUP (tmux pane or session killed) unwind like Ctrl-C, so merge() can abort.
    for sig in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, lambda n, f: sys.exit(128 + n))
    note(pkg, f"start: {len(tasks)} tasks, repo {REPO}")
    for t in tasks:
        if (pkg / "STOP").exists():
            note(pkg, "STOP file found, ending")
            break
        st = state.get(t["id"])
        if st["status"] in ("merged", "blocked"):
            continue
        do_task(t, pkg, state)
    counts = {}
    for t in tasks:
        s = state.get(t["id"])["status"]
        counts[s] = counts.get(s, 0) + 1
    note(pkg, "end: " + ", ".join(f"{k} {v}" for k, v in sorted(counts.items())))
    return 0


def cmd_status(pkg):
    tasks, errs = load_tasks(pkg)
    for e in errs:
        print(f"ERROR: {e}")
    state = State(pkg)
    total = 0.0
    for t in tasks:
        s = state.d.get(t["id"], {"status": "pending", "attempts": 0, "cost": 0.0})
        total += s.get("cost", 0.0)
        print(f"{t['id']:>4} {s['status']:<8} {t['kind']:<5} round {s.get('round', '-')!s:<4} "
              f"att {s['attempts']} ${s.get('cost', 0.0):6.2f}  {t['title'][:60]}"
              + (f"  — {s['note'][:80]}" if s.get("note") else ""))
    print(f"cost ${total:.2f}" + ("  (STOP file present)" if (pkg / "STOP").exists() else ""))
    if (pkg / "fortschritt.md").exists():
        print(tail(pkg / "fortschritt.md", 5))
    return 0


def main(argv):
    if len(argv) != 3 or argv[1] not in ("init", "check", "run", "status"):
        print(__doc__)
        return 2
    pkg = Path(argv[2]).resolve()
    return {"init": cmd_init, "check": cmd_check, "run": cmd_run, "status": cmd_status}[argv[1]](pkg)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
