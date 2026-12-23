#!/bin/sh
# tools/linux/accept.sh and accept.py without a device: the refusals by name, the four commands'
# replays through the real play.sh over a fake ssh and scp, and report's verdicts on fixed log and
# mem lines (a pass, each way to fail, and what was not measured).
# Usage: sh tests/tools/linux-accept-check.sh <scratch dir>
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
S=$1; rm -rf "$S"; mkdir -p "$S/bin" "$S/out"; S=$(cd "$S" && pwd)
fail=0; n=0
bad() { echo "FAIL $*"; fail=1; }
# The fake device. play.sh's and accept.sh's scripts arrive on stdin; each is told by a word only
# it has. $S/dev holds its state: charger, running (how many more asks find a game), kind (the log).
mkdir -p "$S/dev"
cat >"$S/bin/ssh" <<'EOF'
#!/bin/sh
# the words after the host are the command; a script for "sh -s" is on stdin
D=$FAKE
while [ $# -gt 0 ]; do case "$1" in -o) shift 2 ;; *) break ;; esac; done
shift; cmd="$*"
case "$cmd" in *"sh -s"*) script=$(cat) ;; *) script=; case "$cmd" in "tar -xf"*) cat >/dev/null ;; esac ;; esac
echo "ssh $cmd" >>"$D/calls"
# play.sh's scripts begin with its helpers, which are no sign of which script it is
case "$script" in *"game() {"*) body=$(printf '%s\n' "$script" | sed '1,/^game() {/d') ;; *) body=$script ;; esac
case "$cmd$body" in
  *"echo \"kernel "*) echo "kernel 7.2.7-banana"; echo "brightness 499 499 of 1666 1666 "; echo "volume 60% "
    echo "charger $(cat "$D/charger")"; echo "battery Full 100 %"; echo "start-temp cpu 40000 gpu 40000" ;;
  *"tar -cf - -C /data/okarina/replay/accept-"*) mkdir -p "$D/shots"; echo P6 >"$D/shots/8-71.ppm"; tar -cf - -C "$D/shots" . ;;
  *'R=$1; i=0; g='*) echo "game 100.0"; echo "shot 8 at 108.0: crtc 71"; echo "frame 148.5" ;;
  *'"game running: '*) echo "installed: $(cat "$D/version")"; r=$(cat "$D/running"); if [ "$r" -gt 0 ]; then echo $((r - 1)) >"$D/running"; echo "game running: 77"; else echo "game running: no"; fi ;;
  *"next-run.txt\" && sync"*) echo "$cmd" >>"$D/replays" ;;
  *'while kill -0 "$G"'*) cat "$D/mem" ;;
  *"okarina-*.log"*) cat "$D/log" ;;
  *'cat "$1/guest.log"'*) cat "$D/guest" ;;
  *"oom-kill"*) cat "$D/dmesg" ;;
  *"game; true"*) echo 4711 ;;
esac
exit 0
EOF
printf '#!/bin/sh\necho "scp $*" >>"$FAKE/calls"\n' >"$S/bin/scp"
printf '#!/bin/sh\nexit 0\n' >"$S/bin/sleep"
chmod +x "$S/bin/ssh" "$S/bin/scp" "$S/bin/sleep"
for r in 20261213-165552-kokiri 20261213-170224-hyrule 20261213-170701-boss; do
  mkdir -p "$S/out/$r/recording/save"
  echo "# end at frame 13184" >"$S/out/$r/recording/play.input"
done
: >"$S/bin/drmshot"; chmod +x "$S/bin/drmshot"
run() { FAKE=$S/dev PLUS=fake PLAY_OUT=$S/out DRMSHOT=$S/bin/drmshot PATH=$S/bin:$PATH \
  ACCEPT_WAIT_MAX=${WAITS:-60} sh "$here/tools/linux/accept.sh" "$@"; }
