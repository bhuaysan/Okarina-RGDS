#!/bin/sh
# The save archive's commit under kills between the hook's steps (runtime/hle/ipc_fs.cpp, the
# commit; ROADMAP item 124): OOT3D_FS_KILL_AT kills only at the steps the guest names, so a commit
# that is not one atomic rename (e.g. the undo deleted file by file instead of renamed aside) passes
# tests/guest/save_kill.sh. Here strace kills t_fs_save_kill (SIGKILL, injected) at the n-th call of
# each host call that changes the save directory - mkdirat, renameat2, unlinkat, ftruncate,
# pwrite64, fsync - for every n the uninterrupted run reaches. The next run (smoke.elf on the same
# --save-dir) must find S_c or S_c+1 (c: the commit renames savedata.undo -> savedata.drop that
# returned before the kill), never less than an earlier kill of the same call found, and where
# something waits beside savedata/, the next run killed at each of its own renameat2 and unlinkat
# calls must leave what the plain next run finds. S0-S2: t_fs_save_kill.c's comment (python).
# Usage: sh tests/guest/save_kill_syscalls.sh [guest-binary] [fixture-dir]
# Prints "SAVE-KILL-SYSCALLS: PASS <n> kills, <r> recovery kills", "skip  <why>" (no strace) or
# what failed and "SAVE-KILL-SYSCALLS: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
T=${STATE_DIR:-build/save-kill-syscalls}
command -v strace >/dev/null 2>&1 || { echo "skip  save kills between the hook's steps: no strace on this runner"; exit 0; }
SET=mkdirat,renameat2,unlinkat,ftruncate,pwrite64,fsync
rm -rf "$T" && mkdir -p "$T"
fail() { echo "FAIL: $*"; echo "SAVE-KILL-SYSCALLS: FAIL"; exit 1; }
python3 - "$T" <<'EOF' || fail "cannot write S0-S2"
import hashlib, sys
t = sys.argv[1]
def line(name, data):
    return "%s %s  -" % (name, hashlib.sha256(data).hexdigest())
a1 = bytearray((i * 5 + 1) & 0xFF for i in range(0x100))
a1[0x10:0x14] = b"\xee" * 4
b1 = bytes(0xB0 + i for i in range(0x40))
a2 = bytes((i * 3 + 7) & 0xFF for i in range(0x100))
r = b"kill 270\n"
for k, v in {"S0": [line("read.bin", r)],
             "S1": [line("a.bin", bytes(a1)), line("b.bin", b1), line("read.bin", r)],
             "S2": [line("a.bin", a2), line("read.bin", r)]}.items():
    open("%s/%s" % (t, k), "w").write("\n".join(["savedata"] + v) + "\n")
