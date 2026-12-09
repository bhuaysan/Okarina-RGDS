#!/bin/sh
# The guest's lock on --save-dir (runtime/hle/ipc_fs.cpp, fs_save_lock; ROADMAP item 124 part B):
# "two guests never work in one --save-dir at once" means no change in the folder by the second
# guest before the first has ended. The first case of tests/guest/run.sh (4c) has nothing for the
# second guest to change; here the folder holds what a killed run leaves (savedata.undo beside
# savedata/), which the start's recovery (fs_save_recover) puts back - a write. While another
# process holds the folder's lock, a guest must wait, stop by name (exit 2) within the claimed
# ~4 s - under the app's 5 s quiet limit - and leave the folder exactly as it was; once the lock
# is let go, the next guest takes the folder and its recovery does change it (so the planted
# state is one the recovery acts on).
# Usage: sh tests/guest/save_lock.sh [guest-binary] [fixture-dir]
# Prints "SAVE-LOCK: PASS <summary>" or what failed and "SAVE-LOCK: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
T=${STATE_DIR:-build/save-lock}
rm -rf "$T" && mkdir -p "$T/sd/savedata" "$T/sd/savedata.undo"
printf 'changed, uncommitted\n' >"$T/sd/savedata/a.bin"
printf 'last commit\n' >"$T/sd/savedata.undo/a.bin"
snap() {  # snap <dir>: every entry, and every file's bytes
  (cd "$1" && find . | sort && find . -type f | sort | xargs sha256sum)
}
snap "$T/sd" >"$T/before.txt"
bad=0
fail() { echo "save-lock: $*"; bad=1; }
# The other holder: a plain process with flock(2) on the directory, as a first guest holds it.
python3 -c 'import fcntl, os, sys, time
fd = os.open(sys.argv[1], os.O_RDONLY | os.O_DIRECTORY)
fcntl.flock(fd, fcntl.LOCK_EX)
open(sys.argv[2], "w").write("held\n")
time.sleep(120)' "$T/sd" "$T/held" &
holder=$!
i=0; while [ ! -s "$T/held" ] && [ "$i" -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
[ -s "$T/held" ] || fail "the holder did not take the lock"
t0=$(date +%s%N)
sh tools/run-guest.sh "$FX/smoke.elf" 30 "$G" --save-dir "$T/sd" >"$T/kept.txt" 2>&1; krc=$?
ms=$((($(date +%s%N) - t0) / 1000000))
snap "$T/sd" >"$T/kept-snap.txt"
[ "$krc" -eq 2 ] || fail "the guest kept out ended with $krc, not 2"
grep -aqx 'guest: FAIL save-dir: another guest works in --save-dir (its lock stayed held for 4 s)' "$T/kept.txt" ||
  fail "the guest kept out has no FAIL save-dir line"
grep -aqx "guest: FS waiting for another guest's lock on --save-dir" "$T/kept.txt" ||
  fail "the guest kept out has no waiting line"
! grep -aq '^guest: enter\|^guest: FS save data put back' "$T/kept.txt" ||
  fail "the guest kept out started its program or recovered the save"
cmp -s "$T/before.txt" "$T/kept-snap.txt" ||
  fail "the guest kept out changed the folder: $(diff "$T/before.txt" "$T/kept-snap.txt" | head -n 4 | tr '\n' ' ')"
# ~4 s claimed; the start before the lock and the stop after it take far less than a second.
[ "$ms" -ge 3900 ] && [ "$ms" -le 7000 ] || fail "the guest kept out ended after $ms ms, not about 4 s"
kill "$holder" 2>/dev/null; wait "$holder" 2>/dev/null
sh tools/run-guest.sh "$FX/smoke.elf" 30 "$G" --save-dir "$T/sd" >"$T/free.txt" 2>&1; frc=$?
snap "$T/sd" >"$T/free-snap.txt"
[ "$frc" -eq 0 ] || fail "the guest after the holder ended exited $frc, not 0"
! grep -aq 'waiting for another guest' "$T/free.txt" || fail "the guest after the holder ended waited"
grep -aqx 'guest: FS save data put back to its last commit (a run was killed before it)' "$T/free.txt" ||
  fail "the guest after the holder ended did not recover the save"
! cmp -s "$T/before.txt" "$T/free-snap.txt" || fail "the recovery changed nothing: the test proves nothing"
if [ "$bad" -eq 0 ]; then
  echo "SAVE-LOCK: PASS kept out for $ms ms, exit 2, the folder unchanged; free: recovered"
else
  echo "SAVE-LOCK: FAIL"
  exit 1
fi
