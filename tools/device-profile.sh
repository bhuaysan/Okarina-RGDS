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
#   simpleperf stat -p <pid> -e emulation-faults,context-switches,page-faults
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

usage() { echo "usage: sh tools/device-profile.sh <profile> [--call-graph fp|dwarf[,<bytes>]] [device-measure options]" >&2; exit 2; }
[ $# -ge 1 ] || usage
PROFILE=$1; shift
case $PROFILE in ''|*[!A-Za-z0-9._-]*) echo "device-profile: bad profile name '$PROFILE'" >&2; exit 2 ;; esac
# --call-graph is this tool's own: taken out here, the rest goes to device-measure.sh as it is
CG=; take=0; n=$#
for a in "$@"; do
  if [ "$take" = 1 ]; then CG=$a; take=0
  elif [ "$a" = --call-graph ]; then take=1; CG=-
  else set -- "$@" "$a"; fi
done
shift "$n"
[ "$take" = 0 ] || usage
case $CG in ''|fp|dwarf) ;; dwarf,|dwarf,*[!0-9]*) usage ;; dwarf,*) ;; *) usage ;; esac
[ -n "$CG" ] && SETTLE=${DP_SETTLE:-300}
OUT=; SKIP=0; prev=
for a in "$@"; do
  case $prev in --out) OUT=$a ;; esac
  case $a in --apk) SKIP=1 ;; esac
  prev=$a
done
if [ -z "$OUT" ]; then OUT=build/measure/profile-$PROFILE-$(date +%Y%m%d-%H%M%S); set -- "$@" --out "$OUT"; fi
mkdir -p "$OUT" || { echo "device-profile: cannot make $OUT" >&2; exit 2; }
[ -f "$ELF" ] || err "no code.elf at $ELF (the game's symbols)"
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
SKIP=$1; MAX=$2; CG=${3:-}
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
pid=; t=0
while [ "$t" -lt "$((MAX * 5))" ]; do
  sleep 0.2; t=$((t + 1))
  if [ -z "$pid" ] && [ "$(n 'guest started:')" -gt "$SKIP" ]; then
    pid=$(grep 'guest started:' lc.txt | sed -n "$((SKIP + 1))p" | sed 's/.* pid \([0-9][0-9]*\) .*/\1/')
    note "pid $pid"
  fi
  if [ -n "$pid" ] && [ -z "$REC" ] && [ "$(n 'LATE: window origin')" -gt "$SKIP" ]; then
    [ -n "$CG" ] && cp "/proc/$pid/exe" guest.exe 2>/dev/null
    simpleperf record -p "$pid" -f 1000 -o perf.data ${CG:+--call-graph "$CG"} >record.txt 2>&1 &
    REC=$!
    simpleperf stat -p "$pid" -e emulation-faults,context-switches,page-faults,task-clock -o stat.txt >/dev/null 2>&1 &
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
A shell "sh $PD/watch.sh $SKIP 3600${CG:+ $CG}" >"$OUT/watch.out" 2>&1 &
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
python3 "$here/device-profile.py" syms "$ELF" "$OUT/code-syms.txt" || err "cannot export code.elf's symbols"
rm -f "$OUT/guest-funcs.txt"   # the summary splits by part only when this run made it
if [ -n "$CG" ]; then
  [ -s "$OUT/guest.exe" ] || err "no guest.exe pulled (the call graph's split needs the guest's symbols)"
  python3 "$here/device-profile.py" gsyms "$OUT/guest.exe" "$OUT/guest-funcs.txt" || err "cannot export the guest's function symbols"
fi
extract "$OUT/perf.data" "$OUT/samples.tsv" || err "cannot extract the samples from perf.data"
python3 "$here/device-profile.py" summary "$PROFILE" "$OUT" | tee "$OUT/profile.txt"
tail -n 1 "$OUT/profile.txt" | grep -q '^profile: ERROR' && exit 1
exit 0
