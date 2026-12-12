#!/bin/sh
# tools/linux-measure.sh without a device: its arguments and refusals, and the steps of a run as
# --dry-run prints them (PLAN: lines; nothing is copied or started). A fake kit and a fake scene
# under <scratch>. Usage: sh tests/tools/linux-measure-check.sh <scratch>; prints
# "LINUX MEASURE CHECK: PASS <n> cases" last.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
S=${1:?usage: linux-measure-check.sh <scratch>}
mkdir -p "$S/kit" "$S/scenes/p5-scene1/save" "$S/scenes/p5-scene3/save" "$S/out"
for f in okarina-linux libguest.so code.elf; do echo fake >"$S/kit/$f"; done
echo "# end at frame 3100" >"$S/scenes/p5-scene1/play.input"
echo "# end at frame 6298" >"$S/scenes/p5-scene3/play.input"
echo fake >"$S/scenes/p5-scene1/save/system.dat"
# ssh and scp are stand-ins that only note their call and fail: nothing here reaches a device, also
# when a regression would start a real run.
mkdir -p "$S/bin"
for t in ssh scp; do printf '#!/bin/sh\necho "%s $*" >>"%s/calls"\nexit 1\n' "$t" "$S" >"$S/bin/$t"; chmod +x "$S/bin/$t"; done
: >"$S/calls"
n=0; fail=0
lm() { PATH="$S/bin:$PATH" DM_SCENES="$S/scenes" LM_KIT="$S/kit" sh "$here/tools/linux-measure.sh" "$@"; }
# expect <rc> <text in the output> <what> -- <args>
expect() {
  want=$1; text=$2; what=$3; shift 4
  out=$(lm "$@" 2>&1); rc=$?
  n=$((n + 1))
  if [ "$rc" -ne "$want" ] || ! printf '%s\n' "$out" | grep -qF -- "$text"; then
    echo "FAIL $what (exit $rc, want $want; '$text' not in:)"; printf '%s\n' "$out" | sed 's/^/      /' | tail -n 5
    fail=1
  fi
}
R=/roms/oot.cci:3135488:470877168
expect 2 "Usage: sh tools/linux-measure.sh <profile>" "no profile: the usage" --
expect 2 "unknown profile village" "an unknown profile" -- village --host h --romfs $R
expect 2 "no device: --host or LM_HOST" "no host" -- p5-scene1 --romfs $R
expect 2 "must be FILE:OFFSET:SIZE with an absolute FILE" "a relative RomFS" -- p5-scene1 --host h --romfs oot.cci:1:2
expect 2 "must be FILE:OFFSET:SIZE" "no RomFS" -- p5-scene1 --host h
expect 2 "--dir must be an absolute path" "a relative directory" -- p5-scene1 --host h --romfs $R --dir okarina
expect 2 "--port 22x is not a number" "a port that is no number" -- p5-scene1 --host h --romfs $R --port 22x
expect 2 "--key needs a value" "an option without its value" -- p5-scene1 --host h --romfs $R --key
expect 2 "unknown option --adb" "an unknown option" -- p5-scene1 --host h --romfs $R --adb
expect 2 "the kit $S/empty has no okarina-linux" "a kit without the program" -- p5-scene1 --host h --romfs $R --kit "$S/empty"
expect 2 "p5-scene2 needs $S/scenes/p5-scene2/play.input" "a scene not recorded" -- p5-scene2 --host h --romfs $R
# The dry run: the steps in order, with the defaults (root, port 22, /data/okarina/run, governor performance).
expect 0 "PLAN: ssh -o BatchMode=yes -p 22 root@rgds mkdir -p /data/okarina/run/files /data/okarina/run/libs /data/okarina/mesa-cache" \
  "the dry run's first step with the defaults" -- p5-scene1 --host rgds --romfs $R --dry-run
