#!/bin/sh
# Round 163: --ab and --plan (case 15). Round 152 (ROADMAP item 112): tools/device-measure.sh against a fake adb. Round 153: --commit
# (the APK's commit in .meta, else unknown) and a copy of the script in a path with a space, its
# two default verdict tools stubbed beside it (case 12).
# Usage: sh tests/tools/device-measure-check.sh <scratch dir>   (last line: DEVICE MEASURE CHECK: PASS <n> cases)
# The fake adb (DM_ADB) answers from canned files in $FAKE and appends every call to $FAKE/calls.txt:
#   devices.txt  the `adb devices -l` text         thermal.txt  one gpu-thermal value per call (the last repeats)
#   logcat.txt   what `logcat -d -s OOT3D` shows   guest.txt    files/guest.log
#   fail-start   present: the first `am start` exits 1 (consumed)
#   stay.txt     the "previous" stay_on_while_plugged_in
#   uid.txt      what `id -u` prints (round 155, --trace; absent: 0)
#   stage/       round 156: `push <src> <dest>` keeps the md5 of src under stage/<dest's name>; a run-as
#                `cp <stage file> <app file>` moves it to apps/<app file>; `run-as md5sum <app file>` reads it
#   hang-restore present: `settings put` hangs (adb gone at the restore)
#   no-cp        present: the run-as copy does nothing (the md5 check must then fail)
set -u
W=$1
here=$(cd "$(dirname "$0")/../.." && pwd)
SCRIPT=${DM_SCRIPT:-$here/tools/device-measure.sh}
n=0; bad=0
rm -rf "$W"; mkdir -p "$W"
FAKE=$W/fake; export FAKE

cat >"$W/adb" <<'EOF'
#!/bin/sh
# fake adb: [-s SER] <cmd> ...
[ "$1" = -s ] && shift 2
echo "$*" >>"$FAKE/calls.txt"
case $1 in
  devices) cat "$FAKE/devices.txt" ;;
  install) exit 0 ;;
  pull) echo "trace of $2" >"$3" ;;
  push) mkdir -p "$FAKE/stage"; md5sum <"$2" | cut -d' ' -f1 >"$FAKE/stage/$(basename "$3")" ;;
  logcat) [ "$2" = -c ] && exit 0; cat "$FAKE/logcat.txt" ;;
  shell)
    shift
    case $* in
      *gpu-thermal*) head -n 1 "$FAKE/thermal.txt"; [ "$(wc -l <"$FAKE/thermal.txt")" -gt 1 ] && sed -i 1d "$FAKE/thermal.txt" ;;
      *"settings put"*) [ -e "$FAKE/hang-restore" ] && exec sleep 30 ;;
      *"settings get"*) cat "$FAKE/stay.txt" ;;
      *libguest*) echo 0 ;;
      *"run-as"*"sh -c"*)
        mkdir -p "$FAKE/apps"
        [ -e "$FAKE/no-cp" ] || for pair in $(printf '%s\n' "$*" | grep -o 'cp [^ ]* [^ ]*' | tr ' ' ','); do
          src=$(echo "$pair" | cut -d, -f2); dst=$(echo "$pair" | cut -d, -f3)
          [ -f "$FAKE/stage/$(basename "$src")" ] && cp "$FAKE/stage/$(basename "$src")" "$FAKE/apps/$(echo "$dst" | tr / _)"
        done
        for pair in $(printf '%s\n' "$*" | grep -o 'mv [^ ]* [^ ]*' | tr ' ' ','); do
          a=$FAKE/apps/$(echo "$pair" | cut -d, -f2 | tr / _); b=$FAKE/apps/$(echo "$pair" | cut -d, -f3 | tr / _)
          [ -f "$a" ] && mv "$a" "$b"
        done ;;
      *"run-as"*md5sum*) f=$FAKE/apps/$(echo "${*##* }" | tr / _); [ -f "$f" ] && echo "$(cat "$f")  x" ;;
      *"am start"*) if [ -e "$FAKE/fail-start" ]; then rm "$FAKE/fail-start"; exit 1; fi ;;
      *"run-as"*"guest.log"*) cat "$FAKE/guest.txt" ;;
      *thermalservice*) echo "Thermal Status: 0" ;;
      "id -u") if [ -e "$FAKE/uid.txt" ]; then cat "$FAKE/uid.txt"; else echo 0; fi ;;
    esac ;;
esac
exit 0
EOF
chmod +x "$W/adb"
C=$FAKE/calls.txt

