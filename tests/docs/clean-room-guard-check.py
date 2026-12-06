#!/usr/bin/env python3
"""The clean-room hook refuses what it says it refuses, and .claude/settings.json runs it.

.claude/hooks/clean-room-guard.py is the wall between the two teams of AGENTS.md ("Two teams",
ROADMAP D54): nobody but the `oot-oracle` agent reaches build/oracle-azahar/, and the oracle writes
only notes. A hook nobody runs is decoration, so this check runs the script the way Claude Code
does (the event as JSON on stdin, exit 2 = refused) against a scratch checkout that holds a tree,
and reads the settings file for the wiring.
"""
import json
import os
import subprocess
import sys
import tempfile

HOOK = ".claude/hooks/clean-room-guard.py"
TOOLS = ("Bash", "Read", "Edit", "Write", "Grep", "Glob", "NotebookEdit")

settings = json.load(open(".claude/settings.json", encoding="utf-8"))
wired = [h for entry in settings["hooks"]["PreToolUse"]
         if all(t in entry.get("matcher", "").split("|") for t in TOOLS)
         for h in entry["hooks"] if HOOK in h.get("command", "")]
assert wired, f".claude/settings.json runs {HOOK} for none or not all of {TOOLS}"

# Under build/ (ignored by git). Each fixture checkout has a .git marker, as a worktree has: the
# oracle's write rule looks for the checkout a path lies in, so the check also holds when this
# repository itself lies under the temp directory.
os.makedirs("build", exist_ok=True)
scratch = os.path.realpath(tempfile.mkdtemp(prefix="clean-room-guard-", dir="build"))
root = os.path.join(scratch, "main")       # a checkout that holds the oracle's tree
other = os.path.join(scratch, "worktree")  # one that does not
for d in ("build/oracle-azahar/src", "build/accept", "docs/oracle", "runtime/pica", "tools"):
    os.makedirs(os.path.join(root, d))
os.makedirs(os.path.join(other, "build/accept"))
for checkout in (root, other):
    open(os.path.join(checkout, ".git"), "w").close()
for f in ("build/oracle-azahar/src/a.cpp", "build/accept/a.log", "runtime/pica/a.cpp", "tools/a.sh", "tools/b.sh"):
    open(os.path.join(root, f), "w").close()
tree = os.path.join(root, "build/oracle-azahar")