EOF
seed() { rm -rf "$1" && mkdir -p "$1/savedata" && printf 'kill 270\n' >"$1/savedata/read.bin"; }
snap() {  # tools/save-kill.sh's form
  ls -A "$1"
  if [ -d "$1/savedata" ]; then
    for f in $(ls -A "$1/savedata"); do printf '%s ' "$f"; sha256sum <"$1/savedata/$f"; done
  fi
}
which_s() { for k in 0 1 2; do cmp -s "$1" "$T/S$k" && { echo $k; return; }; done; echo X; }
traced() {  # traced <elf> <save-dir> <trace> [<call> <n>]: the run, under strace
  if [ $# -gt 3 ]; then
    strace -f -q -o "$3" -e trace=$SET -e inject="$4":signal=SIGKILL:when="$5" \
      sh tools/run-guest.sh "$1" 30 "$G" --save-dir "$2" >"$3.log" 2>&1
  else
    strace -f -q -o "$3" -e trace=$SET sh tools/run-guest.sh "$1" 30 "$G" --save-dir "$2" >"$3.log" 2>&1
  fi
}
next() { sh tools/run-guest.sh "$FX/smoke.elf" 30 "$G" --save-dir "$1" >"$1.next.log" 2>&1; }
seed "$T/p"
traced "$FX/t_fs_save_kill.elf" "$T/p" "$T/p.tr"
grep -aq '^debug: PASS fs_save_kill$' "$T/p.tr.log" || fail "t_fs_save_kill does not pass under strace: $(tail -n 1 "$T/p.tr.log")"
# A trace of a run that changed the save directory has lines; a missing or empty one (a count of 0
# for every call) is the trace file lost or never written: keep $T and show what is there.
[ -s "$T/p.tr" ] || {
  echo "FAIL: p.tr missing or empty (strace wrote no trace); kept $T:"; ls -l "$T"
  echo "--- last lines of p.tr.log:"; tail -n 10 "$T/p.tr.log" 2>&1
  echo "SAVE-KILL-SYSCALLS: FAIL"; exit 1
}
next "$T/p"; snap "$T/p" >"$T/P"
[ "$(which_s "$T/P")" = 2 ] || fail "the uninterrupted run's save directory is not S2"
kills=0 rk=0
for call in $(echo $SET | tr , ' '); do
  # strace counts an injection's calls per tracee (strace(1), --inject: "per system call and per
  # tracee"): the guest thread and the save's helper thread (runtime/hle/ipc_fs.cpp, the commit)
  # each count from 1, and when=n kills at whichever of them reaches its n-th call first. So n runs
  # to the larger of the two counts. Not reached this way: a helper call whose n-th comes after
  # the guest thread's n-th call of the same kind (the guest's are into savedata.work, the view,
  # which no later run reads) - tests/guest/save_kill.sh kills at each of the helper's steps.
  calls=$(grep -a "^[0-9]* $call(" "$T/p.tr" | cut -d' ' -f1 | sort | uniq -c | sort -n | tail -n 1 | awk '{print $1}')
  calls=${calls:-0}
  prev=0 n=1
  while [ $n -le "$calls" ]; do
    seed "$T/sd"
    traced "$FX/t_fs_save_kill.elf" "$T/sd" "$T/w.tr" "$call" $n
    grep -aq 'killed by SIGKILL' "$T/w.tr" || fail "$call #$n: no kill"
    kills=$((kills + 1))
    c=$(grep -ac 'renameat2(.*/savedata\.undo", .*/savedata\.drop", 0) = 0' "$T/w.tr")
    left=$(ls -A "$T/sd" | tr '\n' ' ')
    rm -rf "$T/rk0" && cp -R "$T/sd" "$T/rk0"
    next "$T/sd"; snap "$T/sd" >"$T/X"; s=$(which_s "$T/X")
    { [ "$s" != X ] && [ "$s" -ge "$c" ] && [ "$s" -le $((c + 1)) ] && [ "$s" -ge "$prev" ]; } ||
      fail "killed at $call #$n ($c commits done; left: $left): the next run found S$s, not S$c or S$((c + 1)): $(tr '\n' ' ' <"$T/X" | cut -c1-200)"
    prev=$s
    if [ "$left" != "savedata " ]; then
      for rcall in renameat2 unlinkat; do
        m=1
        while [ $m -le 20 ]; do
          rm -rf "$T/rk" && cp -R "$T/rk0" "$T/rk"
          traced "$FX/smoke.elf" "$T/rk" "$T/r.tr" "$rcall" $m
          grep -aq 'killed by SIGKILL' "$T/r.tr" || break
          rk=$((rk + 1))
          next "$T/rk"; snap "$T/rk" >"$T/RX"
          cmp -s "$T/RX" "$T/X" ||
            fail "killed at $call #$n, the next run killed at its $rcall #$m: the run after it found S$(which_s "$T/RX"), not S$s"
          m=$((m + 1))
        done
      done
    fi
    n=$((n + 1))
  done
done
[ $kills -ge 20 ] || fail "only $kills kills"
rm -rf "$T/rk" "$T/rk0"
echo "SAVE-KILL-SYSCALLS: PASS $kills kills, $rk recovery kills"