setup() { # setup <devices text> <thermal values...>
  rm -rf "$FAKE"; mkdir -p "$FAKE"
  printf '%s\n' "List of devices attached" "$1" >"$FAKE/devices.txt"; shift
  printf '%s\n' "$@" >"$FAKE/thermal.txt"
  printf 'PERF window\nEND ok\n' >"$FAKE/logcat.txt"
  printf 'guest: image exec 0x00100000+0x3c99a8 end 0x005c8000 entry 0x00100000 stack 0x4000\nguest: end\n' >"$FAKE/guest.txt"
  echo 2 >"$FAKE/stay.txt"
  : >"$FAKE/calls.txt"
}
ONE="SER1   device usb:1 product:rk3568_u model:RG_DS transport_id:1"
TWO="SER2   device usb:2 product:rk3568_u model:RG_DS transport_id:2"
run() { # run <outfile> <args...>; env: DM_* below
  o=$1; shift
  DM_ADB="$W/adb" DM_POLL=${DM_POLL:-0} DM_TIMEOUT=${DM_TIMEOUT:-3} \
    DM_ATTR='echo perf: END stub' DM_CHECK='echo perf: CHECK stub same' \
    sh "$SCRIPT" "$@" --commit abc1234 >"$o" 2>&1
}
ck() { # ck <label> <condition exit code>
  n=$((n + 1))
  [ "$2" -eq 0 ] || { bad=$((bad + 1)); echo "FAIL: $1"; }
}
has() { grep -q -- "$2" "$1"; }
lineno() { grep -n -- "$2" "$1" | head -n 1 | cut -d: -f1; }

unset ANDROID_SERIAL

# 1. one device: a run ends END ok, pulls both files, prints both verdicts and the last line.
setup "$ONE" 40000
run "$W/o1" sword-route-audio 1 --out "$W/out1"; rc=$?
ck "one device: exit 0" $rc
ck "one device: last line" $(tail -n 1 "$W/o1" | grep -q '^MEASURE-RUN: 1 of 1 sword-route-audio ' ; echo $?)
ck "END ok: log pulled" $(grep -q 'END ok' "$W/out1/sword-route-audio-1.log"; echo $?)
ck "END ok: guest.log pulled" $(grep -q 'guest: end' "$W/out1/sword-route-audio-1.guest.log"; echo $?)
ck "END ok: meta has commit and start temperature" $(grep -q 'commit=abc1234' "$W/out1/sword-route-audio-1.meta" && grep -q 'gpu_thermal_start=40.0' "$W/out1/sword-route-audio-1.meta"; echo $?)
ck "verdicts printed" $(has "$W/o1" 'perf: END stub' && has "$W/o1" 'perf: CHECK stub same'; echo $?)
ck "the profile's extras and a fresh save name reach am start" $(grep -q 'am start -n dev.oot3dnative.app/.Main --es image code.elf .*--es input sword.input .*--es save m' "$FAKE/calls.txt"; echo $?)
ck "a profile whose rows are 1x names that picture (--ei native 0 --ei lever 0), after the app's default of D46, so --extra still wins" $(grep -q 'am start .*--es input sword.input .*--ei native 0 --ei lever 0 --es save m' "$FAKE/calls.txt"; echo $?)

# 2. calls in order: three force-stops (ours, H11's two), wake, unlock, stayon; the restore last.
C=$FAKE/calls.txt
a=$(lineno $C 'force-stop dev.oot3dnative.app'); b=$(lineno $C 'force-stop com.cghs.stresstest'); c=$(lineno $C 'force-stop com.rockchip.devicetest')
d=$(lineno $C 'KEYCODE_WAKEUP'); e=$(lineno $C 'dismiss-keyguard'); f=$(lineno $C 'svc power stayon true'); g=$(lineno $C 'am start')
ck "order: force-stop x3, wake, unlock, stayon, start" $([ "$a" -lt "$b" ] && [ "$b" -lt "$c" ] && [ "$c" -lt "$d" ] && [ "$d" -lt "$e" ] && [ "$e" -lt "$f" ] && [ "$f" -lt "$g" ]; echo $?)
ck "stayon restored last, to the previous value" $(tail -n 1 $C | grep -q 'settings put global stay_on_while_plugged_in 2'; echo $?)
ck "stayon is true (every power source), never usb" $(grep -q 'svc power stayon true' $C && ! grep -q 'stayon usb' $C; echo $?)
ck "never pm clear or uninstall" $(! grep -qE 'pm clear|uninstall' $C; echo $?)

# 3. device selection: none, two, ANDROID_SERIAL picks one of two.
setup "" 40000
run "$W/o3" title-10min-audio 1 --out "$W/out3"; rc=$?
ck "no device: exit 2, no run" $([ $rc -eq 2 ] && has "$W/o3" 'no rk3568_u' && ! grep -q 'force-stop' $C; echo $?)
setup "$ONE
$TWO" 40000
run "$W/o4" title-10min-audio 1 --out "$W/out4"; rc=$?
ck "two devices: refused, nothing run" $([ $rc -eq 2 ] && has "$W/o4" '2 rk3568_u devices' && ! grep -q 'force-stop' $C; echo $?)
ANDROID_SERIAL=SER2 run "$W/o4b" sword-route-audio 1 --out "$W/out4b"; rc=$?
ck "ANDROID_SERIAL picks one of two" $([ $rc -eq 0 ]; echo $?)

