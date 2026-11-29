#!/usr/bin/env python3
"""A reference to AGENTS.md must name a section the current AGENTS.md has.

AGENTS.md was restructured on 2026-11-28 (numbered sections 1-9, no bootstrap list). Pages written
before it cited section 0 or a bootstrap item and silently pointed at the wrong rule. This
check takes the section numbers from AGENTS.md's own `## N.` headings and fails on any tracked text
file that names another number, or names the old "bootstrap" list.
History stays as written: the roadmap archive, the review and retro files, the assumption ledger.
docs/findings.md is skipped until its owner fixes its one "bootstrap item 8" (round 127 report).
"""
import re, subprocess, sys

valid = set(re.findall(r"^## (\d+)\.", open("AGENTS.md", encoding="utf-8").read(), re.M))
assert valid, "AGENTS.md has no numbered sections"
SKIP = ("docs/roadmap-archive.md", "docs/assumptions.md", "docs/reviews/", "docs/retros/",
        "docs/findings.md", "AGENTS.md", "tests/docs/agents-refs.py")
ref = re.compile(r"AGENTS(?:\.md)?`?\s*((?:§\s?\d+[a-z]?|section \d+|bootstrap\b|items? \d+)"
                 r"(?:\s*[/,–-]\s*§?\s?\d+[a-z]?)*)")
bad = []
for path in subprocess.check_output(["git", "ls-files"], text=True).splitlines():
    if path.startswith(SKIP):
        continue
    try:
        text = open(path, encoding="utf-8").read()
    except (UnicodeDecodeError, FileNotFoundError, IsADirectoryError):
        continue
    for m in ref.finditer(text):
        tail = m.group(1)
        line = text.count("\n", 0, m.start()) + 1
        if re.search(r"bootstrap|item", tail):
            bad.append(f"{path}:{line}: '{tail}' (the bootstrap list no longer exists)")
        for n in re.findall(r"\d+", tail):
            if n not in valid:
                bad.append(f"{path}:{line}: '{tail}' (AGENTS.md has sections {sorted(valid)})")
if bad:
    print("\n".join(bad))
    sys.exit(1)
print(f"AGENTS.md references name only sections {min(valid)}-{max(valid)}")
