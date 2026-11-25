#!/usr/bin/env python3
"""Emit the `session_start` hook payload for Vibe.

Handover state that is *derived* at session start (git + ROADMAP.md) instead of
remembered in prose, so it cannot drift from the repository.

Contract (see the vibe skill, Hooks › Wire protocol): exit 0 and print one JSON
object with `hook_specific_output.additional_context`. Anything else on stdout
is treated as a failure and the session continues without context, so every
path here prints valid JSON.
"""
from __future__ import annotations

import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def sh(*args: str) -> str:
    try:
        r = subprocess.run(args, cwd=ROOT, capture_output=True, text=True, timeout=10)
        return r.stdout.strip() if r.returncode == 0 else ""
    except Exception:
        return ""


def row(texts: dict[str, str], needle: str) -> str:
    """Pull one table row out of whichever doc owns it, stripped for prose."""
    for text in texts.values():
        for line in text.splitlines():
            if needle in line:
                cells = [c.strip().replace("**", "") for c in line.strip().strip("|").split("|")]
                cells = [c for c in cells if c]
                if len(cells) >= 2:
                    return cells[1]
    return ""


def build_context() -> str:
    texts: dict[str, str] = {}
    for name in ("ROADMAP.md", "README.md"):
        try:
            texts[name] = (ROOT / name).read_text(encoding="utf-8")
        except Exception:
            pass
    roadmap = texts.get("ROADMAP.md", "")

    parts: list[str] = ["OoT3D-Native — derived project state"]

    branch = sh("git", "rev-parse", "--abbrev-ref", "HEAD")
    commit = sh("git", "log", "-1", "--pretty=%h %s")
    count = sh("git", "rev-list", "--count", "HEAD")
    dirty = sh("git", "status", "--porcelain")
    if commit:
        parts.append(f"git: {branch or '?'} @ {commit} ({count or '?'} commits"
                     f"{', UNCOMMITTED CHANGES' if dirty else ''})")

    phase = row(texts, "| **Phase**")
    blocker = row(texts, "| **Blocker**")
    if phase:
        parts.append(f"phase: {phase}")
    if blocker:
        parts.append(f"blocker: {blocker}")

    # First top-level item of the "Immediate queue" that is not marked done.
    # It used to be the literal item 1, which stayed the queue head long after
    # it was closed — a done item reported as the next thing to do. An item is
    # done when its bold title is followed by "*Done", the form ROADMAP.md uses.
    if roadmap:
        try:
            tail = roadmap.split("## Immediate queue", 1)[1].split("\n## ", 1)[0]
        except IndexError:
            tail = ""
        seen = False
        for line in tail.splitlines():
            m = re.match(r"(\d+)\. (.*)", line)  # column 0: sub-items are indented
            if not m:
                continue
            seen = True
            if re.search(r"\*\* \*Done", m.group(2)):
                continue
            parts.append(f"queue item {m.group(1)}: {m.group(2).replace('**', '')}")
            break
        else:
            if seen:
                parts.append("queue: every item is marked done — ask what is next")

    # The durable distillation: at most 10 rules, injected so that no session
    # has to decide to read docs/retros/. Cheap because it is capped by
    # tests/run.sh, and current because a retro prunes it.
    try:
        raw = (ROOT / "docs" / "learnings.md").read_text(encoding="utf-8")
        rules = [l.strip() for l in raw.splitlines() if l.startswith("- ")]
    except Exception:
        rules = []
    if rules:
        parts.append(f"learnings (docs/learnings.md, {len(rules)} rules):")
        parts.extend(r[2:] if r.startswith("- ") else r for r in rules)

    parts.append(
        "verify before claiming: sh tests/run.sh · sh tools/guard-repo.sh · "
        "python3 tools/rea-vibe-config.py --check"
    )
    parts.append("read ROADMAP.md (queue) and AGENTS.md (rules) before acting")

    text = "\n".join(f"- {p}" for p in parts)
    return text[:2600]


def main() -> int:
    try:
        payload = {
            "hook_specific_output": {
                "additional_context": (
                    "Derived repository state, injected by .vibe/hooks.toml at "
                    "session start. Treat it as a pointer, not as verified fact.\n"
                    + build_context()
                )
            }
        }
    except Exception as exc:  # never leave the hook output unparseable
        payload = {
            "hook_specific_output": {
                "additional_context": f"(session-context hook failed: {exc})"
            }
        }
    print(json.dumps(payload))
    return 0


if __name__ == "__main__":
    sys.exit(main())