# 4. thermal wait: passes after hot readings, and gives up.
setup "$ONE" 61000 58000 49000
run "$W/o5" sword-route-audio 1 --out "$W/out5"; rc=$?
ck "thermal wait passes" $([ $rc -eq 0 ] && [ "$(grep -c 'waiting' "$W/o5")" -eq 2 ] && grep -q 'gpu_thermal_start=49.0' "$W/out5/sword-route-audio-1.meta"; echo $?)
setup "$ONE" 61000
DM_THERMAL_GIVEUP=2 DM_POLL=1 run "$W/o6" sword-route-audio 1 --out "$W/out6"; rc=$?
ck "thermal give-up: error line, run failed, no am start" $([ $rc -eq 1 ] && has "$W/o6" 'ERROR gpu-thermal still' && ! grep -q 'am start' $C && tail -n 1 "$W/o6" | grep -q '^MEASURE-RUN: 0 of 1 '; echo $?)
ck "give-up: stayon still restored" $(tail -n 1 $C | grep -q 'settings put global stay_on_while_plugged_in 2'; echo $?)

# 5. FAIL marks the run failed; logs are still pulled; stayon restored; the next run goes on.
setup "$ONE" 40000
printf 'FAIL no presentation display\n' >"$FAKE/logcat.txt"
run "$W/o7" sword-route-audio 2 --out "$W/out7"; rc=$?
ck "FAIL: both runs failed, exit 1" $([ $rc -eq 1 ] && tail -n 1 "$W/o7" | grep -q '^MEASURE-RUN: 0 of 2 ' && has "$W/out7/sword-route-audio-2.meta" 'state=fail'; echo $?)
ck "FAIL: log pulled, stayon restored" $(grep -q FAIL "$W/out7/sword-route-audio-1.log" && tail -n 1 $C | grep -q 'stay_on_while_plugged_in 2'; echo $?)

# 6. the retry: one adb failure at am start is retried once and the run counts.
setup "$ONE" 40000
: >"$FAKE/fail-start"
run "$W/o8" sword-route-audio 1 --out "$W/out8"; rc=$?
ck "retry: ok after one failed start" $([ $rc -eq 0 ] && tail -n 1 "$W/o8" | grep -q '^MEASURE-RUN: 1 of 1 ' && [ "$(grep -c 'am start' $C)" -eq 2 ] && has "$W/o8" 'retrying once'; echo $?)

# 7. --apk: install, then one discarded run that does not count.
setup "$ONE" 40000
run "$W/o9" sword-route-audio 1 --apk "$W/x.apk" --out "$W/out9"; rc=$?
ck "apk: install -r, discarded run, then 1 of 1" $([ $rc -eq 0 ] && grep -q "install -r $W/x.apk" $C && has "$W/o9" 'discarded run' && [ -e "$W/out9/sword-route-audio-discard.log" ] && [ "$(grep -c 'am start' $C)" -eq 2 ] && tail -n 1 "$W/o9" | grep -q '^MEASURE-RUN: 1 of 1 '; echo $?)

# 8. Ctrl-C / kill while the run waits: the previous setting is restored by the trap.
setup "$ONE" 61000
DM_POLL=1 DM_THERMAL_GIVEUP=100 DM_ADB="$W/adb" DM_ATTR=true DM_CHECK=true \
  sh "$SCRIPT" sword-route-audio 1 --out "$W/out10" >"$W/o10" 2>&1 &
pid=$!
t=0; while [ $t -lt 50 ] && ! grep -q 'waiting' "$W/o10" 2>/dev/null; do sleep 0.2; t=$((t + 1)); done
kill -TERM $pid; wait $pid; rc=$?
ck "TERM: exit 130" $([ $rc -eq 130 ]; echo $?)
ck "TERM: stayon restored at the end" $(tail -n 1 $C | grep -q 'settings put global stay_on_while_plugged_in 2'; echo $?)

# 8b. adb gone at the restore: the call is cut by DM_RESTORE_TIMEOUT, the script ends, stderr names the setting.
setup "$ONE" 40000
touch "$FAKE/hang-restore"
t0=$(date +%s)
DM_RESTORE_TIMEOUT=1 run "$W/o10b" sword-route-audio 1 --out "$W/out10b"; rc=$?
t1=$(date +%s)
ck "restore hangs: script still ends within the timeout, run ok" $([ $rc -eq 0 ] && [ $((t1 - t0)) -lt 15 ]; echo $?)
ck "restore hangs: stderr names the unrestored setting" $(has "$W/o10b" 'stay_on_while_plugged_in left unrestored'; echo $?)

