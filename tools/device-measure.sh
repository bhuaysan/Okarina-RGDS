#!/bin/sh
# Round 152 (ROADMAP item 112): one measured device run, done the same way every time.
#
# Usage: sh tools/device-measure.sh <profile> <n> [--apk <apk>] [--commit <hash>] [--out <dir>] [--cold] [--extra '<am extras>'] [--trace <s>]
#   <profile>  one of the docs/perf.md "Profiles" (the mapping to the app's extras is PROFILE_EXTRAS below)
#   <n>        the number of measured runs
#   --apk      adb install -r it first, then one discarded run of the profile (logged as discarded)
#   --commit   the commit the installed APK was built from, written into each run's .meta (round 153:
#              the checkout's HEAD named the wrong build when the APK came from another commit);
#              without it .meta says commit=unknown
#   --out      where the logs go (default build/measure/<profile>-<date>)
#   --cold     village-cold-shaders only: empty files/shader-cache first (default: warm, printed)
#   --extra    more `am start` extras, appended after the profile's (the last one of a name wins)
#   --trace <s>  round 155: also record the scheduler system-wide (needs a root adb shell, as the
#              RG DS's userdebug build gives): an ftrace instance `oot3d-measure` of its own (the
#              global trace, which Android's tracing uses, is not touched) with the events
#              sched_switch and sched_wakeup on trace_clock "mono" (CLOCK_MONOTONIC, the clock of the
#              app's "LATE: window origin" line), from just before `am start` until <s> seconds after
#              it, into the instance's ring buffer in RAM (DM_TRACE_KB per core, default 65536;
#              overwritten when full, so it holds the last stretch before <s> - streaming it out
#              during the run was tried first: 8 MB/s of text, its writer itself a competitor).
#              After the run the ring is copied to /data/local/tmp/oot3ds/measure-trace/<tag>.trace,
#              pulled to <out>/<tag>.trace and deleted on the device; `ps -A -T` 60 s into the run
#              goes to <out>/<tag>.ps (thread names, nice, core).
#
# Per run: force-stop our app and H11's two (never uninstall, never pm clear), wake, dismiss the
# keyguard, keep the screen on (the previous stay_on_while_plugged_in is restored by the EXIT trap,
# also on an error or Ctrl-C), wait until gpu-thermal <= 50.0 C (poll 10 s, give up after 15 min),
# check no libguest.so runs, `am start` the profile with a fresh --es save name, wait for `END ok`
# or `FAIL` in `logcat -s OOT3D` (the profile's length + 120 s), pull logcat and files/guest.log
# to <out>/<profile>-<i>.log and .guest.log, write .meta. Then print the last line of
# tools/perf-attribute.py and the verdict of tools/perf-check.sh. A run that fails for an adb or
# screen reason is tried once more, then marked failed and the next one starts.
# The last line on stdout: MEASURE-RUN: <n ok> of <n> <profile> <out>   (exit 0 when all ok, 1 else,
# 2 when no run could start: usage, no or several devices, install failed).
#
# Environment (the tests' own, defaults for the device): DM_ADB (adb), DM_POLL (poll seconds, 10),
# DM_THERMAL_GIVEUP (seconds, 900), DM_THERMAL_MAX (50.0), DM_TIMEOUT (a run's wait in seconds,
# else the profile's length + 120), DM_ATTR / DM_CHECK (the two verdict commands, split into words:
# the tests' stubs; by default the two tools beside this script, their paths quoted - round 153: a
# checkout path with a space broke the unquoted defaults).
# ASSUMPTION: the app logs `END ok` or `FAIL ...` under the tag OOT3D when a run ends (app Main.java);
# flips if a run hangs to this script's timeout with a finished app.
ADB=${DM_ADB:-/home/ben/Tools/android-sdk/platform-tools/adb}
APP=dev.oot3dnative.app
POLL=${DM_POLL:-10}
GIVEUP=${DM_THERMAL_GIVEUP:-900}
TMAX=${DM_THERMAL_MAX:-50.0}
here=$(cd "$(dirname "$0")" && pwd)
# The two verdict commands: DM_ATTR / DM_CHECK as words, else the tools beside this script.
attr() { if [ -n "${DM_ATTR:-}" ]; then $DM_ATTR "$@"; else python3 "$here/perf-attribute.py" "$@"; fi; }
check() { if [ -n "${DM_CHECK:-}" ]; then $DM_CHECK "$@"; else sh "$here/perf-check.sh" "$@"; fi; }

