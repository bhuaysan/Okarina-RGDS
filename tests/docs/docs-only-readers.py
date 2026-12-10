#!/usr/bin/env python3
"""A path that tools/test-areas.sh --docs-only calls docs-only must not be read by another area.

tools/preflight.sh leaves the docs-only paths out of its gate stamp's code state, so a change to one
is invisible to a reused full stage. A test under tests/<area>/ (area other than docs), a tests/
driver or a tools/ script that names such a path as a literal would then pass on a stale result.
Run from the repository root: prints "N readers scanned, no docs-only path read" or the pairs.
"""
import pathlib, re, subprocess, sys

# (path, reader) -> why the reader may name the path without a non-docs area reading it: the name is
# a message, a prompt or a test input (not opened), or only the docs area runs the reader.
# A reader of "*" covers the path for every reader.
ALLOW = {
    ("docs/hle-services.md", "tools/hle-status.py"): "run only by tests/docs/run.sh (the docs area)",
    ("docs/toolchain.md", "tests/guest/run.sh"): "named in a failure message",
    ("docs/guest-process.md", "tools/scene-sweep.py"): "named in a message it prints",
    ("tests/docs/", "tests/tools/run.sh"): "a grep -v pattern over file names, not opened",
    ("ROADMAP.md", "tests/tools/run.sh"): "a ta_case path argument, not opened",
    ("docs/reviews/198-round-106-staged-gate.md", "tests/tools/run.sh"): "a ta_case path argument, not opened",
    ("docs/reviews/README.md", "tests/tools/run.sh"): "a path piped to test-areas.sh, not opened",
    ("docs/reviews/README.md", "tools/loop/loop.py"): "named in the writer's prompt",
    ("ROADMAP.md", "tools/loop/loop.py"): "its NEVER list and prompt: names, not reads",
    ("docs/findings.md", "tools/loop/loop.py"): "its NEVER list and prompt: names, not reads",
    ("ROADMAP.md", "tools/perf-attribute.py"): "named in a message (D31)",
    ("docs/perf.md", "tools/publish/export.sh"): "tools/publish/export.sh is run by no test but tests/docs",
    ("ROADMAP.md", "tools/publish/export.sh"): "tools/publish/export.sh is run by no test but tests/docs",
    ("PLAN.md", "tools/publish/export.sh"): "tools/publish/export.sh is run by no test but tests/docs",
    ("AGENTS.md", "tools/publish/export.sh"): "tools/publish/export.sh is run by no test but tests/docs",
    ("docs/findings.md", "tools/publish/export.sh"): "tools/publish/export.sh is run by no test but tests/docs",
    ("*", "tools/publish/public-paths.txt"): "the mirror's allowlist: a list of names, nobody reads the files",
    ("*", "tools/test-areas.sh"): "the area map itself: its patterns name paths",
}


def run(args, **kw):
    return subprocess.run(args, capture_output=True, text=True, check=True, **kw).stdout


tracked = [p for p in run(["git", "-c", "core.quotePath=false", "ls-files"]).split("\n") if p]
tracked_set = set(tracked)
docs_only = set(run(["sh", "tools/test-areas.sh", "--docs-only"], input="\n".join(tracked) + "\n").split("\n")) - {""}
dirs = set()
for p in docs_only:
    parts = p.split("/")
    for i in range(1, len(parts)):
        if i >= 2:  # a one-part directory (docs/, tests/) is named by every message
            dirs.add("/".join(parts[:i]) + "/")
def code_of(name, text):
    """The text without comments: a path named only in a comment is cited, not read."""
    if name.endswith((".c", ".cpp", ".h", ".java", ".inc")):
        text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
        return re.sub(r"//[^\n]*", "", text)
    if name.endswith(".py"):
        text = re.sub(r'(?s)(\"\"\"|\'\'\').*?\1', "", text)
    return re.sub(r"(?m)(^|\s)#[^\n]*", "", text)


tok = re.compile(r"[A-Za-z0-9_.@+-]+(?:/[A-Za-z0-9_.@+-]*)*")
hits = {}
readers = 0
for r in tracked:
    if r in docs_only or not (r.startswith("tests/") or r.startswith("tools/")):
        continue
    try:
        text = pathlib.Path(r).read_text(encoding="utf-8")
    except (UnicodeDecodeError, OSError):
        continue
    readers += 1
    for t in set(tok.findall(code_of(r, text))):
        t = t.rstrip(".")
        if (t in docs_only and t in tracked_set) or (t.endswith("/") and t in dirs):
            hits.setdefault(t, set()).add(r)
bad = []
for t, rs in sorted(hits.items()):
    for r in sorted(rs):
        if (t, r) in ALLOW or ("*", r) in ALLOW:
            continue
        bad.append(f"{t} (docs-only) is read by {r}")
if bad:
    print("a docs-only path is read outside the docs area (map it to its reader's area in tools/test-areas.sh, "
          "or list it in ALLOW with the reason):")
    print("\n".join(bad))
    sys.exit(1)
print(f"{readers} readers scanned, no docs-only path read outside the docs area")