# 9. the game, not the triangle: image/romfs extras on every profile; a small image makes the run failed.
ck "every profile's am start carries the game image and romfs" $(for pr in title-10min-audio sword-route-audio village-cold-shaders title-power-wake; do setup "$ONE" 40000; run "$W/og" $pr 1 --out "$W/outg" ; grep -q 'am start .*--es image code.elf --es romfs oot3d.cci:0x2fd800:0x1c00c3f0' $C || echo 1; done | grep -q 1; echo $((1 - $?)))
setup "$ONE" 40000
printf 'guest: image exec 0x00100000+0x278 end 0x00101000 entry 0x00100000 stack 0x4000\nguest: end\n' >"$FAKE/guest.txt"
run "$W/o12" sword-route-audio 1 --out "$W/out12"; rc=$?
ck "triangle run: failed: not the game" $([ $rc -eq 1 ] && has "$W/out12/sword-route-audio-1.meta" 'state=failed: not the game' && tail -n 1 "$W/o12" | grep -q '^MEASURE-RUN: 0 of 1 '; echo $?)
setup "$ONE" 40000
: >"$FAKE/guest.txt"
run "$W/o13" sword-route-audio 1 --out "$W/out13"; rc=$?
ck "empty guest.log: failed: not the game" $([ $rc -eq 1 ]; echo $?)

# 10. village: measure 265, interval 1, warm by default (printed), --cold empties the cache first.
setup "$ONE" 40000
run "$W/o14" village-cold-shaders 1 --out "$W/out14"
ck "village warm: extras, WARM printed, no mv" $(grep -q -- '--ei interval 1 --ei profile 1 --ei warmup 0 --ei measure 265' $C && has "$W/o14" 'WARM' && ! grep -q 'shader-cache' $C; echo $?)
setup "$ONE" 40000
run "$W/o15" village-cold-shaders 1 --cold --out "$W/out15"
ck "village --cold: COLD printed, cache moved aside and a 700 directory made" $(has "$W/o15" 'COLD' && grep -q 'shader-cache' $C && grep -q 'chmod 700' $C; echo $?)

# 11. usage
sh "$SCRIPT" nonsense 1 >"$W/o11" 2>&1; ck "unknown profile: exit 2" $([ $? -eq 2 ]; echo $?)

# 12. round 153: the commit is the APK's (--commit), never the checkout's; and a checkout whose path
# holds a space: the script's own default verdict tools (stubs beside its copy) run, quoted.
setup "$ONE" 40000
DM_ADB="$W/adb" DM_POLL=0 DM_TIMEOUT=3 DM_ATTR='echo perf: END stub' DM_CHECK='echo perf: CHECK stub same' \
  sh "$SCRIPT" sword-route-audio 1 --out "$W/out16" >"$W/o16" 2>&1; rc=$?
ck "no --commit: commit=unknown in .meta" $([ $rc -eq 0 ] && grep -qx 'commit=unknown' "$W/out16/sword-route-audio-1.meta"; echo $?)
setup "$ONE" 40000
DM_ADB="$W/adb" DM_POLL=0 DM_TIMEOUT=3 DM_ATTR='echo perf: END stub' DM_CHECK='echo perf: CHECK stub same' \
  sh "$SCRIPT" sword-route-audio 1 --commit 148971d --out "$W/out17" >"$W/o17" 2>&1; rc=$?
ck "--commit 148971d: in .meta" $([ $rc -eq 0 ] && grep -qx 'commit=148971d' "$W/out17/sword-route-audio-1.meta"; echo $?)
# (the fake adb here too: a script that took the hash would run against it, never a device)
setup "$ONE" 40000
DM_ADB="$W/adb" DM_POLL=0 DM_TIMEOUT=3 DM_ATTR=true DM_CHECK=true sh "$SCRIPT" sword-route-audio 1 \
  --commit 'x;y' >"$W/o18" 2>&1; ck "--commit not hex: exit 2, nothing run" $([ $? -eq 2 ] && ! grep -q 'am start' "$FAKE/calls.txt"; echo $?)
SP="$W/a checkout with space/tools"
mkdir -p "$SP"
cp "$SCRIPT" "$SP/device-measure.sh"
printf 'import sys\nprint("perf: END space-stub " + sys.argv[1] + " " + str(len(sys.argv) - 1))\n' >"$SP/perf-attribute.py"
printf 'echo "perf: CHECK space-stub $1 $#"\n' >"$SP/perf-check.sh"
setup "$ONE" 40000
DM_ADB="$W/adb" DM_POLL=0 DM_TIMEOUT=3 sh "$SP/device-measure.sh" sword-route-audio 1 --commit abc1234 \
  --out "$W/out space" >"$W/o19" 2>&1; rc=$?