usage() { echo "usage: sh tools/device-measure.sh <profile> <n> [--apk <apk>] [--commit <hash>] [--out <dir>] [--cold] [--extra '<am extras>'] [--trace <s>]" >&2; exit 2; }
[ $# -ge 2 ] || usage
PROFILE=$1; N=$2; shift 2
APK=; OUT=; EXTRA=; COLD=0; COMMIT=unknown; TRACE=0; TRACE_S=0
while [ $# -gt 0 ]; do
  case $1 in
    --apk) [ $# -ge 2 ] || usage; APK=$2; shift 2 ;;
    --commit) [ $# -ge 2 ] || usage; COMMIT=$2; shift 2 ;;
    --out) [ $# -ge 2 ] || usage; OUT=$2; shift 2 ;;
    --cold) COLD=1; shift ;;
    --trace) [ $# -ge 2 ] || usage; TRACE=1; TRACE_S=$2; shift 2 ;;
    --extra) [ $# -ge 2 ] || usage; EXTRA=$2; shift 2 ;;
    *) usage ;;
  esac
done
case $N in ''|*[!0-9]*) usage ;; esac
case $TRACE_S in ''|*[!0-9]*) echo "device-measure: --trace takes whole seconds" >&2; usage ;; esac
TRACE_KB=${DM_TRACE_KB:-65536}
case $COMMIT in unknown) ;; ''|*[!0-9a-f]*) echo "device-measure: --commit takes a hex commit hash" >&2; usage ;; esac
[ "$N" -ge 1 ] || usage

# Every run starts the real program: the image and the RomFS range (app/push-game.sh; the same range
# as .claude/skills/oot-orchestrate/briefs/common.md). Without them the app runs the test triangle.
GAME="--es image code.elf --es romfs oot3d.cci:0x2fd800:0x1c00c3f0"
# The profiles' extras (docs/perf.md "Profiles") and the run's length in seconds.
case $PROFILE in
  title-10min-audio)    PROFILE_EXTRAS="--ei interval 1 --ei profile 1 --ei frames 40000 --ei warmup 300 --ei measure 300"; LEN=700 ;;
  sword-route-audio)    PROFILE_EXTRAS="--es input sword.input --ei frames 21500 --ei interval 1 --ei profile 1 --ei warmup 0 --ei measure 352"; LEN=380 ;;
  village-cold-shaders) PROFILE_EXTRAS="--es input village.input --ei frames 16200 --ei interval 1 --ei profile 1 --ei warmup 0 --ei measure 265"; LEN=300 ;;
  title-power-wake)     PROFILE_EXTRAS="--ei frames 18000"; LEN=330 ;; # the power-key presses of the profile are not scripted here
  *) echo "device-measure: unknown profile '$PROFILE' (title-10min-audio, sword-route-audio, village-cold-shaders, title-power-wake)" >&2; exit 2 ;;
esac
if [ "$PROFILE" = village-cold-shaders ]; then
  [ "$COLD" -eq 1 ] && echo "device-measure: village-cold-shaders: COLD (files/shader-cache emptied before each run)" || echo "device-measure: village-cold-shaders: WARM (shader cache kept; --cold empties it)"
elif [ "$COLD" -eq 1 ]; then
  echo "device-measure: --cold only applies to village-cold-shaders" >&2; exit 2