out=$(lm p5-scene1 --host rgds --romfs $R --dry-run --out "$S/out" 2>&1)
n=$((n + 1))
steps=$(printf '%s\n' "$out" | grep -c '^PLAN: ')
order=$(printf '%s\n' "$out" | sed -n 's/^PLAN: \([a-z0-9]*\) .*/\1/p' | tr '\n' ' ')
if [ "$steps" -ne 17 ] || [ "$order" != "ssh scp scp scp scp scp ssh ssh ssh ssh ssh ssh ssh scp scp python3 python3 " ]; then
  echo "FAIL the dry run's seventeen steps in order (got $steps: $order)"; fail=1
fi
# The device's state (spike S39): read after the governor is set and after the run, before the
# governor goes back, into <out>/<tag>.state-start and -end, only reading sysfs/procfs; then
# tools/linux-state.py prints their difference.
n=$((n + 1))
sstart=$(printf '%s\n' "$out" | grep -n "^PLAN: ssh .*cat \$d/trans_stat.*>$S/out/p5-scene1-1.state-start$" | cut -d: -f1)
send=$(printf '%s\n' "$out" | grep -n "^PLAN: ssh .*cat \$p/stats/time_in_state.*>$S/out/p5-scene1-1.state-end$" | cut -d: -f1)
gset=$(printf '%s\n' "$out" | grep -n 'for f in /sys/class/devfreq/\*gpu\*/governor' | cut -d: -f1)
grun=$(printf '%s\n' "$out" | grep -n 'okarina-linux --files' | cut -d: -f1)
gback=$(printf '%s\n' "$out" | grep -n 'while read f v' | cut -d: -f1)
if [ -z "$sstart" ] || [ -z "$send" ] || [ "$gset" -ge "$sstart" ] || [ "$sstart" -ge "$grun" ] ||
   [ "$grun" -ge "$send" ] || [ "$send" -ge "$gback" ] ||
   ! printf '%s\n' "$out" | grep -qF "PLAN: python3 $here/tools/linux-state.py $S/out/p5-scene1-1.state-start $S/out/p5-scene1-1.state-end"; then
  echo "FAIL the device's state: read after the governor is set and after the run, then summed ($gset $sstart $grun $send $gback)"; fail=1
fi
n=$((n + 1))
if printf '%s\n' "$out" | grep 'state-' | grep -qE '>[^>]*/sys|echo [a-z_0-9]+ >'; then
  echo "FAIL the state command writes to the device"; fail=1
fi
# tools/linux-state.py on two synthetic states: the time by frequency over the run (end less start),
# the governors, the temperatures and banana-ui.
mkst() {  # <file> <uptime> <gpu ms at 800> <cpu 10ms at 1992> <cpu 10ms at 1800> <temp>
  { echo "uptime $2"; echo "gpu performance 800000000"; echo gpu-trans
    echo "     From  :   To"; echo "           : 200000000 800000000   time(ms)"
    echo "  200000000:         0         1      1000"; echo "* 800000000:         1         0      $3"
    echo "Total transition : 2"; echo "cpu schedutil 1992000"; echo cpu-time
    echo "1800000 $5"; echo "1992000 $4"; echo "temp cpu-thermal $6"; echo "banana-ui parked 1 running 0"; } >"$1"
}
mkst "$S/st0" 100.5 5000 100 50 40000
mkst "$S/st1" 220.2 125000 9100 3050 52500
n=$((n + 1))
got=$(python3 "$here/tools/linux-state.py" "$S/st0" "$S/st1" 2>&1)
want="linux-state: uptime 100-220 s; gpu performance 800 MHz at the end, time by MHz 800 100.0 %; cpu schedutil, time by MHz 1992 75.0 % 1800 25.0 %, mean 1944 MHz; temp cpu-thermal 40.0->52.5 C; banana-ui parked 1 running 0"
[ "$got" = "$want" ] || { echo "FAIL linux-state's line (got: $got)"; fail=1; }
n=$((n + 1))
python3 "$here/tools/linux-state.py" "$S/st0" "$S/none" >/dev/null 2>&1; [ $? -eq 2 ] || { echo "FAIL linux-state: a missing file is not exit 2"; fail=1; }
n=$((n + 1))
run=$(printf '%s\n' "$out" | grep '^PLAN: ssh .*okarina-linux')
case "$run" in
  *"MESA_SHADER_CACHE_DIR=/data/okarina/mesa-cache timeout 240 ./okarina-linux --files /data/okarina/run/files --libs /data/okarina/run/libs --image code.elf --romfs $R --save lm-"*" --input p5-scene1.input --frames 3100 --profile 1 --profile-off 1 --warmup 13 --measure 38 2>/data/okarina/run/p5-scene1-1.log"*) ;;
  *) echo "FAIL the run's command line (p5-scene1's frames, warm-up and window; got: $run)"; fail=1 ;;