ck "a path with a space: both default tools ran with their 3 and 2 arguments" $([ $rc -eq 0 ] && has "$W/o19" 'perf: END space-stub sword-route-audio 3' && has "$W/o19" 'perf: CHECK space-stub sword-route-audio 2' && [ -s "$W/out space/sword-route-audio-1.log" ]; echo $?)

# 13. round 155: --trace <s>. Our own ftrace instance on the mono clock, its ring in RAM, is started
# before am start with a timer that stops it <s> s later; after the run's end (before the logs) the
# ring is copied out, pulled beside the log and deleted on the device; without a root shell the
# option is refused before anything runs; an interrupted run still removes the instance.
setup "$ONE" 40000
run "$W/o20" sword-route-audio 1 --trace 150 --out "$W/out20"; rc=$?
s1=$(lineno $C 'echo mono >'); a1=$(lineno $C 'am start'); c1=$(lineno $C 'cat /sys/kernel/tracing/instances/oot3d-measure/trace >'); o1=$(lineno $C 'rmdir /sys/kernel/tracing/instances/oot3d-measure'); l1=$(grep -n 'logcat -d' $C | tail -n 1 | cut -d: -f1)
ck "--trace: started (mono clock, both events, a 150 s timer) before am start, copied out and removed after it, before the logs" $([ $rc -eq 0 ] && grep -q 'echo mono > /sys/kernel/tracing/instances/oot3d-measure/trace_clock' $C && grep -q 'sched_wakeup/enable && echo 1' $C && grep -q "sleep 150; echo 0 > /sys/kernel/tracing/instances/oot3d-measure/tracing_on" $C && [ "$s1" -lt "$a1" ] && [ "$a1" -lt "$c1" ] && [ "$c1" -lt "$o1" ] && [ "$o1" -lt "$l1" ]; echo $?)
ck "--trace: pulled to <out>/<tag>.trace and deleted on the device" $(grep -q 'trace of /data/local/tmp/oot3ds/measure-trace/sword-route-audio-1.trace' "$W/out20/sword-route-audio-1.trace" && grep -q 'rm -f /data/local/tmp/oot3ds/measure-trace/sword-route-audio-1.trace' $C; echo $?)
ck "--trace: the global trace is never touched" $(! grep -qE '/sys/kernel/tracing/(tracing_on|trace_clock|events|trace )' $C; echo $?)
setup "$ONE" 40000
echo 2000 >"$FAKE/uid.txt"
run "$W/o21" sword-route-audio 1 --trace 150 --out "$W/out21"; rc=$?
ck "--trace without root: exit 2, nothing run" $([ $rc -eq 2 ] && has "$W/o21" 'needs a root adb shell' && ! grep -qE 'am start|force-stop' $C; echo $?)
setup "$ONE" 40000
run "$W/o22" sword-route-audio 1 --out "$W/out22"
ck "no --trace: no tracing call" $(! grep -q 'tracing' $C && ! grep -q 'id -u' $C; echo $?)
setup "$ONE" 40000
run "$W/o23" sword-route-audio 1 --trace x --out "$W/out23"; rc=$?
ck "--trace without whole seconds: exit 2, nothing run" $([ $rc -eq 2 ] && ! grep -q 'am start' $C; echo $?)
setup "$ONE" 40000
printf 'nothing yet\n' >"$FAKE/logcat.txt"
DM_POLL=1 DM_TIMEOUT=100 DM_ADB="$W/adb" DM_ATTR=true DM_CHECK=true \
  sh "$SCRIPT" sword-route-audio 1 --trace 150 --out "$W/out24" >"$W/o24" 2>&1 &
pid=$!
t=0; while [ $t -lt 50 ] && ! grep -q 'am start' $C 2>/dev/null; do sleep 0.2; t=$((t + 1)); done
kill -TERM $pid; wait $pid; rc=$?
ck "--trace, TERM during the run: exit 130, the instance removed" $([ $rc -eq 130 ] && grep -q 'rmdir /sys/kernel/tracing/instances/oot3d-measure' $C; echo $?)

# 14. round 156: p5-scene1..3. The owner's material (here: synthetic files) comes from DM_SCENES; a
# missing directory is exit 2 with one line; before each run the scene's play.input and a fresh copy
# of its save/ are put into the app's files (md5 compared); the extras carry the scene's input, end
# frame and window; the save name differs per run; nothing is removed on the device but staged files.
SC=$W/scenes
mkdir -p "$SC"
for k in 1 2 3; do
  case $k in 1) e=3100 ;; 2) e=6731 ;; 3) e=6298 ;; esac
  mkdir -p "$SC/p5-scene$k/save/savedata"
  printf '# synthetic\n1 none\n# end at frame %s\n' $e >"$SC/p5-scene$k/play.input"
  printf 'synthetic save %s a\n' $k >"$SC/p5-scene$k/save/savedata/save00.bin"
  printf 'synthetic save %s b\n' $k >"$SC/p5-scene$k/save/savedata/save01.bin"
