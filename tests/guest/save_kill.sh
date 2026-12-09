#!/bin/sh
# The save archive's commit under kills (runtime/hle/ipc_fs.cpp, ROADMAP item 124), synthetic:
# tools/save-kill.sh kills t_fs_save_kill (two commits: files made, written, one written over,
# one deleted) at every one of its steps and checks that the next run (smoke.elf on the same
# --save-dir) finds the files of the last commit, never a mix. Then the file sets themselves:
# S1 and S2 as the program's source says they are (python, independent of the guest).
# Usage: sh tests/guest/save_kill.sh [guest-binary] [fixture-dir]
# Prints "SAVE-KILL-SYNTH: PASS <harness summary>" or what failed and "SAVE-KILL-SYNTH: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
T=${STATE_DIR:-build/save-kill}
rm -rf "$T" && mkdir -p "$T/seed/savedata"
printf 'kill 270\n' >"$T/seed/savedata/read.bin"
printf '%s\n' "$FX/t_fs_save_kill.elf" >"$T/writer.args"
printf '%s\n' "$FX/smoke.elf" >"$T/reader.args"
GUEST=$G SECS=30 WRITER_END='^debug: PASS fs_save_kill$' \
  sh tools/save-kill.sh "$T/w" "$T/seed" "$T/writer.args" "$T/reader.args" >"$T/out.txt" 2>&1
cat "$T/out.txt"
grep -q '^SAVE-KILL: PASS' "$T/out.txt" || { echo "SAVE-KILL-SYNTH: FAIL"; exit 1; }
# The file sets, from t_fs_save_kill.c's comment: S1 a.bin (i * 5 + 1, bytes 0x10-0x13 0xEE),
# b.bin (0xB0 + i), read.bin; S2 a.bin (i * 3 + 7), read.bin. snap's form: "savedata" then
# "<name> <sha256>  -" per file, in ls order.
python3 - "$T/w" <<'EOF' || { echo "SAVE-KILL-SYNTH: FAIL"; exit 1; }
import hashlib, sys
w = sys.argv[1]
def line(name, data):
    return "%s %s  -" % (name, hashlib.sha256(data).hexdigest())
a1 = bytearray((i * 5 + 1) & 0xFF for i in range(0x100))
a1[0x10:0x14] = b"\xee" * 4
b1 = bytes(0xB0 + i for i in range(0x40))
a2 = bytes((i * 3 + 7) & 0xFF for i in range(0x100))
r = b"kill 270\n"
want = {
    "S0": ["savedata", line("read.bin", r)],
    "S1": ["savedata", line("a.bin", bytes(a1)), line("b.bin", b1), line("read.bin", r)],
    "S2": ["savedata", line("a.bin", a2), line("read.bin", r)],
}
bad = 0
for k, v in want.items():
    got = open("%s/%s" % (w, k)).read().split("\n")[:-1]
    if got != v:
        print("FAIL: %s is %s, not %s" % (k, got, v))
        bad = 1
sys.exit(bad)
EOF
# What the recovery finds beside savedata/ that is not the commit's own is refused by name and
# kept: a file at savedata.drop, a symlink at savedata.undo (never followed).
mkdir -p "$T/f1/savedata" "$T/f2/savedata" "$T/f2/elsewhere"
printf 'mine\n' >"$T/f1/savedata.drop"
ln -s elsewhere "$T/f2/savedata.undo"
sh tools/run-guest.sh "$FX/smoke.elf" 30 "$G" --save-dir "$T/f1" >"$T/f1.log" 2>&1; f1=$?
sh tools/run-guest.sh "$FX/smoke.elf" 30 "$G" --save-dir "$T/f2" >"$T/f2.log" 2>&1; f2=$?
if [ "$f1" -ne 2 ] || ! grep -aq '^guest: FAIL save-dir: savedata.undo.tmp or savedata.drop in --save-dir is not a directory of files$' "$T/f1.log" ||
   [ "$(cat "$T/f1/savedata.drop")" != mine ]; then
  echo "FAIL: a file at savedata.drop (exit $f1): $(grep -a 'FAIL\|STOP' "$T/f1.log" | head -n 1)"; echo "SAVE-KILL-SYNTH: FAIL"; exit 1
fi
if [ "$f2" -ne 2 ] || ! grep -aq '^guest: FAIL save-dir: savedata.undo in --save-dir is not a directory$' "$T/f2.log" ||
   [ ! -L "$T/f2/savedata.undo" ] || [ ! -d "$T/f2/savedata" ] || [ ! -d "$T/f2/elsewhere" ]; then
  echo "FAIL: a symlink at savedata.undo (exit $f2): $(grep -a 'FAIL\|STOP' "$T/f2.log" | head -n 1)"; echo "SAVE-KILL-SYNTH: FAIL"; exit 1
fi
echo "SAVE-KILL-SYNTH: PASS $(sed -n 's/^SAVE-KILL: PASS //p' "$T/out.txt"), S0-S2 as the program writes them, a foreign savedata.drop and savedata.undo refused and kept"