fi
WAIT=${DM_TIMEOUT:-$((LEN + 120))}
[ -n "$OUT" ] || OUT=build/measure/$PROFILE-$(date +%Y%m%d-%H%M%S)
mkdir -p "$OUT" || { echo "device-measure: cannot make $OUT" >&2; exit 2; }

[ -x "$ADB" ] || { echo "device-measure: no adb at $ADB" >&2; exit 2; }
# --- the device: ANDROID_SERIAL, else the one RG DS (rk3568_u); several matches are refused ----------
devs=$("$ADB" devices -l 2>/dev/null | awk 'NR>1 && $2=="device"')
if [ -n "${ANDROID_SERIAL:-}" ]; then
  SER=$ANDROID_SERIAL
  printf '%s\n' "$devs" | awk -v s="$SER" '$1==s{f=1} END{exit !f}' || { echo "device-measure: ANDROID_SERIAL=$SER is not an attached device" >&2; exit 2; }
else
  cand=$(printf '%s\n' "$devs" | grep rk3568_u || true)
  cnt=$(printf '%s' "$cand" | grep -c . || true)
  [ "$cnt" -ne 0 ] || { echo "device-measure: no rk3568_u device attached" >&2; exit 2; }
  [ "$cnt" -eq 1 ] || { echo "device-measure: $cnt rk3568_u devices attached; set ANDROID_SERIAL" >&2; exit 2; }
  SER=$(printf '%s\n' "$cand" | awk '{print $1}')
fi
A() { "$ADB" -s "$SER" "$@"; }
if [ "$TRACE" -eq 1 ]; then
  u=$(A shell id -u 2>/dev/null | tr -d '\r' | head -n 1)
  [ "$u" = 0 ] || { echo "device-measure: --trace needs a root adb shell (id -u gave '$u')" >&2; exit 2; }
fi

# --- round 155: the scheduler trace of --trace (an ftrace instance of our own) -----------------------
TI=/sys/kernel/tracing/instances/oot3d-measure
TD=/data/local/tmp/oot3ds/measure-trace
trace_start() { # trace_start <tag>: the ring on, and off again TRACE_S seconds later (on the device)
  A shell "mkdir -p $TD && { [ -d $TI ] || mkdir $TI; } && echo 0 > $TI/tracing_on && echo mono > $TI/trace_clock && echo $TRACE_KB > $TI/buffer_size_kb && echo 1 > $TI/options/overwrite && echo > $TI/trace && echo 1 > $TI/events/sched/sched_switch/enable && echo 1 > $TI/events/sched/sched_wakeup/enable && echo 1 > $TI/tracing_on && { nohup sh -c 'sleep $TRACE_S; echo 0 > $TI/tracing_on' >/dev/null 2>&1 </dev/null & echo \$! > $TD/$1.pid; }" >/dev/null 2>&1
}
trace_off() { # the ring stopped, the timer ended, the instance removed (also from the EXIT trap)
  A shell "[ -d $TI ] || exit 0; echo 0 > $TI/tracing_on; for p in $TD/*.pid; do [ -f \$p ] && kill \$(cat \$p) 2>/dev/null; rm -f \$p; done; echo 0 > $TI/events/sched/sched_switch/enable; echo 0 > $TI/events/sched/sched_wakeup/enable; rmdir $TI" >/dev/null 2>&1
}
trace_stop() { # trace_stop <tag> <base>: stop, copy the ring out, pull, delete on the device
  A shell "echo 0 > $TI/tracing_on; cat $TI/trace > $TD/$1.trace" >/dev/null 2>&1
  trace_off
  A pull "$TD/$1.trace" "$2.trace" >/dev/null 2>&1 || echo "device-measure: the trace of $1 could not be pulled" >&2
  A shell "rm -f $TD/$1.trace $TD/$1.pid" >/dev/null 2>&1
}