done
setup "$ONE" 40000
DM_SCENES="$SC" run "$W/o30" p5-scene1 2 --out "$W/out30"; rc=$?
ck "p5-scene1: 2 of 2 ok" $([ $rc -eq 0 ] && tail -n 1 "$W/o30" | grep -q '^MEASURE-RUN: 2 of 2 p5-scene1 '; echo $?)
ck "p5-scene1: the extras: its input, end frame 3100 and window" $(grep -q 'am start .*--es input p5-scene1.input --ei frames 3100 --ei interval 1 --ei profile 1 --ei warmup 13 --ei measure 38 --es save m' $C; echo $?)
ck "p5-scene1: input copied into files/ by name, mode 600, then the save directory made 700" $(grep -q 'files/p5-scene1.input.part' $C && grep -q 'chmod 600 files/p5-scene1.input' $C && grep -q 'mkdir -m 700 files/m[0-9]* && mkdir -m 700 files/m[0-9]*/savedata' $C; echo $?)
ck "p5-scene1: both save files copied into the save directory (md5 equal, else the run is retried and fails)" $([ "$(grep -o 'cp /data/local/tmp/oot3ds/scene-stage/m[0-9]*\.[12] files/m[0-9]*/savedata/save0[01].bin' $C | wc -l)" -eq 4 ]; echo $?)
ck "p5-scene1: pushed before am start, once per run" $([ "$(grep -c '^push .*play.input' $C)" -eq 2 ] && [ "$(lineno $C 'push .*play.input')" -lt "$(lineno $C 'am start')" ]; echo $?)
ck "p5-scene1: two runs, two different save names" $([ "$(grep -o 'es save m[0-9]*' $C | sort -u | wc -l)" -eq 2 ]; echo $?)
ck "p5-scene1: the staged files are removed, nothing else (no rm -r, no pm clear)" $(grep -q 'rm -f /data/local/tmp/oot3ds/scene-stage/p5-scene1.input' $C && ! grep -qE 'rm -[a-z]*r|pm clear|uninstall' $C; echo $?)
ck "p5-scene1: the owner's bytes never reach the output" $(! grep -q 'synthetic save' "$W/o30"; echo $?)
setup "$ONE" 40000
DM_SCENES="$SC" run "$W/o31" p5-scene2 1 --out "$W/out31"
ck "p5-scene2: extras" $(grep -q -- '--es input p5-scene2.input --ei frames 6731 --ei interval 1 --ei profile 1 --ei warmup 11 --ei measure 101' $C; echo $?)
setup "$ONE" 40000
DM_SCENES="$SC" run "$W/o32" p5-scene3 1 --out "$W/out32"
ck "p5-scene3: extras" $(grep -q -- '--es input p5-scene3.input --ei frames 6298 --ei interval 1 --ei profile 1 --ei warmup 25 --ei measure 79' $C; echo $?)
setup "$ONE" 40000
DM_SCENES="$W/nowhere" run "$W/o33" p5-scene1 1 --out "$W/out33"; rc=$?
ck "missing scene directory: exit 2, one line naming it, nothing run" $([ $rc -eq 2 ] && [ "$(wc -l <"$W/o33")" -eq 1 ] && has "$W/o33" 'p5-scene1 needs .*nowhere/p5-scene1/play.input' && ! grep -q 'am start' $C; echo $?)
cp -R "$SC" "$W/scenes2"; sed -i 's/end at frame 3100/end at frame 3000/' "$W/scenes2/p5-scene1/play.input"
setup "$ONE" 40000
DM_SCENES="$W/scenes2" run "$W/o34" p5-scene1 1 --out "$W/out34"; rc=$?
ck "another recording's end frame: exit 2, nothing run" $([ $rc -eq 2 ] && has "$W/o34" "ends at frame '3000'" && ! grep -q 'am start' $C; echo $?)
setup "$ONE" 40000
touch "$FAKE/no-cp"
DM_SCENES="$SC" run "$W/o35" p5-scene1 1 --out "$W/out35"; rc=$?
ck "a copy that did not arrive (md5 differs): the run is retried, then failed, no am start" $([ $rc -eq 1 ] && has "$W/o35" 'md5' && ! grep -q 'am start' $C; echo $?)
setup "$ONE" 40000
run "$W/o36" sword-route-audio 1 --out "$W/out36"
ck "other profiles push nothing" $(! grep -q '^push ' $C && ! grep -q scene-stage $C; echo $?)
# 14b. round 236 (ROADMAP item 151): ganon-fight-replay is such a scene, its input put into the app as
# ganon-play.input (the name the profile's extras read), a fresh save directory per run.
mkdir -p "$SC/ganon-fight-replay/save/savedata"
printf '# synthetic\n1 none\n# end at frame 147057\n' >"$SC/ganon-fight-replay/play.input"
printf 'synthetic save g\n' >"$SC/ganon-fight-replay/save/savedata/save00.bin"
setup "$ONE" 40000
DM_SCENES="$SC" run "$W/o37" ganon-fight-replay 2 --out "$W/out37"; rc=$?
ck "ganon-fight-replay: 2 of 2 ok, extras of the profile" $([ $rc -eq 0 ] && grep -q -- 'am start .*--es input ganon-play.input --ei frames 40000 --ei profile 1 --ei warmup 0 --ei measure 680 --es save m' $C; echo $?)
ck "ganon-fight-replay: input copied as files/ganon-play.input, two save names, one save file each" $(grep -q 'chmod 600 files/ganon-play.input' $C && [ "$(grep -o 'es save m[0-9]*' $C | sort -u | wc -l)" -eq 2 ] && [ "$(grep -o 'files/m[0-9]*/savedata/save00.bin' $C | sort -u | wc -l)" -eq 2 ]; echo $?)