REFUSED, PASSES = 2, 0
W, O, MAIN = "oot-writer", "oot-oracle", None
cases = [
    # everyone but the oracle: the tree by name
    (REFUSED, W, "Read", {"file_path": f"{tree}/src/a.cpp"}, root),
    (REFUSED, MAIN, "Read", {"file_path": "build/oracle-azahar/src/a.cpp"}, root),
    (REFUSED, "oot-scout", "Bash", {"command": "cat build/oracle-azahar/src/a.cpp"}, root),
    (REFUSED, W, "Bash", {"command": f'cd "{tree}" && ls'}, other),
    (REFUSED, W, "Bash", {"command": "B=build/oracle-azahar; ls $B"}, root),
    (REFUSED, W, "Grep", {"pattern": "x", "path": tree}, other),
    (REFUSED, W, "Glob", {"pattern": "build/oracle-azahar/**/*.cpp"}, root),
    (REFUSED, W, "Edit", {"file_path": f"{tree}/src/a.cpp", "old_string": "a", "new_string": "b"}, root),
    # ... and recursive scans rooted where the tree is
    (REFUSED, "oot-device", "Bash", {"command": "grep -rn foo build/"}, root),
    (REFUSED, MAIN, "Bash", {"command": "grep -rn foo --include=*.md . | grep -v ^./build"}, root),
    (REFUSED, W, "Bash", {"command": "grep -rn foo"}, root),
    (REFUSED, W, "Bash", {"command": "B=build; timeout 5 grep -R foo $B"}, root),
    (REFUSED, W, "Bash", {"command": "cd build && ls -R | head"}, root),
    (REFUSED, W, "Bash", {"command": "find build -maxdepth 3 -name '*.log'"}, root),
    (REFUSED, W, "Bash", {"command": "find . -type f | wc -l"}, root),
    (REFUSED, W, "Bash", {"command": "rg -uu foo"}, root),
    (REFUSED, W, "Bash", {"command": "rg foo build"}, root),
    (REFUSED, W, "Bash", {"command": 'sh -c "grep -r foo build"'}, root),
    (REFUSED, W, "Grep", {"pattern": "foo", "path": "build"}, root),
    (REFUSED, W, "Glob", {"pattern": "build/**/*.log"}, root),
    (REFUSED, W, "Glob", {"pattern": "**/*.cpp"}, root),
    (REFUSED, W, "Glob", {"pattern": f"{root}/build/**/*.log"}, other),
    (REFUSED, W, "Glob", {"pattern": f"{root}/build/*/*/*.cpp"}, root),
    (REFUSED, W, "Glob", {"pattern": "*/*/*/*.cpp"}, root),
    (REFUSED, W, "Bash", {"command": "ls"}, tree),
    (REFUSED, W, "Bash", {"command": "ls build/*"}, root),
    (REFUSED, W, "Bash", {"command": "cat build/*/src/a.cpp | head"}, root),
    (REFUSED, W, "Bash", {"command": "grep -r -A 3 foo"}, root),
    (REFUSED, W, "Bash", {"command": "tree -L 3"}, root),
    (REFUSED, W, "Bash", {"command": "bash -lc 'grep -r foo build'"}, root),
    (REFUSED, W, "Bash", {"command": "find build -name '*.log' -not -path 'build/CMakeFiles/*'"}, root),
    (REFUSED, W, "Bash", {"command": "grep -rn foo . --exclude-dir=build; find build -type f"}, root),
    (REFUSED, W, "Bash", {"command": "cat > note.txt <<EOF\nthe tree is build/oracle-azahar/\nEOF"}, other),
    # what must keep working
    (PASSES, W, "Bash", {"command": "grep -rn foo runtime/ tools/*.sh"}, root),
    (PASSES, W, "Bash", {"command": "grep -rn foo build/ --exclude-dir=oracle-azahar"}, root),
    (PASSES, W, "Bash", {"command": "grep -rn foo . --exclude-dir=build"}, root),
    (PASSES, W, "Bash", {"command": "find build -name '*.log' -not -path '*/oracle-azahar/*'"}, root),
    (PASSES, W, "Bash", {"command": "find build -maxdepth 3 -name capture.bin -o -maxdepth 3 -name a.log"}, root),
    (PASSES, W, "Bash", {"command": "find . -maxdepth 2 -type d; ls build"}, root),
    (PASSES, W, "Bash", {"command": "grep -n 'find . -r' tools/a.sh; git grep -rn tree; rg foo"}, root),
    (PASSES, W, "Bash", {"command": "grep -rn foo build/; find . -type f; ls -R"}, other),
    (PASSES, W, "Bash", {"command": "S=build/accept; ls -R $S; grep -r foo build/accept"}, root),
    (PASSES, W, "Grep", {"pattern": "foo"}, root),
    (PASSES, W, "Glob", {"pattern": "runtime/**/*.cpp"}, root),
    (PASSES, W, "Glob", {"pattern": "build/*.log"}, root),
    (PASSES, W, "Glob", {"pattern": "build/accept*/**"}, root),
    (PASSES, W, "Glob", {"pattern": "**/*.cpp"}, other),
    (PASSES, W, "Glob", {"pattern": f"{root}/runtime/**/*.cpp"}, other),
    (PASSES, W, "Bash", {"command": "cat > m.txt <<'END-MSG'\ngrep -rn TODO .\nEND-MSG\ncat <<A <<B\ntree\nA\nfind .\nB"}, root),
    # 3000 lines of C++ in one command: the hook's timeout in settings.json is 5 s
    (PASSES, W, "Bash", {"command": "cat > a.cpp <<'EOF'\n" + "out << a << b << c << d;\n" * 3000 + "EOF"}, root),
    (PASSES, W, "Bash", {"command": "cd runtime && grep -rn foo ."}, root),
    (PASSES, W, "Bash", {"command": "ls build/acc*; ls -d build/*/ | head; du -sh build/*/"}, root),
    (REFUSED, W, "Bash", {"command": "ls -d build/*/*"}, root),
    (PASSES, W, "Bash", {"command": "cat > todo.md <<'EOF'\ngrep -rn TODO .\nit's a tree\nEOF"}, root),
    (PASSES, W, "Bash", {"command": "command -v tree; tree --version; find --version"}, root),
    (PASSES, W, "Bash", {"command": "ps aux | grep -e '-r'"}, root),
    (PASSES, W, "Bash", {"command": "grep -rn --include '*.md' build docs/"}, root),
    (PASSES, W, "Bash", {"command": "find . \\( -name build -o -name .git \\) -prune -o -type f -print"}, root),
    (PASSES, W, "Bash", {"command": "grep -rn foo . --exclude-dir={build,.git}"}, root),
    (PASSES, W, "Write", {"file_path": "runtime/pica/a.cpp", "content": "the tree is build/oracle-azahar/"}, root),
    (PASSES, W, "Read", {"file_path": "docs/oracle/fragment-lighting.md"}, root),
    # the oracle: its tree is open, its writes are notes
    (PASSES, O, "Read", {"file_path": f"{tree}/src/a.cpp"}, root),
    (PASSES, O, "Bash", {"command": "grep -rn foo build/oracle-azahar/src"}, root),
    (PASSES, O, "Write", {"file_path": "docs/oracle/texture-wrap.md", "content": "x"}, other),
    (PASSES, O, "Edit", {"file_path": f"{tree}/src/a.cpp", "old_string": "a", "new_string": "b"}, root),
    (PASSES, O, "Write", {"file_path": "/tmp/oracle-scratch/run.sh", "content": "x"}, root),
    (REFUSED, O, "Write", {"file_path": "runtime/pica/a.cpp", "content": "x"}, root),
    (REFUSED, O, "Edit", {"file_path": f"{other}/tests/pica/t.cpp", "old_string": "a", "new_string": "b"}, other),
    (REFUSED, O, "Write", {"file_path": "docs/oracle/helper.py", "content": "x"}, root),
    (REFUSED, O, "Write", {"file_path": "docs/learnings.md", "content": "x"}, root),
    (REFUSED, O, "Write", {"file_path": "runtime/docs/oracle/a.md", "content": "x"}, root),
    (REFUSED, O, "NotebookEdit", {"notebook_path": "tools/a.ipynb", "new_source": "x"}, root),
]

bad = []
for want, agent, tool, tool_input, cwd in cases:
    event = {"hook_event_name": "PreToolUse", "tool_name": tool, "tool_input": tool_input, "cwd": cwd}
    if agent:
        event["agent_type"] = agent
    run = subprocess.run([sys.executable, HOOK], input=json.dumps(event), capture_output=True, text=True,
                         timeout=wired[0].get("timeout", 5))
    said = "clean-room-guard: refused" in run.stderr
    if run.returncode != want or said != (want == REFUSED):
        bad.append(f"{agent or 'main'} {tool} {json.dumps(tool_input)[:90]}: exit {run.returncode}, want {want}"
                   f" ({run.stderr.strip()[:120]})")
subprocess.run(["rm", "-r", scratch], check=True)
if bad:
    print("\n".join(bad))
    sys.exit(1)
refused = sum(1 for c in cases if c[0] == REFUSED)
print(f"{refused} calls refused, {len(cases) - refused} let through, hook wired for {len(TOOLS)} tools")
