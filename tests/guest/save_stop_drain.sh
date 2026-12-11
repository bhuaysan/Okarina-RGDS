#!/bin/sh
# A STOP drains the save's helper thread (runtime/hle/ipc_fs.cpp, fs_save_end from hle_stop): a
# commit the game was told succeeded reaches savedata/ before the run exits, also when the run
# stops while the helper still works on it. strace slows every fsync (0.3 s each, so the job takes
# seconds); f_fs_save_go commits once savedata/go.bin is there ("debug: committed"), then opens
# /go.bin every frame - and the script puts a symlink at the view's go.bin
# (savedata.work, where the program's opens go after its first change), which OpenFile refuses
# (O_NOFOLLOW): "guest: STOP OpenFile: cannot open ...", exit 3, while the job is still running.
# After the run savedata/ must hold the commit (new.bin, the program's 16 bytes) and nothing may be
# left beside it; the next run (smoke.elf) must find the same.
# Usage: sh tests/guest/save_stop_drain.sh [guest-binary] [fixture-dir]
# Prints "SAVE-STOP-DRAIN: PASS ...", "skip  <why>" (no strace) or what failed and
# "SAVE-STOP-DRAIN: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
T=${STATE_DIR:-build/save-stop-drain}
command -v strace >/dev/null 2>&1 || { echo "skip  a STOP drains the save's helper: no strace on this runner"; exit 0; }
rm -rf "$T" && mkdir -p "$T/sd/savedata"
fail() { echo "FAIL: $*"; echo "SAVE-STOP-DRAIN: FAIL"; exit 1; }
printf 'kept\n' >"$T/sd/savedata/read.bin"
strace -f -q -o /dev/null -e trace=fsync -e inject=fsync:delay_exit=300000 \
  sh tools/run-guest.sh "$FX/f_fs_save_go.elf" 120 "$G" --save-dir "$T/sd" --frames 20000 >"$T/run.log" 2>&1 &
pid=$!
k=0
until grep -aq '^debug: PASS fs_save_go$' "$T/run.log" 2>/dev/null; do
  k=$((k + 1)); [ $k -le 600 ] || { kill $pid 2>/dev/null; fail "the program did not start: $(tail -n 2 "$T/run.log")"; }
  kill -0 $pid 2>/dev/null || fail "the program ended before go.bin: $(tail -n 2 "$T/run.log")"
  sleep 0.1
done
printf 'go\n' >"$T/sd/savedata/go.bin"
k=0
until grep -aq '^debug: committed$' "$T/run.log" 2>/dev/null; do
  k=$((k + 1)); [ $k -le 600 ] || { kill $pid 2>/dev/null; fail "no commit: $(tail -n 2 "$T/run.log")"; }
  kill -0 $pid 2>/dev/null || fail "the program ended before its commit: $(tail -n 2 "$T/run.log")"
  sleep 0.1
done
# The job is still running (it needs at least 9 fsyncs, 2.7 s): the STOP comes during it.
[ -d "$T/sd/savedata.undo.tmp" ] || [ -d "$T/sd/savedata.undo" ] ||
  fail "the helper's job was over before the STOP could come (nothing beside savedata/: $(ls -A "$T/sd" | tr '\n' ' '))"
rm -f "$T/sd/savedata.work/go.bin" && ln -s read.bin "$T/sd/savedata.work/go.bin" || fail "cannot plant the symlink"
wait $pid; rc=$?
[ "$rc" -eq 3 ] || fail "exit $rc, not 3: $(grep -av '^svc ' "$T/run.log" | tail -n 3)"
grep -a '^guest: STOP ' "$T/run.log" | head -n 1 | grep -aq '^guest: STOP OpenFile: cannot open .*/savedata.work/go.bin$' ||
  fail "the STOP line is '$(grep -a '^guest: STOP ' "$T/run.log" | head -n 1)'"
check() {  # check <when>: savedata/ holds the commit, nothing beside it
  [ "$(ls -A "$T/sd" | tr '\n' ' ')" = "savedata " ] || fail "$1: beside savedata/: $(ls -A "$T/sd" | tr '\n' ' ')"
  [ "$(ls -A "$T/sd/savedata" | tr '\n' ' ')" = "go.bin new.bin read.bin " ] || fail "$1: savedata/ holds $(ls -A "$T/sd/savedata" | tr '\n' ' ')"
  python3 -c 'import sys; sys.exit(0 if open(sys.argv[1], "rb").read() == bytes(0x40 + i for i in range(16)) else 1)' "$T/sd/savedata/new.bin" ||
    fail "$1: savedata/new.bin is not the program's 16 bytes"
}
check "after the STOP"
sh tools/run-guest.sh "$FX/smoke.elf" 30 "$G" --save-dir "$T/sd" >"$T/next.log" 2>&1
check "after the next run"
echo "SAVE-STOP-DRAIN: PASS a STOP during the helper's job waited for it: the commit is in savedata/, nothing beside it"