# 15. round 163 (ROADMAP item 118): --ab. The plan (--plan, no device touched) is the order of the calls:
# install, one discarded run, then A B B A (2 runs a side), A B B A A B B A with --runs 4; the extras
# of a side are appended after the profile's and --extra's. A run then prints the side-by-side table.
setup "$ONE" 40000
sh "$SCRIPT" sword-route-audio 2 --apk x.apk --ab '--ei place 0' '--ei place 3' --extra '--ei k 1' --plan >"$W/o40" 2>&1; rc=$?
ck "--ab --plan: exit 0, nothing run on the device" $([ $rc -eq 0 ] && [ ! -s "$C" ]; echo $?)
ck "--ab --plan: install, then the discarded run, then A1 B1 B2 A2, nothing else" $([ "$(sed 's/ extras:.*//' "$W/o40" | tr '\n' ,)" = "PLAN: install x.apk,PLAN: discard sword-route-audio-discard (extras A),PLAN: run sword-route-audio-A-1,PLAN: run sword-route-audio-B-1,PLAN: run sword-route-audio-B-2,PLAN: run sword-route-audio-A-2," ]; echo $?)
ck "--ab --plan: A's extras on the A runs, B's on the B runs, after --extra" $(grep -q 'A-1 extras: .*--ei k 1 --ei place 0$' "$W/o40" && grep -q 'B-2 extras: .*--ei k 1 --ei place 3$' "$W/o40" && ! grep -q 'A-.*place 3' "$W/o40"; echo $?)
sh "$SCRIPT" sword-route-audio 1 --ab 'a' 'b' --runs 4 --plan >"$W/o41" 2>&1
ck "--ab --runs 4: the order A B B A A B B A, no install, no discard" $([ "$(sed -n 's/^PLAN: run sword-route-audio-\([AB]\)-\([0-9]\) .*/\1\2/p' "$W/o41" | tr '\n' ,)" = "A1,B1,B2,A2,A3,B3,B4,A4," ] && ! grep -qE 'install|discard' "$W/o41"; echo $?)
sh "$SCRIPT" sword-route-audio 3 --plan >"$W/o42" 2>&1
ck "no --ab: runs 1 2 3, unchanged" $([ "$(sed -n 's/^PLAN: run sword-route-audio-\([0-9]\) .*/\1/p' "$W/o42" | tr '\n' ,)" = "1,2,3," ]; echo $?)
sh "$SCRIPT" sword-route-audio 2 --ab 'a' >"$W/o43" 2>&1; ck "--ab with one extras string: exit 2" $([ $? -eq 2 ]; echo $?)
sh "$SCRIPT" sword-route-audio 2 --runs 3 --plan >"$W/o44" 2>&1; ck "--runs without --ab: exit 2" $([ $? -eq 2 ]; echo $?)
cat >"$W/attr.sh" <<'EOS'
#!/bin/sh
# stub of perf-attribute.py: A's log has 98.4 / 98.5 % on time, B's 98.8 / 98.9 %
case $2 in
  *-A-*) t=98.40; b=98.50; l=3 ;;
  *) t=98.80; b=98.90; l=0 ;;