esac
n=$((n + 1))
if ! printf '%s\n' "$out" | grep -qF "PLAN: scp -o BatchMode=yes -P 22 $S/scenes/p5-scene1/play.input root@rgds:/data/okarina/run/files/p5-scene1.input" ||
   ! printf '%s\n' "$out" | grep -qF "PLAN: scp -o BatchMode=yes -P 22 root@rgds:/data/okarina/run/files/guest.log $S/out/p5-scene1-1.guest.log" ||
   ! printf '%s\n' "$out" | grep -qE "^PLAN: scp -o BatchMode=yes -P 22 -r $S/scenes/p5-scene1/save root@rgds:/data/okarina/run/files/lm-[0-9]{8}-[0-9]{6}$"; then
  echo "FAIL the scene's input and a fresh save copied, guest.log pulled"; fail=1
fi
n=$((n + 1))
# A rm names only D/files/shader-cache (the run's copy) and, with --cold-mesa, D/cache-cold-<stamp>.
if printf '%s\n' "$out" | grep -oE 'rm -r [^ ;]*' | grep -qvxF 'rm -r /data/okarina/run/files/shader-cache'; then
  echo "FAIL the dry run deletes more than the run's own shader-cache copy"; fail=1; fi
if [ -d "$S/out" ] && [ -n "$(ls -A "$S/out")" ]; then echo "FAIL the dry run wrote into --out"; fail=1; fi
# The GPU governor: set before the run, the old values kept on the device and put back after it,
# as three steps in that order; the default is performance, --gpu-governor and LM_GPU_GOVERNOR change it,
# a name with a shell character is refused; nothing under /root, /run/banana or dropbear is named.
n=$((n + 1))
gset=$(printf '%s\n' "$out" | grep -n 'for f in /sys/class/devfreq/\*gpu\*/governor' | cut -d: -f1)
grun=$(printf '%s\n' "$out" | grep -n 'okarina-linux --files' | cut -d: -f1)
gback=$(printf '%s\n' "$out" | grep -n 'while read f v; do echo \$v >\$f; done </data/okarina/run/gpu-governor.old' | cut -d: -f1)
if [ -z "$gset" ] || [ -z "$grun" ] || [ -z "$gback" ] || [ "$gset" -ge "$grun" ] || [ "$grun" -ge "$gback" ] ||
   ! printf '%s\n' "$out" | grep -qF 'echo performance >$f; done' ||
   ! printf '%s\n' "$out" | grep -qF 'echo "$f $(cat $f)" >>/data/okarina/run/gpu-governor.old'; then
  echo "FAIL the governor: set (performance, old value kept), run, put back, in that order ($gset $grun $gback)"; fail=1
fi
if printf '%s\n' "$out" | grep -qE '/root|/run/banana|dropbear'; then echo "FAIL a step names /root, /run/banana or dropbear"; fail=1; fi
out2=$(lm p5-scene1 --host rgds --romfs $R --dry-run --gpu-governor powersave 2>&1)
n=$((n + 1))
printf '%s\n' "$out2" | grep -qF 'echo powersave >$f; done' || { echo "FAIL --gpu-governor powersave is not written"; fail=1; }
out2=$(LM_GPU_GOVERNOR=simple_ondemand lm p5-scene1 --host rgds --romfs $R --dry-run 2>&1)
n=$((n + 1))
printf '%s\n' "$out2" | grep -qF 'echo simple_ondemand >$f; done' || { echo "FAIL LM_GPU_GOVERNOR is not written"; fail=1; }
expect 2 "is not a governor name" "a governor name with a shell character" -- p5-scene1 --host h --romfs $R --gpu-governor 'x;reboot'
# --app-args (and LM_APP_ARGS): more okarina-linux options at the run's end, an A/B lever; a shell
# character refused.
expect 0 "--measure 38 --audio-hw 24 --audio-buffer 80 2>/data/okarina/run/p5-scene1-1.log" \
  "--app-args appended to the run" -- p5-scene1 --host h --romfs $R --dry-run --app-args "--audio-hw 24 --audio-buffer 80"
