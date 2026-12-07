#!/bin/sh
# Round 160 (ROADMAP item 116, slice 1; D37): where the guest process's CPU time goes on the RG DS,
# by function. One run of tools/device-measure.sh with simpleperf attached to the guest process
# (libguest.so, not the app's render thread) for exactly the measured window.
#
# Usage: sh tools/device-profile.sh <profile> [--call-graph fp|dwarf[,<bytes>]] [device-measure options]
#   <profile>  a device-measure.sh profile with `--ei profile 1` (the app's `LATE: window origin` line
#              opens the window; all P5 profiles have it)
#   --call-graph  (item 116, slice 2) simpleperf records call chains (its own --call-graph: fp, or
#              dwarf with the bytes of user stack copied a sample, unwound by simpleperf on the
#              device); the watcher also copies the running guest (/proc/<pid>/exe) so that its
#              function symbols can be read (device-profile.py gsyms), and the summary then splits
#              the samples by part: game code, our runtime by source file, libc by its caller, and
#              each kernel sample by the user function that entered the kernel (device-profile.py).
#              The wait for the watcher after the run is then DP_SETTLE or 300 s (simpleperf's own
#              post-processing of the chains)
#   --target guest|app  (round 166, item 107) guest (default): the guest process, as above. app: the app's
#              render thread alone, `simpleperf record -t <tid> -f 1000` (and stat -t) for the window; the
#              tid is the app's `guest started: ... render tid <n>` log line (written by the render thread
#              itself, app/jni/app.cpp). The samples' symbols come from the app's unstripped library
#              (app/build.sh writes liboot3d.unstripped.so beside the APK: --apk <that apk>, or
#              DP_APP_SO), by source file. The summary (device-profile.py summary_app) splits the samples
#              by leaf part - ours (runtime/pica ... by source file and function), the GL driver, libc,
#              kernel, other - and, with --call-graph, gives the driver's, libc's and the kernel's time
#              to the function of ours that called it and each kernel sample to the user function that
#              entered it; ms a frame and us a draw from the app's MEASURE lines. Last line:
#              `profile: <scene> app ours <pct> driver <pct> libc <pct> kernel <pct> other <pct> samples <n>`
#   --events <e1,e2,...>  (round 252, item 151; --target app only) simpleperf records these events
#              (`record -e <list> -f 1000`, each event sampled 1000 times a second) instead of cpu-cycles
#              alone; the list must hold cpu-cycles and instructions (e.g. cpu-cycles,instructions,
#              raw-l1d-cache-refill,raw-l2d-cache-refill; names from `simpleperf list` on the device).
#              The samples get their event and period (extract --events) and the summary adds each
#              event's count by part, the part's IPC and the other events per 1000 instructions
#              (device-profile.py events_by_part); its time split keeps the cpu-cycles samples only
#   options    passed to device-measure.sh as they are (--apk, --commit, --extra, ...); --out <dir> also
#              names this tool's directory (default build/measure/profile-<profile>-<date>)
#
# How (round 157 attached simpleperf by hand to the render thread, `simpleperf record -t <tid> -f 1000`;
# this is the same, scripted, on the guest's pid): a watcher script is pushed to
# /data/local/tmp/oot3ds/profile/ and run as root (the RG DS's userdebug adb shell). It streams
# `logcat -s OOT3D` from its own start time, takes the guest's pid from the measured run's
# `guest started: ... pid <n>` line (with --apk the discarded run's line is skipped), and at that
# run's `LATE: window origin` line starts
#   simpleperf record -p <pid> -f 1000                (cpu-cycles, 1000 samples a second per thread, flat)
#   simpleperf stat -p <pid> -e emulation-faults,context-switches,page-faults,task-clock,cpu-cycles,instructions
#                                                   (cycles and instructions: the clock and IPC of the thread, S33)
# and stops both with SIGINT at the run's `MEASURE interval` line (polled every 0.2 s, so the
# window's ends are within ~0.2 s of the app's). Both follow every thread of the process, also the
# ones it starts later. Then perf.data, stat.txt and watch.txt are pulled to <out>/, the device copies
# removed, code.elf's function symbols exported to <out>/code-syms.txt, the samples extracted with the
# NDK's simpleperf report library (<out>/samples.tsv) and summarised by tools/device-profile.py,
# whose output is printed and kept as <out>/profile.txt.
#
# The last line on stdout is the summary's `profile: <scene> game <pct> hle <pct> kernel <pct> other
# <pct> samples <n>`, or `profile: ERROR <what>` (exit 1) when anything is missing - never a partial
# summary. Exit 2: usage.
#
# Environment (the tests' own; defaults for the device): DM_ADB (adb), DP_MEASURE (the measure command,
# one path; default device-measure.sh beside this script), DP_EXTRACT (the extraction command,
# one path, called with <perf.data> <samples.tsv>; default device-profile.py extract), DP_ELF (code.elf,
# default build/import/code.elf of this checkout), DP_POLL (host seconds between checks, 2),
# DP_SETTLE (seconds to wait for the watcher after the measure run, 30).
# ASSUMPTION: the app logs `guest started: ... pid <n>`, `LATE: window origin` and `MEASURE interval`
# once each per run with --ei profile 1 (app/jni/app.cpp); flips if a run logs one of them twice.
ADB=${DM_ADB:-/home/ben/Tools/android-sdk/platform-tools/adb}
here=$(cd "$(dirname "$0")" && pwd)
POLL=${DP_POLL:-2}
SETTLE=${DP_SETTLE:-30}
ELF=${DP_ELF:-$here/../build/import/code.elf}
PD=/data/local/tmp/oot3ds/profile
measure() { if [ -n "${DP_MEASURE:-}" ]; then "$DP_MEASURE" "$@"; else sh "$here/device-measure.sh" "$@"; fi; }
extract() { if [ -n "${DP_EXTRACT:-}" ]; then "$DP_EXTRACT" "$@"; else python3 "$here/device-profile.py" extract "$@"; fi; }
err() { echo "profile: ERROR $*"; exit 1; }

