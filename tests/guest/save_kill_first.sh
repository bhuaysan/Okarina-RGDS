#!/bin/sh
# The save archive's commit under kills when the first change after a commit is not an OpenFile
# that makes a file (runtime/hle/ipc_fs.cpp, before_change; ROADMAP item 124): tools/save-kill.sh
# kills t_fs_save_kill_first (a commit with nothing changed, a SetSize of an existing file, a
# DeleteFile, each committed) at every one of its steps, and the next run (smoke.elf on the same
# --save-dir) must find the files of the last commit. Then the file sets themselves, as the
# program's source says they are (python, independent of the guest).
# Usage: sh tests/guest/save_kill_first.sh [guest-binary] [fixture-dir]
# Prints "SAVE-KILL-FIRST: PASS <harness summary>" or what failed and "SAVE-KILL-FIRST: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
T=${STATE_DIR:-build/save-kill-first}
rm -rf "$T" && mkdir -p "$T/seed/savedata"
printf 'kill first\n' >"$T/seed/savedata/read.bin"
printf '%s\n' "$FX/t_fs_save_kill_first.elf" >"$T/writer.args"
printf '%s\n' "$FX/smoke.elf" >"$T/reader.args"
GUEST=$G SECS=30 WRITER_END='^debug: PASS fs_save_kill_first$' \
  sh tools/save-kill.sh "$T/w" "$T/seed" "$T/writer.args" "$T/reader.args" >"$T/out.txt" 2>&1
cat "$T/out.txt"
grep -q '^SAVE-KILL: PASS' "$T/out.txt" || { echo "SAVE-KILL-FIRST: FAIL"; exit 1; }
# snap's form: "savedata" then "<name> <sha256>  -" per file, in ls order. Commit 0 changes
# nothing, so the harness counts the two commits that do: S1 read.bin "kill", S2 empty.
python3 - "$T/w" <<'EOF' || { echo "SAVE-KILL-FIRST: FAIL"; exit 1; }
import hashlib, sys
w = sys.argv[1]
def line(name, data):
    return "%s %s  -" % (name, hashlib.sha256(data).hexdigest())
want = {
    "S0": ["savedata", line("read.bin", b"kill first\n")],
    "S1": ["savedata", line("read.bin", b"kill")],
    "S2": ["savedata"],
}
bad = 0
for k, v in want.items():
    got = open("%s/%s" % (w, k)).read().split("\n")[:-1]
    if got != v:
        print("FAIL: %s is %s, not %s" % (k, got, v))
        bad = 1
sys.exit(bad)
EOF
echo "SAVE-KILL-FIRST: PASS $(sed -n 's/^SAVE-KILL: PASS //p' "$T/out.txt"), S0-S2 as the program writes them"