out2=$(LM_APP_ARGS="--audio 0" lm p5-scene1 --host rgds --romfs $R --dry-run 2>&1)
n=$((n + 1))
printf '%s\n' "$out2" | grep -qF -- "--measure 38 --audio 0 2>" || { echo "FAIL LM_APP_ARGS is not appended"; fail=1; }
expect 2 "has a character other than letters" "app args with a shell character" -- p5-scene1 --host h --romfs $R --app-args '--audio 0;reboot'
# The Mesa cache (spike S44): shared across run dirs by default, named in a "mesa cache:" line;
# --cold-mesa gives the run an empty cache of its own, --mesa-cache / LM_MESA_CACHE move the shared one.
out2=$(lm p5-scene1 --host rgds --romfs $R --dry-run --dir /data/okarina/rx 2>&1)
n=$((n + 1))
printf '%s\n' "$out2" | grep -qxF "linux-measure: mesa cache: shared /data/okarina/mesa-cache" &&
  printf '%s\n' "$out2" | grep -qF "MESA_SHADER_CACHE_DIR=/data/okarina/mesa-cache timeout" ||
  { echo "FAIL a new run dir does not share the Mesa cache"; fail=1; }
out2=$(lm p5-scene1 --host rgds --romfs $R --dry-run --dir /data/okarina/rx --cold-mesa 2>&1)
n=$((n + 1))
printf '%s\n' "$out2" | grep -qE "^linux-measure: mesa cache: cold /data/okarina/rx/cache-cold-[0-9]{8}-[0-9]{6}$" &&
  printf '%s\n' "$out2" | grep -qE "mkdir -p /data/okarina/rx/files /data/okarina/rx/libs /data/okarina/rx/cache-cold-" &&
  printf '%s\n' "$out2" | grep -qE "MESA_SHADER_CACHE_DIR=/data/okarina/rx/cache-cold-[0-9-]+ timeout" &&
  ! printf '%s\n' "$out2" | grep -qF "okarina/mesa-cache" ||
  { echo "FAIL --cold-mesa does not give the run its own empty cache"; fail=1; }
out2=$(LM_MESA_CACHE=/data/mc lm p5-scene1 --host rgds --romfs $R --dry-run 2>&1)
n=$((n + 1))
printf '%s\n' "$out2" | grep -qF "MESA_SHADER_CACHE_DIR=/data/mc timeout" || { echo "FAIL LM_MESA_CACHE is not used"; fail=1; }
expect 2 "--mesa-cache must be an absolute path" "a relative Mesa cache" -- p5-scene1 --host h --romfs $R --mesa-cache mc
expect 2 "take only letters, digits" "a Mesa cache with a shell character" -- p5-scene1 --host h --romfs $R --mesa-cache '/x;reboot'
# The app's shader cache (round 316): shared across run dirs, copied into D/files/shader-cache before
# the run (the app refuses a symlink there) and back after it, in that order around the run;
# --cold-shaders: an empty cache of its own, nothing copied in or back; --cold-mesa's dir is removed.
out2=$(lm p5-scene1 --host rgds --romfs $R --dry-run --dir /data/okarina/rx 2>&1)
n=$((n + 1))
a=$(printf '%s\n' "$out2" | grep -n 'cp -R /data/okarina/app-shader-cache/. /data/okarina/rx/files/shader-cache/' | cut -d: -f1)
r=$(printf '%s\n' "$out2" | grep -n 'okarina-linux --files' | cut -d: -f1)
b=$(printf '%s\n' "$out2" | grep -n 'cp -R /data/okarina/rx/files/shader-cache/. /data/okarina/app-shader-cache/' | cut -d: -f1)
if ! printf '%s\n' "$out2" | grep -qxF "linux-measure: app shader cache: shared /data/okarina/app-shader-cache" ||
   [ -z "$a" ] || [ -z "$b" ] || [ "$a" -ge "$r" ] || [ "$r" -ge "$b" ] ||
   ! printf '%s\n' "$out2" | grep -qF -- "rm -r /data/okarina/rx/files/shader-cache; }"; then
  echo "FAIL the app shader cache is not shared (copy in, run, copy back, remove: $a $r $b)"; fail=1