usage() { echo "usage: sh tools/device-profile.sh <profile> [--target guest|app] [--call-graph fp|dwarf[,<bytes>]] [--events <list>] [device-measure options]" >&2; exit 2; }
[ $# -ge 1 ] || usage
PROFILE=$1; shift
case $PROFILE in ''|*[!A-Za-z0-9._-]*) echo "device-profile: bad profile name '$PROFILE'" >&2; exit 2 ;; esac
# --call-graph is this tool's own: taken out here, the rest goes to device-measure.sh as it is
CG=; TARGET=guest; EV=; take=0; n=$#
for a in "$@"; do
  if [ "$take" = 1 ]; then CG=$a; take=0
  elif [ "$take" = 2 ]; then TARGET=$a; take=0
  elif [ "$take" = 3 ]; then EV=$a; take=0
  elif [ "$a" = --call-graph ]; then take=1; CG=-
  elif [ "$a" = --target ]; then take=2
  elif [ "$a" = --events ]; then take=3; EV=-
  else set -- "$@" "$a"; fi
done
shift "$n"
[ "$take" = 0 ] || usage
case $TARGET in guest|app) ;; *) usage ;; esac
if [ -n "$EV" ]; then
  [ "$TARGET" = app ] || usage
  case $EV in ''|-|,*|*,|*,,*|*[!a-z0-9,-]*) usage ;; esac
  case ",$EV," in *,cpu-cycles,*) ;; *) usage ;; esac
  case ",$EV," in *,instructions,*) ;; *) usage ;; esac
fi
case $CG in ''|fp|dwarf) ;; dwarf,|dwarf,*[!0-9]*) usage ;; dwarf,*) ;; *) usage ;; esac
[ -n "$CG" ] && SETTLE=${DP_SETTLE:-300}
OUT=; SKIP=0; prev=; APK=
for a in "$@"; do
  case $prev in --out) OUT=$a ;; --apk) APK=$a ;; esac
  case $a in --apk) SKIP=1 ;; esac
  prev=$a
done
if [ -z "$OUT" ]; then OUT=build/measure/profile-$PROFILE-$(date +%Y%m%d-%H%M%S); set -- "$@" --out "$OUT"; fi
mkdir -p "$OUT" || { echo "device-profile: cannot make $OUT" >&2; exit 2; }
[ "$TARGET" = app ] || [ -f "$ELF" ] || err "no code.elf at $ELF (the game's symbols)"
if [ "$TARGET" = app ]; then
  # ASSUMPTION: app/build.sh leaves the app's library with its line tables beside the APK
  # (liboot3d.unstripped.so); the APK's own copy has none; flips if app/build.sh stops writing it.
  APPSO=${DP_APP_SO:-}
  [ -n "$APPSO" ] || { [ -n "$APK" ] && APPSO=$(dirname "$APK")/liboot3d.unstripped.so; }
  [ -n "$APPSO" ] || err "--target app needs the app's unstripped library: --apk <build>/oot3d.apk (liboot3d.unstripped.so beside it) or DP_APP_SO"
  [ -f "$APPSO" ] || err "no unstripped app library at $APPSO"