# --- the screen: kept on for the runs, the previous setting restored on every way out -------------
PREV=
restore() {
  [ "$TRACE" -eq 1 ] && [ -n "${SER:-}" ] && trace_off
  if [ -n "$PREV" ]; then
    [ "$PREV" = null ] && PREV=0
    A shell settings put global stay_on_while_plugged_in "$PREV" >/dev/null 2>&1
  fi
}
trap restore EXIT
trap 'echo "device-measure: interrupted" >&2; exit 130' INT TERM

gpu_temp() { # prints degrees C, fails when unreadable
  t=$(A shell 'for z in /sys/class/thermal/thermal_zone*; do [ "$(cat $z/type)" = gpu-thermal ] && cat $z/temp; done' 2>/dev/null | tr -d '\r' | head -n 1)
  case $t in ''|*[!0-9.]*) return 1 ;; esac
  echo "$t" | awk '{ if ($1 > 1000) printf "%.1f\n", $1/1000; else printf "%.1f\n", $1 }'
}
thermal_status() { A shell dumpsys thermalservice 2>/dev/null | tr -d '\r' | grep -m1 'Thermal Status' | sed 's/^ *//'; }

# one_run <tag> <i>: 0 ok, 1 the run itself failed (FAIL, timeout), 2 adb or screen failure (retried), 3 too hot
one_run() {
  tag=$1; i=$2
  base=$OUT/$tag
  for p in $APP com.cghs.stresstest com.rockchip.devicetest; do
    A shell am force-stop "$p" >/dev/null 2>&1 || { echo "device-measure: force-stop $p failed" >&2; return 2; }
  done
  A shell input keyevent KEYCODE_WAKEUP >/dev/null 2>&1 || return 2
  A shell wm dismiss-keyguard >/dev/null 2>&1 || return 2
  if [ -z "$PREV" ]; then
    PREV=$(A shell settings get global stay_on_while_plugged_in 2>/dev/null | tr -d '\r' | head -n 1)
    [ -n "$PREV" ] || { echo "device-measure: cannot read stay_on_while_plugged_in" >&2; return 2; }
  fi
  A shell svc power stayon usb >/dev/null 2>&1 || return 2
  # cool to the start temperature
  waited=0
  while :; do
    T0=$(gpu_temp) || { echo "device-measure: gpu-thermal unreadable" >&2; return 2; }
    if awk -v t="$T0" -v m="$TMAX" 'BEGIN{exit !(t <= m)}'; then break; fi
    if [ "$waited" -ge "$GIVEUP" ]; then
      echo "device-measure: ERROR gpu-thermal still $T0 C after ${waited} s (limit $TMAX), giving up on $tag" >&2
      return 3
    fi
    echo "device-measure: gpu-thermal $T0 C > $TMAX, waiting"
    sleep "$POLL"; waited=$((waited + POLL))
  done
  g=$(A shell 'ps -A | grep -c libguest' 2>/dev/null | tr -d '\r' | head -n 1) || return 2
  [ "${g:-x}" = 0 ] || { echo "device-measure: a libguest.so still runs (count '$g')" >&2; return 2; }
  if [ "$PROFILE" = village-cold-shaders ] && [ "$COLD" -eq 1 ]; then
    A shell run-as $APP sh -c 'mv files/shader-cache files/shader-cache.old.$$ 2>/dev/null; mkdir files/shader-cache && chmod 700 files/shader-cache' >/dev/null 2>&1 || return 2
  fi
  A logcat -c >/dev/null 2>&1 || return 2
  save=m$(date +%s)$i
  start=$(date +%s)
  if [ "$TRACE" -eq 1 ]; then trace_start "$tag" || { echo "device-measure: the trace could not start" >&2; return 2; }; fi
  A shell am start -n $APP/.Main $GAME $PROFILE_EXTRAS --es save "$save" $EXTRA >/dev/null 2>&1 || { echo "device-measure: am start failed" >&2; [ "$TRACE" -eq 1 ] && trace_stop "$tag" "$base"; return 2; }
  state=timeout; el=0; psd=0
  while [ "$el" -lt "$WAIT" ]; do
    sleep "$POLL"; el=$((el + POLL))
    if [ "$TRACE" -eq 1 ] && [ "$psd" -eq 0 ] && [ "$el" -ge 60 ]; then
      A shell ps -A -T -o PID,TID,NI,PRI,PSR,CMD,NAME >"$base.ps" 2>/dev/null; psd=1
    fi
    lc=$(A logcat -d -s OOT3D 2>/dev/null) || { echo "device-measure: logcat failed" >&2; return 2; }
    if printf '%s\n' "$lc" | grep -q 'FAIL'; then state=fail; break; fi
    if printf '%s\n' "$lc" | grep -q 'END ok'; then state=ok; break; fi
  done
  [ "$TRACE" -eq 1 ] && trace_stop "$tag" "$base"
  A logcat -d -s OOT3D >"$base.log" 2>/dev/null || return 2
  A shell run-as $APP cat files/guest.log >"$base.guest.log" 2>/dev/null || : >"$base.guest.log"
  # the real program must have loaded: the guest's image line names a size of 1 MiB or more (the
  # test triangle's is 0x278) and no FAIL line
  if [ "$state" = ok ]; then
    sz=$(sed -n 's/^guest: image exec 0x[0-9a-f]*+\(0x[0-9a-f]*\) .*/\1/p' "$base.guest.log" | head -n 1)
    if [ -z "$sz" ] || [ "$((sz))" -lt 1048576 ] || grep -q '^guest: FAIL' "$base.guest.log"; then
      state="failed: not the game"
    fi
  fi
  T1=$(gpu_temp || echo unknown)
  {
    echo "profile=$PROFILE"; echo "tag=$tag"; echo "commit=$COMMIT"; echo "apk=${APK:-none}"
    echo "save=$save"; echo "state=$state"; echo "seconds=$(( $(date +%s) - start ))"
    echo "gpu_thermal_start=$T0"; echo "gpu_thermal_end=$T1"; echo "thermal_status=$(thermal_status)"
  } >"$base.meta"
  [ "$state" = ok ] && return 0
  echo "device-measure: $tag ended '$state'" >&2
  return 1
}