# expect <exit code> <text in the output> <label> -- <accept.sh arguments>
expect() {
  want=$1 text=$2 label=$3; shift 4; n=$((n + 1))
  out=$(run "$@" 2>&1 </dev/null); rc=$?
  [ "$rc" -eq "$want" ] || bad "$label: exit $rc, want $want: $(printf '%s' "$out" | tail -n 3)"
  printf '%s\n' "$out" | grep -qF -- "$text" || bad "$label: no '$text' in: $(printf '%s' "$out" | tail -n 8)"
}
# logs <dir> <late in one second> <avail kB> <charger>: an okarina.log, guest.log and mem.txt of 70 s
logs() {
  python3 - "$@" <<'EOF'
import sys
d, late, avail, charger = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
N = 70
out = ["okarina: start", "player mode: a draw the renderer cannot make is left out, the game plays on (a guest STOP still ends the run)", "first frame shown"]
def screen(l): return "on time %d, late %d (2+ %d), early 0, load pauses 0" % (30 - l, l, int(l > 0))
for i in range(N):
    l = late if i == 40 else 0
    out.append("WINDOW %d s: guest frames %d-%d; audio read 200, underruns 0, silence 0; ms wait 500.0 parse 5.0 draw 300.0 (3000 draws, 900 calls) flush 1.0 load 1.0 read-back 0.0 transfer 1.0 shader 0.0 (0) texture 1.0 (2) present 20.0 swap 1.0; longest interval 33.5 ms; on the display top: %s; bottom: %s; display refresh top 16.667 ms (60), bottom 16.667 ms (60); guest VBlanks 60.0000 a second (60)" % (i, 60 * i, 60 * i + 60, screen(l), screen(0)))
out.append("MEASURE interval 1: 2100 frames in 70 s after 30 s warm-up; frame time p50 33.336 ms p95 33.597 ms max 40.0 ms; fps p50 30.00 p95 29.76 mean 29.93; RSS app 74876 kB guest 92284 kB")
for k, l in (("top", late), ("bottom", 0)):
    out.append("MEASURE pictures on the display, %s: 2100 intervals between new pictures shown; in refreshes: 1: 0, 2: 2100, 3: 0, 4+: 0; never shown 0; queued: at their refresh 2100, later 0, earlier 0; against the guest's VBlanks: on time %d, late %d (by 2 or more refreshes %d), early 0, load pauses 0" % (k, 30 * N - l, l, int(l > 0)))
out.append("MEASURE audio over the window: read 14000, 200.0 a second, underruns 0, silence 0 of 3360000 output frames at 48000 Hz (0.00 %)")
out.append("END ok: frames read 13185, published 13185")
open(d + "/log", "w").write("\n".join(out) + "\n")
open(d + "/guest", "w").write("".join("guest: MEASURE frames %d-%d, mean ms per frame: frame 16.7 | game 5.0 | compare 1.0 copy 0.5 | slot 0.5 | in the game: dsp 1.0 ms per frame, the write-fault handler over the block: 600 faults, 6000 us\n" % (a, a + 59) for a in range(0, 60 * N, 60)))
open(d + "/mem", "w").write("".join("mem %.2f avail %d free 90000 shmem 180000 cmafree 66000 app-rss 58400 guest-rss 74804 temp 66000 gpu performance 800000000 cpu performance 1992000 gputemp 65000 cool 0 0 cpumax 1992000 gpumax 800000000 bat Discharging %d %s 4000000 charger %s light 499 499\n" % (1000 + 10 * i, avail, 90 - i, "-1000000", charger) for i in range(5)))
EOF
}
echo 1 >"$S/dev/charger"; echo 0 >"$S/dev/running"; echo v1 >"$S/dev/version"; : >"$S/dev/dmesg"; : >"$S/dev/calls"
logs "$S/dev" 0 500000 1
# The refusals.
expect 2 "sh tools/linux/accept.sh rate" "no command: the usage" --
expect 2 "sh tools/linux/accept.sh rate" "an unknown command" -- cool
expect 2 "--room needs a value" "--room without a value" -- rate --room
expect 2 "--room takes degrees C, not 'warm'" "a room that is no number" -- heat --room warm
expect 2 "report does not take --room" "an option of another command" -- report --room 21
expect 2 "rate does not take --played" "another command's option" -- rate --played ok
[ ! -s "$S/dev/calls" ] || bad "a refusal called the device"
n=$((n + 1)); mv "$S/out/20261213-170701-boss" "$S/boss"
expect 2 "no recording of boss in" "a scene not recorded, before any run" -- rate
[ ! -s "$S/dev/calls" ] || bad "a missing recording called the device"
mv "$S/boss" "$S/out/20261213-170701-boss"
# Nothing measured yet.
expect 0 "P1 rate: not measured - no run" "an empty report" -- report
expect 1 "no played run" "a word on a run that is not there" -- report --played ok
n=$((n + 1)); [ "$(run report | grep -c '^P[1-7] .*: not measured - ')" -eq 7 ] || bad "an empty report has not seven lines"
# A game that runs is waited for, then refused; nothing is ended.
echo 99 >"$S/dev/running"; WAITS=2
expect 1 "a game still runs after" "a game that does not end" -- rate
[ ! -e "$S/dev/replays" ] || bad "a replay was started while a game ran"
echo 1 >"$S/dev/running"; WAITS=60
# rate: twelve replays, the first of each scene not counted.
# Exactly 99% on the top panel, including one picture two refreshes late.
logs "$S/dev" 21 500000 1
expect 0 "accept: a game runs on the device; waiting" "rate waits, then runs" -- rate --room 21.5
n=$((n + 1)); [ "$(wc -l <"$S/dev/replays")" -eq 12 ] || bad "rate made $(wc -l <"$S/dev/replays") replays, not 12"
d=$(ls -d "$S"/out/accept/*-rate)
[ "$(cut -d ' ' -f 1-3 "$d/runs.txt" | tr '\n' ';')" = "rate kokiri 0;rate kokiri 1;rate kokiri 2;rate kokiri 3;rate hyrule 0;rate hyrule 1;rate hyrule 2;rate hyrule 3;rate boss 0;rate boss 1;rate boss 2;rate boss 3;" ] || bad "rate's runs.txt: $(cat "$d/runs.txt")"
grep -q 'replay/accept .*--profile 1 --profile-off 1 --warmup 30 --measure 300' "$S/dev/replays" || bad "the replay's folder or window: $(head -n 1 "$S/dev/replays")"
grep -qx 'room 21.5' "$d/conditions.txt" && grep -qx 'version v1' "$d/conditions.txt" && grep -qx 'power charger' "$d/conditions.txt" || bad "the conditions: $(cat "$d/conditions.txt")"
expect 0 "P1 rate: pass - locked: kokiri 3 of 3, hyrule 3 of 3, boss 3 of 3" "nine locked runs pass" -- report
expect 0 "top 99.00 %, bottom 100.00 % on time, 1+0 late by 2+" "P1 still reports long delays" -- report
n=$((n + 1))
python3 "$here/tools/perf-attribute.py" boss "$S/dev/log" "$S/dev/guest" |
  grep -q '^perf: SLOW boss ' || bad "the default rule still rejects a picture two refreshes late"
sed -i '/^WINDOW 40 s:/s/underruns 0/underruns 1/; /^MEASURE audio/s/underruns 0/underruns 1/' "$S/dev/log"
for rule in --plus-p1 --plus-p2; do
  n=$((n + 1))
  python3 "$here/tools/perf-attribute.py" "$rule" boss "$S/dev/log" "$S/dev/guest" |
    grep -q '^perf: SLOW boss ' || bad "an underrun outside transitions still fails $rule"
done
expect 0 "P3 memory: not measured - lowest available 488 MB over 12 runs" "memory over a part of the runs is not a pass" -- report
# heat on both powers; first; a played run.
logs "$S/dev" 21 500000 1
: >"$S/dev/replays"
expect 0 "heat boss 2: perf: END boss" "P2 accepts exactly 99% on the charger" -- heat
[ "$(wc -l <"$S/dev/replays")" -eq 6 ] || bad "heat made $(wc -l <"$S/dev/replays") replays, not 6"
expect 0 "P2 heat: not measured - charger: hyrule 2 locked" "one chain is not both" -- report
echo 0 >"$S/dev/charger"
expect 1 "the charger was plugged or unplugged during kokiri 1" "a charger that changes ends the chain" -- heat
logs "$S/dev" 21 490000 0
/usr/bin/sleep 1.1   # a folder of a later second
expect 0 "heat boss 2: perf: END boss" "P2 accepts exactly 99% on battery" -- heat
expect 0 "boss 2 locked (top 99.00 %, bottom 100.00 % on time, 1+0 late by 2+" "P2 keeps the delay count" -- report
: >"$S/dev/calls"
logs "$S/dev" 0 500000 1; echo 1 >"$S/dev/charger"
expect 0 "look at " "first" -- first
grep -q 'ssh .*/data/okarina/replay/accept-.*-first' "$S/dev/calls" || bad "first has no folder of its own"
expect 0 "P5 first start: not measured - waited 48 s, the progress text not looked at" "captures nobody looked at" -- report
echo yes >"$(ls -d "$S"/out/accept/*-first)/text-seen.txt"
p=$S/out/20261215-120000-accept-played; mkdir -p "$p"
cp "$S/dev/log" "$p/okarina.log"; cp "$S/dev/mem" "$p/mem.txt"; echo "[ 12.000] Out of memory: Killed process 9" >"$p/device.txt"
expect 0 "P6 played run: not measured" "a played run without the maintainer's word" -- report
expect 0 "P6 played run: pass - 1 minutes, lowest available 488 MB, END ok; the maintainer: ok" "his word kept" -- report --played ok
for k in "P1 rate" "P2 heat" "P3 memory" "P4 stability" "P5 first start" "P7 battery"; do
  expect 0 "$k: pass - " "everything measured and good: $k" -- report
done
expect 0 "4.00 W on average, 4.2 hours from 4247 mAh; the charge fell from 90 to 86 %" "the battery's numbers" -- report
# Each way to fail, on the runs as they are.
first=$S/out/replays/$(tail -n 1 "$S"/out/accept/*-first/runs.txt | cut -d ' ' -f 4)
keep() { cp "$1" "$S/kept"; }
back() { cp "$S/kept" "$1"; }
keep "$first/okarina.log"
echo "pica: STOP DRAWELEMENTS frame 9 (player mode: the draw is left out, the game plays on)" >>"$first/okarina.log"
expect 0 "P4 stability: fail - first kokiri 1: 1 lines such as: pica: STOP" "one draw left out" -- report
expect 0 "P5 first start: fail" "the first start with a draw left out" -- report
back "$first/okarina.log"
sed -i 's/^END ok/END FAIL/' "$first/okarina.log"
expect 0 "P4 stability: fail - first kokiri 1: no END ok" "a run that does not end well" -- report
back "$first/okarina.log"
keep "$first/mem.txt"; sed -i '3s/avail [0-9]*/avail 262143/' "$first/mem.txt"
expect 0 "P3 memory: fail - first kokiri 1 fell to 255 MB" "under the floor" -- report
sed -i '3s/avail [0-9]*/avail 262144/' "$first/mem.txt"
expect 0 "P3 memory: pass" "at the floor" -- report
back "$first/mem.txt"
keep "$first/device.txt"; echo "[ 1010.5] oom-kill:constraint=CONSTRAINT_NONE" >"$first/device.txt"
expect 0 "P3 memory: fail - first kokiri 1 has 1 out-of-memory lines" "an out-of-memory line of the run" -- report
back "$first/device.txt"
r=$S/out/replays/$(tail -n 1 "$(ls -d "$S"/out/accept/*-heat-battery | tail -n 1)/runs.txt" | cut -d ' ' -f 4)
keep "$r/mem.txt"; sed -i 's/avail [0-9]*/avail 450000/' "$r/mem.txt"
expect 0 "P3 memory: fail - heat-battery boss fell by 39 MB" "round 2 under round 1" -- report
back "$r/mem.txt"
expect 0 'P6 played run: fail' "what the maintainer found" -- report --played "stutter at the bridge"
logs "$S/dev" 25 500000 1
n=$((n + 1))
python3 "$here/tools/perf-attribute.py" --plus-p2 boss "$S/dev/log" "$S/dev/guest" |
  grep -q '^perf: SLOW boss ' || bad "P2 rejects a panel below 99%"
expect 0 "rate boss 3: perf: SLOW boss" "a slow rate is a result, not an error" -- rate
expect 0 "P1 rate: fail - locked: kokiri 0 of 3, hyrule 0 of 3, boss 0 of 3" "nine runs that are not locked" -- report
expect 0 "worst 60 s 98.61 %" "the worst minute" -- report
# No script of accept.sh names the words play.sh's game() looks for: it would find the script.
n=$((n + 1)); ! grep -q 'okarina-linux --files' "$here/tools/linux/accept.sh" || bad "accept.sh holds play.sh's game() words"
# The memory line: play.sh's summary reads the fixed columns, and the new fields stand behind them.
n=$((n + 1))
line=$(sed -n '/^SAMPLER=/,/^'"'"'$/p' "$here/tools/linux/play.sh" | grep 'echo "mem ')
printf '%s\n' "$line" | grep -q 'echo "mem .* avail .* free .* shmem .* cmafree .* app-rss .* guest-rss .* temp .* gpu .* cpu .* gputemp .* cool .* cpumax .* gpumax .* bat .* charger .* light ' || bad "the memory line's fields: $line"
[ "$fail" -eq 0 ] || { echo "LINUX ACCEPT CHECK: FAIL"; exit 1; }
echo "LINUX ACCEPT CHECK: PASS $n cases"