esac
echo "attribute: top on time $t % (2900 of 2966; late 33, by 2+ $l, early 10; load pauses 22 left out)"
echo "attribute: bottom on time $b % (2930 of 2966; late 27, by 2+ $l, early 9; load pauses 22 left out)"
echo "attribute: silence 0.036 % whole run (1753 of 4849341 output frames; for the record), counted (D35, seconds without a load pause) 0.012 % (3), underruns 7, seconds with underruns outside load pauses 0"
case $2 in *-A-*) echo "perf: LOAD $1 guest 9.5 app 17.6" ;; *) echo "perf: LOAD $1 guest 9.1 app 17.2" ;; esac
echo "perf: END $1"
EOS
setup "$ONE" 40000
DM_ADB="$W/adb" DM_POLL=0 DM_TIMEOUT=3 DM_ATTR="sh $W/attr.sh" DM_CHECK='echo perf: CHECK stub same' \
  sh "$SCRIPT" sword-route-audio 2 --apk "$W/x.apk" --ab '--ei place 0' '--ei place 3' --out "$W/out45" >"$W/o45" 2>&1; rc=$?
ck "--ab run: exit 0, MEASURE-RUN counts both sides (4 of 4)" $([ $rc -eq 0 ] && tail -n 1 "$W/o45" | grep -q '^MEASURE-RUN: 4 of 4 sword-route-audio '; echo $?)
ck "--ab run: am start order discard(A) A1 B1 B2 A2 with each side's extras" $([ "$(grep 'am start' $C | grep -o 'place [03]' | tr '\n' ,)" = "place 0,place 0,place 3,place 3,place 0," ]; echo $?)
ck "--ab run: one install, before the first am start" $([ "$(grep -c '^install' $C)" -eq 1 ] && [ "$(lineno $C '^install')" -lt "$(lineno $C 'am start')" ]; echo $?)
ck "--ab run: the summary is at most 10 lines, before the MEASURE-RUN line, both sides side by side" $([ "$(sed -n '/^AB /,/^MEASURE-RUN/p' "$W/o45" | grep -vc '^MEASURE-RUN')" -le 10 ] && grep -q '^on time % top  *| 98.40 98.40  *| 98.80 98.80$' "$W/o45" && grep -q '^LOAD guest ms  *| 9.5 9.5  *| 9.1 9.1$' "$W/o45" && grep -q '^late 2+ top/bottom  *| 3/3 3/3  *| 0/0 0/0$' "$W/o45" && grep -q '^silence % (counted)  *| 0.012 0.012  *| 0.012 0.012$' "$W/o45" && grep -q '^runs ok  *| 2 of 2  *| 2 of 2$' "$W/o45"; echo $?)
ck "--ab run: per-run logs under the side's tag" $([ -e "$W/out45/sword-route-audio-A-2.attr" ] && [ -e "$W/out45/sword-route-audio-B-1.log" ] && [ -e "$W/out45/sword-route-audio-discard.log" ]; echo $?)

# 16. round 268 (ROADMAP item 157): the benign `FAILED in` line of the shader pair is not a failed run; a
# real `FAIL ...` line still is; DM_ATTR / DM_CHECK naming an executable whose path has a space run.
setup "$ONE" 40000
printf 'shader pair linked off the render thread: file 0123abcd.bin FAILED in 3.2 ms\nEND ok\n' >"$FAKE/logcat.txt"
run "$W/o16" sword-route-audio 1 --out "$W/out16"; rc=$?
ck "FAILED in + END ok: the run is ok" $([ $rc -eq 0 ] && has "$W/out16/sword-route-audio-1.meta" 'state=ok'; echo $?)
setup "$ONE" 40000
printf 'shader pair linked off the render thread: file 0123abcd.bin FAILED in 3.2 ms\nFAIL EGL: no window surface\n' >"$FAKE/logcat.txt"
run "$W/o16b" sword-route-audio 1 --out "$W/out16b"; rc=$?
ck "FAILED in + a real FAIL line: the run is fail" $([ $rc -eq 1 ] && has "$W/out16b/sword-route-audio-1.meta" 'state=fail'; echo $?)
setup "$ONE" 40000
mkdir -p "$W/with space"
printf '#!/bin/sh\necho "perf: END spaced attr"\n' >"$W/with space/attr.sh"
printf '#!/bin/sh\necho "perf: CHECK spaced check same"\n' >"$W/with space/check.sh"
chmod +x "$W/with space/attr.sh" "$W/with space/check.sh"
DM_ADB="$W/adb" DM_POLL=0 DM_TIMEOUT=3 DM_ATTR="$W/with space/attr.sh" DM_CHECK="$W/with space/check.sh" \
  sh "$SCRIPT" sword-route-audio 1 --out "$W/out16c" --commit abc1234 >"$W/o16c" 2>&1
ck "DM_ATTR / DM_CHECK with a space in the path run" $(has "$W/o16c" 'perf: END spaced attr' && has "$W/o16c" 'perf: CHECK spaced check same'; echo $?)

if [ $bad -eq 0 ]; then echo "DEVICE MEASURE CHECK: PASS $n cases"; else echo "DEVICE MEASURE CHECK: FAIL $bad of $n"; exit 1; fi