# attempt <tag> <i>: one_run, once more after an adb or screen failure.
attempt() {
  one_run "$1" "$2"; r=$?
  if [ "$r" -eq 2 ]; then
    echo "device-measure: $1 failed for an adb or screen reason, retrying once"
    sleep "$POLL"
    one_run "$1" "$2"; r=$?
  fi
  return $r
}

if [ -n "$APK" ]; then
  A install -r "$APK" || { echo "device-measure: adb install -r failed" >&2; echo "MEASURE-RUN: 0 of $N $PROFILE $OUT"; exit 2; }
  echo "device-measure: $PROFILE discarded run after the install (not counted)"
  attempt "$PROFILE-discard" 0 || echo "device-measure: the discarded run did not end ok (not counted)"
fi

ok=0; i=1
while [ "$i" -le "$N" ]; do
  tag=$PROFILE-$i
  attempt "$tag" "$i"; r=$?
  if [ -s "$OUT/$tag.log" ]; then
    attr "$PROFILE" "$OUT/$tag.log" "$OUT/$tag.guest.log" 2>&1 | tail -n 1
    check "$PROFILE" "$OUT/$tag.log" 2>&1 | tail -n 1
  fi
  if [ "$r" -eq 0 ]; then ok=$((ok + 1)); else echo "device-measure: run $i of $N FAILED ($tag)"; fi
  i=$((i + 1))
done
echo "MEASURE-RUN: $ok of $N $PROFILE $OUT"
[ "$ok" -eq "$N" ]