fi
[ -x "$ADB" ] || err "no adb at $ADB"
# the device: as device-measure.sh finds it (ANDROID_SERIAL, else the one rk3568_u); exported so
# that device-measure.sh uses the same one
devs=$("$ADB" devices -l 2>/dev/null | awk 'NR>1 && $2=="device"')
if [ -n "${ANDROID_SERIAL:-}" ]; then SER=$ANDROID_SERIAL
else
  cand=$(printf '%s\n' "$devs" | grep rk3568_u || true)
  [ "$(printf '%s' "$cand" | grep -c .)" -eq 1 ] || err "not exactly one rk3568_u device attached (set ANDROID_SERIAL)"
  SER=$(printf '%s\n' "$cand" | awk '{print $1}')
fi
printf '%s\n' "$devs" | awk -v s="$SER" '$1==s{f=1} END{exit !f}' || err "device $SER is not attached"
export ANDROID_SERIAL=$SER
A() { "$ADB" -s "$SER" "$@"; }
u=$(A shell id -u 2>/dev/null | tr -d '\r' | head -n 1)
[ "$u" = 0 ] || err "simpleperf on another app's process needs a root adb shell (id -u gave '$u')"

# The watcher, run on the device: watch.sh <skip> <max seconds> [<call graph>]. Writes watch.txt
# (pid, start, stop, the end state), perf.data, stat.txt, record.txt in its directory; with a call
# graph also guest.exe (the guest's binary as it runs).
cat >"$OUT/watch.sh" <<'EOF'
cd "$(dirname "$0")" || exit 2
SKIP=$1; MAX=$2; CG=${3:-}; TARGET=${4:-guest}; EV=${5:-}
[ "$CG" = - ] && CG=
since=$(date +'%m-%d %H:%M:%S.000')
logcat -v brief -s OOT3D:I -T "$since" >lc.txt 2>/dev/null &
LC=$!; REC=; ST=
note() { echo "$* $(date +%s.%N)" >>watch.txt; }
stop() {
  [ -n "$REC" ] && kill -INT "$REC" "$ST" 2>/dev/null && { wait "$REC"; wait "$ST"; note "stopped $1"; }
  REC=; ST=
  kill "$LC" 2>/dev/null
}
trap 'stop interrupted; note "end interrupted"; exit 1' INT TERM HUP
n() { grep -c -e "$1" ${2:+-e "$2"} lc.txt; }  # -e twice, not \|: toybox's regex has no BRE alternation
pid=; tid=; t=0
while [ "$t" -lt "$((MAX * 5))" ]; do
  sleep 0.2; t=$((t + 1))
  if [ -z "$pid" ] && [ "$(n 'guest started:')" -gt "$SKIP" ]; then
    line=$(grep 'guest started:' lc.txt | sed -n "$((SKIP + 1))p")
    pid=$(printf '%s\n' "$line" | sed 's/.* pid \([0-9][0-9]*\) .*/\1/')
    if [ "$TARGET" = app ]; then
      tid=$(printf '%s\n' "$line" | sed -n 's/.*, render tid \([0-9][0-9]*\).*/\1/p')
      [ -n "$tid" ] || { stop nolog; note "end the app's log has no render tid"; exit 1; }
      note "tid $tid"
    else
      note "pid $pid"
    fi
  fi
  if [ -n "$pid" ] && [ -z "$REC" ] && [ "$(n 'LATE: window origin')" -gt "$SKIP" ]; then
    [ -n "$CG" ] && [ "$TARGET" = guest ] && cp "/proc/$pid/exe" guest.exe 2>/dev/null
    if [ "$TARGET" = app ]; then SEL="-t $tid"; else SEL="-p $pid"; fi
    simpleperf record $SEL ${EV:+-e "$EV"} -f 1000 -o perf.data ${CG:+--call-graph "$CG"} >record.txt 2>&1 &
    REC=$!
    simpleperf stat $SEL -e emulation-faults,context-switches,page-faults,task-clock,cpu-cycles,instructions -o stat.txt >/dev/null 2>&1 &
    ST=$!
    note "started"
  fi
  if [ -n "$REC" ] && [ "$(n 'MEASURE interval')" -gt "$SKIP" ]; then stop window; note "end ok"; exit 0; fi
  if [ "$(n 'END ok' 'FAIL')" -gt "$SKIP" ]; then stop early; note "end the run ended before its window"; exit 1; fi
