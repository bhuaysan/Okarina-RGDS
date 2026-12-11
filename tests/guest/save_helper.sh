#!/bin/sh
# The save's helper thread (runtime/hle/ipc_fs.cpp, the commit): the game's commit returns before
# the durability work is done, so what the helper does after it must still reach the run's end.
#   1. A helper that fails stops the run by name: f_fs_save_go waits for savedata/go.bin; the
#      script first puts a file of its own at savedata.undo.tmp (the helper's first name, which
#      it cannot make then), then go.bin. The program commits (its reply: success, "debug:
#      committed"); the run must stop (exit 3) with the line "guest: STOP ControlArchive commit
#      of frame <f> (on the save's helper thread): cannot make <save-dir>/savedata.undo.tmp",
#      savedata/ as it was, the planted file kept, and no view (savedata.work) left.
#   2. The queue is drained before END: with go.bin there from the start, the commit comes in
#      the first frame and --frames 2 ends the run right after it; under --measure the helper's
#      "durable" SAVE line comes before "guest: END", and savedata/new.bin is the program's.
# Usage: sh tests/guest/save_helper.sh [guest-binary] [fixture-dir]
# Prints "SAVE-HELPER: PASS <summary>" or what failed and "SAVE-HELPER: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
T=${STATE_DIR:-build/save-helper}
rm -rf "$T" && mkdir -p "$T/a/savedata" "$T/b/savedata"
fail() { echo "FAIL: $*"; echo "SAVE-HELPER: FAIL"; exit 1; }
printf 'kept\n' >"$T/a/savedata/read.bin"
sh tools/run-guest.sh "$FX/f_fs_save_go.elf" 120 "$G" --save-dir "$T/a" --frames 20000 >"$T/a.log" 2>&1 &
pid=$!
k=0
until grep -aq '^debug: PASS fs_save_go$' "$T/a.log" 2>/dev/null; do
  k=$((k + 1)); [ $k -le 600 ] || { kill $pid 2>/dev/null; fail "the program did not start: $(tail -n 2 "$T/a.log")"; }
  kill -0 $pid 2>/dev/null || fail "the program ended before go.bin: $(tail -n 2 "$T/a.log")"
  sleep 0.1
done
printf 'mine\n' >"$T/a/savedata.undo.tmp"
printf 'go\n' >"$T/a/savedata/go.bin"
wait $pid; rc=$?
stop=$(grep -a '^guest: STOP ' "$T/a.log" | head -n 1)
want="cannot make $T/a/savedata.undo.tmp"
[ "$rc" -eq 3 ] || fail "1: exit $rc, not 3: $(grep -av '^svc ' "$T/a.log" | tail -n 3)"
printf '%s\n' "$stop" | grep -aEq "^guest: STOP ControlArchive commit of frame [0-9]+ \(on the save's helper thread\): " &&
  [ "${stop##*: }" = "$want" ] || fail "1: the STOP line is '$stop'"
grep -a '^debug: committed$\|^guest: STOP ' "$T/a.log" | head -n 1 | grep -aqx 'debug: committed' ||
  fail "1: the commit's reply was not success before the STOP"
[ "$(grep -ac '^guest: STOP ' "$T/a.log")" -eq 1 ] || fail "1: more than one STOP line"
[ "$(ls -A "$T/a/savedata" | tr '\n' ' ')" = "go.bin read.bin " ] && [ "$(cat "$T/a/savedata/read.bin")" = kept ] ||
  fail "1: savedata/ is not as it was: $(ls -A "$T/a/savedata" | tr '\n' ' ')"
[ "$(cat "$T/a/savedata.undo.tmp")" = mine ] || fail "1: the planted savedata.undo.tmp was not kept"
[ ! -e "$T/a/savedata.work" ] || fail "1: the view savedata.work is left"
printf 'go\n' >"$T/b/savedata/go.bin"
sh tools/run-guest.sh "$FX/f_fs_save_go.elf" 60 "$G" --save-dir "$T/b" --frames 2 --measure 1 >"$T/b.log" 2>&1; rc=$?
[ "$rc" -eq 4 ] || fail "2: exit $rc, not 4: $(grep -av '^svc ' "$T/b.log" | tail -n 3)"
order=$(grep -a '^guest: SAVE frame [0-9]* durable \|^guest: END \|^debug: committed$' "$T/b.log" | cut -d' ' -f1-5 | tr '\n' '|')
case $order in
  "debug: committed|guest: SAVE frame "*" durable|guest: END after 2 frames|"|"guest: SAVE frame "*" durable|debug: committed|guest: END after 2 frames|") ;;
  *) fail "2: committed, durable and END come as '$order'" ;;
esac
python3 -c 'import sys; sys.exit(0 if open(sys.argv[1], "rb").read() == bytes(0x40 + i for i in range(16)) else 1)' "$T/b/savedata/new.bin" ||
  fail "2: savedata/new.bin is not the program's 16 bytes"
[ ! -e "$T/b/savedata.work" ] || fail "2: the view savedata.work is left"
echo "SAVE-HELPER: PASS a failed helper stopped the run by name after a successful commit reply, savedata/ kept; the queue drained before END"