fi
out2=$(lm p5-scene1 --host rgds --romfs $R --dry-run --dir /data/okarina/rx --cold-shaders 2>&1)
n=$((n + 1))
if ! printf '%s\n' "$out2" | grep -qxF "linux-measure: app shader cache: cold (empty D/files/shader-cache, shared /data/okarina/app-shader-cache left alone)" ||
   printf '%s\n' "$out2" | grep -qE 'cp -R|mkdir /data/okarina/rx/files/shader-cache' ||
   ! printf '%s\n' "$out2" | grep -qF "rm -r /data/okarina/rx/files/shader-cache; }"; then
  echo "FAIL --cold-shaders copies the shared cache in or back, or leaves the run's own"; fail=1
fi
out2=$(lm p5-scene1 --host rgds --romfs $R --dry-run --dir /data/okarina/rx --cold-mesa 2>&1)
n=$((n + 1))
printf '%s\n' "$out2" | grep -qE "\[ ! -d /data/okarina/rx/cache-cold-[0-9-]+ \] \|\| rm -r /data/okarina/rx/cache-cold-[0-9-]+; true" ||
  { echo "FAIL --cold-mesa's own cache dir is not removed after the run"; fail=1; }
out2=$(LM_APP_CACHE=/data/ac lm p5-scene1 --host rgds --romfs $R --dry-run 2>&1)
n=$((n + 1))
printf '%s\n' "$out2" | grep -qF "cp -R /data/ac/. /data/okarina/run/files/shader-cache/" || { echo "FAIL LM_APP_CACHE is not used"; fail=1; }
expect 2 "--app-cache must be an absolute path" "a relative app cache" -- p5-scene1 --host h --romfs $R --app-cache ac
expect 2 "take only letters, digits" "an app cache with a shell character" -- p5-scene1 --host h --romfs $R --app-cache '/x;reboot'
# The options and the environment: user, key, port, directory; LM_HOST and LM_ROMFS.
out=$(LM_HOST=10.0.0.5 LM_ROMFS=$R LM_USER=ben LM_KEY=/k/id LM_PORT=2222 LM_DIR=/data/ok lm p5-scene3 --dry-run 2>&1)
n=$((n + 1))
if ! printf '%s\n' "$out" | grep -qF "PLAN: ssh -o BatchMode=yes -p 2222 -i /k/id ben@10.0.0.5 mkdir -p /data/ok/files /data/ok/libs" ||
   ! printf '%s\n' "$out" | grep -qF "PLAN: scp -o BatchMode=yes -P 2222 -i /k/id $S/kit/okarina-linux ben@10.0.0.5:/data/ok/okarina-linux" ||
   ! printf '%s\n' "$out" | grep -qF -- "--frames 6298 --profile 1 --profile-off 1 --warmup 25 --measure 79"; then
  echo "FAIL the environment's user, key, port, directory and p5-scene3's numbers"; printf '%s\n' "$out" | head -3; fail=1
fi
n=$((n + 1))
if [ -s "$S/calls" ]; then echo "FAIL ssh or scp called by a refusal or a dry run:"; sed 's/^/      /' "$S/calls" | head -3; fail=1; fi
[ "$fail" -eq 0 ] || { echo "LINUX MEASURE CHECK: FAIL"; exit 1; }
echo "LINUX MEASURE CHECK: PASS $n cases"