done
stop timeout; note "end timeout"; exit 1
EOF

A shell "mkdir -p $PD && cd $PD && rm -f watch.sh watch.txt lc.txt perf.data stat.txt record.txt guest.exe" >/dev/null 2>&1 || err "cannot prepare $PD on the device"
A push "$OUT/watch.sh" "$PD/watch.sh" >/dev/null 2>&1 || err "cannot push the watcher"
A shell "sh $PD/watch.sh $SKIP 3600 ${CG:--} $TARGET${EV:+ $EV}" >"$OUT/watch.out" 2>&1 &
WP=$!
cleanup() {
  kill "$WP" 2>/dev/null
  A shell "pkill -f $PD/watch.sh; pkill -INT simpleperf" >/dev/null 2>&1
}
trap 'cleanup; echo "profile: ERROR interrupted"; exit 130' INT TERM

measure "$PROFILE" 1 "$@" | tee "$OUT/measure.txt"
# the watcher stops itself at the window's end; it gets DP_SETTLE seconds more
w=0
while kill -0 "$WP" 2>/dev/null && [ "$w" -lt "$SETTLE" ]; do sleep "$POLL"; w=$((w + POLL)); done
kill -0 "$WP" 2>/dev/null && { cleanup; sleep 1; }
wait "$WP" 2>/dev/null
for f in watch.txt perf.data stat.txt record.txt guest.exe; do
  A pull "$PD/$f" "$OUT/$f" >/dev/null 2>&1 || rm -f "$OUT/$f"
done
A shell "cd $PD && rm -f watch.sh watch.txt lc.txt perf.data stat.txt record.txt guest.exe" >/dev/null 2>&1
grep -q '^end ok' "$OUT/watch.txt" 2>/dev/null || err "the watcher did not see the measured window ($(grep '^end' "$OUT/watch.txt" 2>/dev/null | head -n 1 || echo 'no watch.txt'))"
tail -n 1 "$OUT/measure.txt" | grep -q '^MEASURE-RUN: 1 of 1 ' || err "the measure run did not end ok: $(tail -n 1 "$OUT/measure.txt")"
[ -s "$OUT/perf.data" ] || err "no perf.data pulled"
[ -s "$OUT/stat.txt" ] || err "no stat.txt pulled"
rm -f "$OUT/guest-funcs.txt" "$OUT/app-funcs.txt" "$OUT/app-lib.txt" "$OUT/code-syms.txt"   # the summary reads only what this run made
if [ "$TARGET" = app ]; then
  python3 "$here/device-profile.py" gsyms "$APPSO" "$OUT/app-funcs.txt" || err "cannot export the app library's function symbols"
  printf '%s\n' "$APPSO" >"$OUT/app-lib.txt"   # the summary maps call sites to source lines with it
else
  python3 "$here/device-profile.py" syms "$ELF" "$OUT/code-syms.txt" || err "cannot export code.elf's symbols"
fi
if [ "$TARGET" = guest ] && [ -n "$CG" ]; then
  [ -s "$OUT/guest.exe" ] || err "no guest.exe pulled (the call graph's split needs the guest's symbols)"
  python3 "$here/device-profile.py" gsyms "$OUT/guest.exe" "$OUT/guest-funcs.txt" || err "cannot export the guest's function symbols"
fi
EXARG=; [ "$TARGET" = app ] && EXARG=--addr
EVARG=; [ -n "$EV" ] && EVARG=--events
extract "$OUT/perf.data" "$OUT/samples.tsv" $EXARG $EVARG || err "cannot extract the samples from perf.data"
python3 "$here/device-profile.py" summary "$PROFILE" "$OUT" | tee "$OUT/profile.txt"
tail -n 1 "$OUT/profile.txt" | grep -q '^profile: ERROR' && exit 1
exit 0
