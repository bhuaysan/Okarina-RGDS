#!/usr/bin/env python3
"""The writer-limit hook speaks at its marks and only there, and .claude/settings.json runs it.

.claude/hooks/writer-limit.py counts an oot-writer's tool calls and adds a note at call 100, at
the cut (120, briefs/round.md §2) and at every 20th call after it. A hook nobody runs is
decoration, so this check runs the script the way Claude Code does (the event as JSON on stdin,
the note as JSON on stdout, exit 0) and reads the settings file for the wiring.
"""
import json
import os
import subprocess
import sys
import tempfile

HOOK = ".claude/hooks/writer-limit.py"

settings = json.load(open(".claude/settings.json", encoding="utf-8"))
wired = [h for entry in settings["hooks"].get("PostToolUse", [])
         if entry.get("matcher", "") in ("", "*")
         for h in entry["hooks"] if HOOK in h.get("command", "")]
assert wired, f".claude/settings.json does not run {HOOK} after every tool call"

# The brief and the hook name the same cut.
brief = open(".claude/skills/oot-orchestrate/briefs/round.md", encoding="utf-8").read()
assert "about 120 tool calls" in brief, "briefs/round.md no longer puts the cut at about 120 tool calls"

failed = []
with tempfile.TemporaryDirectory() as state:
    env = dict(os.environ, OOT_WRITER_LIMIT_DIR=state)

    def call(event):
        """One tool call's hook run: the note it adds, or None."""
        r = subprocess.run([sys.executable, HOOK], input=json.dumps(event), capture_output=True,
                           text=True, env=env)
        if r.returncode != 0:
            failed.append(f"  exit {r.returncode} for {event}: {r.stderr.strip()}")
            return None
        if not r.stdout.strip():
            return None
        out = json.loads(r.stdout)["hookSpecificOutput"]
        if out.get("hookEventName") != "PostToolUse":
            failed.append(f"  the note is not a PostToolUse output: {out}")
        return out["additionalContext"]

    def writer(agent, session="s1"):
        return {"hook_event_name": "PostToolUse", "tool_name": "Bash", "session_id": session,
                "agent_type": "oot-writer", "agent_id": agent}

    # A writer hears the heads-up at 100, the cut at 120 and again every 20th call, nothing between.
    spoke = {n: text for n in range(1, 165) if (text := call(writer("a1")))}
    if sorted(spoke) != [100, 120, 140, 160]:
        failed.append(f"  notes at calls {sorted(spoke)}, want [100, 120, 140, 160]")
    else:
        if "past the cut" in spoke[100] or "100 tool calls" not in spoke[100]:
            failed.append(f"  the heads-up reads as the cut: {spoke[100]!r}")
        for n in (120, 140, 160):
            if f"{n} tool calls" not in spoke[n] or "report where you stand" not in spoke[n]:
                failed.append(f"  call {n}'s note lacks its count or the instruction: {spoke[n]!r}")

    # A second writer, and the same agent id in another session, count on their own.
    if any(call(writer("a2")) for _ in range(99)) or not call(writer("a2")):
        failed.append("  a second writer does not count from 1")
    if call(writer("a1", session="s2")):
        failed.append("  the same agent id in another session shares the first one's count")

    # A writer that is the session itself (the task loop: the agent type, no agent id) counts
    # under its session, apart from that session's subagents.
    loop = {"hook_event_name": "PostToolUse", "tool_name": "Bash", "session_id": "s1",
            "agent_type": "oot-writer"}
    if any(call(loop) for _ in range(99)) or not call(loop):
        failed.append("  a writer without an agent id does not count under its session")

    # Everyone else passes untouched and uncounted: other roles, the main conversation, an input
    # that is not JSON.
    before = sorted(os.listdir(state))
    others = [dict(writer("f1"), agent_type="oot-falsifier"), dict(writer("d1"), agent_type="oot-device"),
              {"hook_event_name": "PostToolUse", "tool_name": "Bash", "session_id": "s1"}]
    for event in others:
        if any(call(event) for _ in range(125)):
            failed.append(f"  a note for {event.get('agent_type')} / agent id {event.get('agent_id')}")
    r = subprocess.run([sys.executable, HOOK], input="not json", capture_output=True, text=True, env=env)
    if r.returncode != 0 or r.stdout:
        failed.append("  an input that is not JSON is not passed silently")
    if sorted(os.listdir(state)) != before:
        failed.append(f"  a count file for someone who is not a writer: {sorted(os.listdir(state))}")

    # A state directory that cannot be written never fails the tool call.
    r = subprocess.run([sys.executable, HOOK], input=json.dumps(writer("a3")), capture_output=True,
                       text=True, env=dict(os.environ, OOT_WRITER_LIMIT_DIR="/proc/no-such-dir/x"))
    if r.returncode != 0 or r.stdout:
        failed.append("  an unwritable state directory is not passed silently")

if failed:
    print("\n".join(failed))
    sys.exit(1)
print("notes at calls 100, 120 and every 20th after, per writer and session, a task-loop writer by "
      "its session; other roles, the main conversation and broken input pass uncounted")
