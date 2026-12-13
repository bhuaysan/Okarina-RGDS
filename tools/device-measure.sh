#!/bin/sh
# Round 152 (ROADMAP item 112): one measured device run, done the same way every time.
#
# Usage: sh tools/device-measure.sh <profile> <n> [--apk <apk>] [--commit <hash>] [--out <dir>] [--cold] [--extra '<am extras>'] [--trace <s>]
#   <profile>  one of the docs/perf.md "Profiles" (p5-scene1..3: the owner's scenes, round 156 below; the mapping to the app's extras is PROFILE_EXTRAS below)
#   <n>        the number of measured runs
#   --apk      adb install -r it first, then one discarded run of the profile (logged as discarded)
#   --commit   the commit the installed APK was built from, written into each run's .meta (round 153:
#              the checkout's HEAD named the wrong build when the APK came from another commit);
#              without it .meta says commit=unknown
#   --out      where the logs go (default build/measure/<profile>-<date>)
#   --cold     village-cold-shaders only: empty files/shader-cache first (default: warm, printed)
#   --extra    more `am start` extras, appended after the profile's (the last one of a name wins)
#   --ab '<extras A>' '<extras B>'   round 163 (ROADMAP item 118, D39): a screening of two settings of one APK in one
#              call. With --apk: one install, one discarded run (with A's extras). Then the runs of both
#              sides interleaved A,B,B,A,A,B,B,A,... (pair 1 is A B, pair 2 is B A, ...), <n> runs per
#              side (<n> is the positional one; --runs <k> overrides it; D39 says 2), one scene, tags
#              <profile>-A-<k> and <profile>-B-<k>. The extras are given to `am start` as they are,
#              after the profile's and after --extra's (e.g. '--ei place 0'). At the end one table puts
#              A and B side by side: per run, on time % per screen, 2+ late pictures per screen, the
#              counted silence %, and the `perf: LOAD` guest and app ms (tools/perf-attribute.py), saved
#              per run as <out>/<tag>.attr; then the MEASURE-RUN line, whose <n> counts both sides.
#   --plan     print the order of the calls (PLAN: lines) and exit 0 before the device is touched
#              (the tests' own: the interleave and the discarded run are checked from it).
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
# Round 156 (ROADMAP items 107/108, D31 part 3): p5-scene1, p5-scene2, p5-scene3 are the owner's three
# recorded plays of 2026-12-01 (build/scenes/README.md). Each is measured from the moment the player
# has control after the save loaded to the recording's end frame. Their material is the owner's and
# stays out of git: <scenes>/<profile>/play.input (starts at boot: title, file select, load) and
# <scenes>/<profile>/save/ (the save as it was before the run). <scenes> is DM_SCENES, else
# build/scenes of this checkout, else of the main checkout (a worktree has none of its own); a missing
# directory, play.input or save/ is exit 2 with one line. Before every run of such a profile the
# script puts the scene's play.input into the app's files as <profile>.input and a fresh copy of
# save/ as files/<fresh save name>/ (run-as, mkdir -m 700, files 600, md5 compared with the host's;
# staged through /data/local/tmp/oot3ds/scene-stage/, whose files are removed again), so every run
# starts from the save as it was, never from the one the previous run changed.
#
# Per run: force-stop our app and H11's two (never uninstall, never pm clear), wake, dismiss the
# keyguard, keep the screen on on every power source (`svc power stayon true`, not `usb`: the RG DS
# runs on a wall charger and is reached over adb over WLAN; on AC the screen went off after the 60 s
# timeout during the thermal wait, the device dropped its WLAN and the measurement was lost, 2026-12-07).
# The previous stay_on_while_plugged_in is restored by the EXIT trap, also on an error or Ctrl-C; the
# restore call is bounded by DM_RESTORE_TIMEOUT (10 s) and, when adb is gone, a stderr line names the
# setting left unrestored, wait until gpu-thermal <= 50.0 C (poll 10 s, give up after 15 min),
# check no libguest.so runs, `am start` the profile with a fresh --es save name, wait for `END ok`
# or `FAIL` in `logcat -s OOT3D` (the profile's length + 120 s), pull logcat and files/guest.log
# to <out>/<profile>-<i>.log and .guest.log, write .meta. Then print the last line of
# tools/perf-attribute.py and the verdict of tools/perf-check.sh. A run that fails for an adb or
# screen reason is tried once more, then marked failed and the next one starts.
# The last line on stdout: MEASURE-RUN: <n ok> of <n> <profile> <out>   (exit 0 when all ok, 1 else,
# 2 when no run could start: usage, no or several devices, install failed).
#
# Environment (the tests' own, defaults for the device): DM_ADB (adb), DM_POLL (poll seconds, 10),
# DM_SCENES (the scenes' directory, see above), DM_THERMAL_GIVEUP (seconds, 900), DM_THERMAL_MAX (50.0), DM_TIMEOUT (a run's wait in seconds,
# else the profile's length + 120), DM_ATTR / DM_CHECK (the two verdict commands: an executable file, also with spaces in its path, else split into words:
# the tests' stubs; by default the two tools beside this script, their paths quoted - round 153: a
# checkout path with a space broke the unquoted defaults).
# ASSUMPTION: the app logs `END ok` or `FAIL ...` under the tag OOT3D when a run ends (app Main.java);
# flips if a run hangs to this script's timeout with a finished app.
ADB=${DM_ADB:-$HOME/Tools/android-sdk/platform-tools/adb}
APP=dev.okarina.app
POLL=${DM_POLL:-10}
GIVEUP=${DM_THERMAL_GIVEUP:-900}
TMAX=${DM_THERMAL_MAX:-50.0}
here=$(cd "$(dirname "$0")" && pwd)
# The two verdict commands: DM_ATTR / DM_CHECK as words, else the tools beside this script.
# A value that is itself an executable file runs as one word (a path with spaces); else it is split into words.
attr() { if [ -n "${DM_ATTR:-}" ]; then if [ -x "$DM_ATTR" ] && [ -f "$DM_ATTR" ]; then "$DM_ATTR" "$@"; else $DM_ATTR "$@"; fi; else python3 "$here/perf-attribute.py" "$@"; fi; }
check() { if [ -n "${DM_CHECK:-}" ]; then if [ -x "$DM_CHECK" ] && [ -f "$DM_CHECK" ]; then "$DM_CHECK" "$@"; else $DM_CHECK "$@"; fi; elif [ -f "$here/perf-check.sh" ]; then sh "$here/perf-check.sh" "$@"; fi; }  # no row comparison unless DM_CHECK names one (perf-check.sh was removed 2026-12-13)

usage() { echo "usage: sh tools/device-measure.sh <profile> <n> [--apk <apk>] [--commit <hash>] [--out <dir>] [--cold] [--extra '<am extras>'] [--trace <s>] [--ab '<extras A>' '<extras B>'] [--runs <k>] [--plan]" >&2; exit 2; }
[ $# -ge 2 ] || usage
PROFILE=$1; N=$2; shift 2
APK=; OUT=; EXTRA=; AB=0; EXA=; EXB=; RUNS=; PLAN=0; COLD=0; COMMIT=unknown; TRACE=0; TRACE_S=0
while [ $# -gt 0 ]; do
  case $1 in
    --apk) [ $# -ge 2 ] || usage; APK=$2; shift 2 ;;
    --commit) [ $# -ge 2 ] || usage; COMMIT=$2; shift 2 ;;
    --out) [ $# -ge 2 ] || usage; OUT=$2; shift 2 ;;
    --cold) COLD=1; shift ;;
    --trace) [ $# -ge 2 ] || usage; TRACE=1; TRACE_S=$2; shift 2 ;;
    --extra) [ $# -ge 2 ] || usage; EXTRA=$2; shift 2 ;;
    --ab) [ $# -ge 3 ] || usage; AB=1; EXA=$2; EXB=$3; shift 3 ;;
    --runs) [ $# -ge 2 ] || usage; RUNS=$2; shift 2 ;;
    --plan) PLAN=1; shift ;;
    *) usage ;;
  esac
done
case $N in ''|*[!0-9]*) usage ;; esac
case $TRACE_S in ''|*[!0-9]*) echo "device-measure: --trace takes whole seconds" >&2; usage ;; esac
TRACE_KB=${DM_TRACE_KB:-65536}
case $COMMIT in unknown) ;; ''|*[!0-9a-f]*) echo "device-measure: --commit takes a hex commit hash" >&2; usage ;; esac
[ "$N" -ge 1 ] || usage
if [ -n "$RUNS" ]; then
  [ "$AB" -eq 1 ] || { echo "device-measure: --runs only applies to --ab" >&2; usage; }
  case $RUNS in ''|*[!0-9]*) usage ;; esac
  [ "$RUNS" -ge 1 ] || usage
  N=$RUNS
fi
BASE_EXTRA=$EXTRA
# The order of the runs: one "<side><k>" word each. Plain: 1 2 3 ... With --ab, <n> pairs, pair 1 = A B,
# pair 2 = B A, pair 3 = A B ...: A1 B1 B2 A2 A3 B3 B4 A4 ... (each side's slow drift and the thermal
# state fall on both sides alike, D39).
SEQ=; ia=0; ib=0; pr=1
if [ "$AB" -eq 1 ]; then
  while [ "$pr" -le "$N" ]; do
    ia=$((ia + 1)); ib=$((ib + 1))
    if [ $((pr % 2)) -eq 1 ]; then SEQ="$SEQ A$ia B$ib"; else SEQ="$SEQ B$ib A$ia"; fi
    pr=$((pr + 1))
  done
else
  while [ "$pr" -le "$N" ]; do SEQ="$SEQ $pr"; pr=$((pr + 1)); done
fi

# Every run starts the real program: the image and the RomFS range (app/push-game.sh; the same range
# as .claude/skills/oot-orchestrate/briefs/common.md). Without them the app runs the test triangle.
# ROMFS_RANGE=<offset>:<size> names the range of another region's oot3d.cci on the device (item 145;
# `sh tools/rom-range.sh <rom>` prints it after the file name); the default is the USA dump's.
GAME="--es image code.elf --es romfs oot3d.cci:${ROMFS_RANGE:-0x2fd800:0x1c00c3f0}"
# The profiles' extras (docs/perf.md "Profiles") and the run's length in seconds. The app's default is
# 2x with the top on the whole panel (ROADMAP D46); the profiles whose rows in docs/perf.md are 1x
# name that picture, so a new row stays comparable. The p5 scenes follow the app's default.
PICTURE_1X="--ei native 0 --ei lever 0"
case $PROFILE in
  title-10min-audio)    PROFILE_EXTRAS="--ei interval 1 --ei profile 1 --ei frames 40000 --ei warmup 300 --ei measure 300 $PICTURE_1X"; LEN=700 ;;
  sword-route-audio)    PROFILE_EXTRAS="--es input sword.input --ei frames 21500 --ei interval 1 --ei profile 1 --ei warmup 0 --ei measure 352 $PICTURE_1X"; LEN=380 ;;
  village-cold-shaders) PROFILE_EXTRAS="--es input village.input --ei frames 16200 --ei interval 1 --ei profile 1 --ei warmup 0 --ei measure 265 $PICTURE_1X"; LEN=300 ;;
  title-power-wake)     PROFILE_EXTRAS="--ei frames 18000 $PICTURE_1X"; LEN=330 ;; # the power-key presses of the profile are not scripted here
  # The P5 scenes. SCENE_END = the recording's "# end at frame <n>" (checked against play.input, so a
  # different recording in the directory is refused). The window: warmup = the first whole second
  # after LOAD, measure = the whole seconds from there to the end frame; the frames run at 60 a second
  # (a VBlank pair each: build/owner-run17/logcat.txt, scene 1: first frame shown 00:25:38.85, the
  # first circle-pad movement 00:25:51.66 = 12.8 s = frame 774 of the script below). LOAD is the first
  # frame at which the player has control after the save loaded: the frame at which the host replay of
  # play.input (sh tools/run-guest.sh ... --input-script play.input, the line `guest: input anchor 4
  # open /save02.bin at frame <A>`) sees the anchor of the third save file, plus the offset of the
  # first `CPAD` line after that anchor (the two taps before it pick and confirm the file):
  # scene 1: 445 + 329 = 774, scene 2: 257 + 378 = 635, scene 3: 973 + 486 = 1459. The boot and the
  # file select before it are not measured. LEN = end frame / 60 rounded up + 30 s of boot margin.
  p5-scene1) SCENE_END=3100; PROFILE_EXTRAS="--es input p5-scene1.input --ei frames 3100 --ei interval 1 --ei profile 1 --ei warmup 13 --ei measure 38"; LEN=82 ;;
  p5-scene2) SCENE_END=6731; PROFILE_EXTRAS="--es input p5-scene2.input --ei frames 6731 --ei interval 1 --ei profile 1 --ei warmup 11 --ei measure 101"; LEN=143 ;;
  p5-scene3) SCENE_END=6298; PROFILE_EXTRAS="--es input p5-scene3.input --ei frames 6298 --ei interval 1 --ei profile 1 --ei warmup 25 --ei measure 79"; LEN=135 ;;
  # Round 236 (ROADMAP item 151): the owner's play of 2026-12-06 through the Ganondorf fight, a scene
  # like the p5 ones (the same fresh copy of its save per run), whose material is the recording's
  # directory build/owner-run-ganon/rec/ (play.input, save/; DM_SCENES/ganon-fight-replay when set) and
  # whose input the app reads as ganon-play.input (docs/perf.md "Profiles"). The window is the whole
  # run from the first frame shown; LEN = 680 s + 30 s of boot margin.
  ganon-fight-replay) SCENE_END=147057; SCENE_REL=owner-run-ganon/rec; SCENE_INPUT=ganon-play.input; PROFILE_EXTRAS="--es input ganon-play.input --ei frames 40000 --ei profile 1 --ei warmup 0 --ei measure 680"; LEN=710 ;;
  *) echo "device-measure: unknown profile '$PROFILE' (title-10min-audio, sword-route-audio, village-cold-shaders, title-power-wake, p5-scene1, p5-scene2, p5-scene3, ganon-fight-replay)" >&2; exit 2 ;;
esac
if [ "$PLAN" -eq 1 ]; then
  if [ -n "$APK" ]; then
    echo "PLAN: install $APK"
    if [ "$AB" -eq 1 ]; then echo "PLAN: discard $PROFILE-discard (extras A)"; else echo "PLAN: discard $PROFILE-discard"; fi
  fi
  for w in $SEQ; do
    if [ "$AB" -eq 1 ]; then
      case $w in A*) ex=$EXA ;; *) ex=$EXB ;; esac
      echo "PLAN: run $PROFILE-${w%%[0-9]*}-${w#?} extras: $PROFILE_EXTRAS $BASE_EXTRA $ex"
    else
      echo "PLAN: run $PROFILE-$w extras: $PROFILE_EXTRAS $BASE_EXTRA"
    fi
  done
  exit 0
fi
# A scene's material: found and checked before anything else happens.
SCENE_DIR=
# the scene's directory under build/ and the name its input gets in the app's files
SCENE_REL=${SCENE_REL:-scenes/$PROFILE}; SCENE_INPUT=${SCENE_INPUT:-$PROFILE.input}
if [ -n "${SCENE_END:-}" ]; then
  if [ -n "${DM_SCENES:-}" ]; then SCENE_DIR=$DM_SCENES/$PROFILE
  elif [ -d "$here/../build/$SCENE_REL" ]; then SCENE_DIR=$here/../build/$SCENE_REL
  else
    common=$(git -C "$here" rev-parse --path-format=absolute --git-common-dir 2>/dev/null || true)
    if [ -n "$common" ]; then SCENE_DIR=$(dirname "$common")/build/$SCENE_REL; else SCENE_DIR=$here/../build/$SCENE_REL; fi
  fi
  { [ -f "$SCENE_DIR/play.input" ] && [ -d "$SCENE_DIR/save" ]; } || { echo "device-measure: $PROFILE needs $SCENE_DIR/play.input and $SCENE_DIR/save/ (the owner's recording, not in git; set DM_SCENES)" >&2; exit 2; }
  got=$(sed -n 's/^# end at frame \([0-9]*\)$/\1/p' "$SCENE_DIR/play.input")
  [ "$got" = "$SCENE_END" ] || { echo "device-measure: $SCENE_DIR/play.input ends at frame '${got:-none}', $PROFILE is the recording that ends at $SCENE_END" >&2; exit 2; }
  # the names are put into device shell commands: plain characters only, files and directories only
  bad=$(cd "$SCENE_DIR/save" && find . -mindepth 1 | grep -v '^[A-Za-z0-9._/-]*$' | head -n 1 || true)
  [ -z "$bad" ] || { echo "device-measure: $SCENE_DIR/save holds a name with a character outside A-Za-z0-9._-: refused" >&2; exit 2; }
  odd=$(cd "$SCENE_DIR/save" && find . -mindepth 1 ! -type d ! -type f | head -n 1)
  [ -z "$odd" ] || { echo "device-measure: $SCENE_DIR/save holds something that is no file or directory: refused" >&2; exit 2; }
fi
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
    if command -v timeout >/dev/null 2>&1; then
      timeout "${DM_RESTORE_TIMEOUT:-10}" "$ADB" -s "$SER" shell settings put global stay_on_while_plugged_in "$PREV" >/dev/null 2>&1
    else
      A shell settings put global stay_on_while_plugged_in "$PREV" >/dev/null 2>&1
    fi || echo "device-measure: stay_on_while_plugged_in left unrestored on the device (was $PREV): adb did not answer" >&2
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

# scene_push <save name>: the scene's play.input as files/<SCENE_INPUT> (<profile>.input; ganon-play.input) and a fresh copy of its save/
# as files/<save name>/ in the app's private storage (round 156). Nothing existing is removed: the
# save name is new, the input is replaced by mv. 0 ok, 2 adb failure or md5 mismatch.
SS=/data/local/tmp/oot3ds/scene-stage
scene_push() {
  sv=$1
  A shell "mkdir -p $SS" >/dev/null 2>&1 || return 2
  A push "$SCENE_DIR/play.input" "$SS/$SCENE_INPUT" >/dev/null 2>&1 || return 2
  cmd="cp $SS/$SCENE_INPUT files/$SCENE_INPUT.part && mv files/$SCENE_INPUT.part files/$SCENE_INPUT && chmod 600 files/$SCENE_INPUT && mkdir -m 700 files/$sv"
  for d in $(cd "$SCENE_DIR/save" && find . -mindepth 1 -type d | sort); do
    cmd="$cmd && mkdir -m 700 files/$sv/${d#./}"
  done
  k=0; sums=
  for f in $(cd "$SCENE_DIR/save" && find . -type f | sort); do
    k=$((k + 1)); rel=${f#./}
    A push "$SCENE_DIR/save/$rel" "$SS/$sv.$k" >/dev/null 2>&1 || return 2
    cmd="$cmd && cp $SS/$sv.$k files/$sv/$rel && chmod 600 files/$sv/$rel"
    sums="$sums $(md5sum <"$SCENE_DIR/save/$rel" | cut -d' ' -f1):files/$sv/$rel"
  done
  A shell "run-as $APP sh -c '$cmd'" >/dev/null 2>&1 || return 2
  A shell "rm -f $SS/$SCENE_INPUT $SS/$sv.*" >/dev/null 2>&1
  for e in "$(md5sum <"$SCENE_DIR/play.input" | cut -d' ' -f1):files/$SCENE_INPUT" $sums; do
    want=${e%%:*}; path=${e#*:}
    have=$(A shell "run-as $APP md5sum $path" 2>/dev/null | tr -d '\r' | cut -d' ' -f1)
    [ "$want" = "$have" ] || { echo "device-measure: $path md5 '$have' in the app, '$want' on the host" >&2; return 2; }
  done
}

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
  A shell svc power stayon true >/dev/null 2>&1 || return 2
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
  if [ -n "$SCENE_DIR" ]; then scene_push "$save" || { echo "device-measure: the scene's input and save could not be put into the app" >&2; return 2; }; fi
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
    # A failed run logs a line with the word FAIL (app Main.java `FAIL start-up`, app.cpp `FAIL EGL`,
    # `FAIL blit shader`, shaders.cpp `shaders: FAIL`, audio.cpp `AUDIO FAIL`, motion.cpp `motion: FAIL`).
    # The whole word: app.cpp's benign `shader pair linked off the render thread: file X FAILED in N ms`
    # (and `saved in`) must not end a run.
    if printf '%s\n' "$lc" | grep -qw 'FAIL'; then state=fail; break; fi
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

TOTAL=$N; [ "$AB" -eq 1 ] && TOTAL=$((2 * N))
if [ -n "$APK" ]; then
  A install -r "$APK" || { echo "device-measure: adb install -r failed" >&2; echo "MEASURE-RUN: 0 of $TOTAL $PROFILE $OUT"; exit 2; }
  echo "device-measure: $PROFILE discarded run after the install (not counted)"
  [ "$AB" -eq 1 ] && EXTRA="$BASE_EXTRA $EXA"
  attempt "$PROFILE-discard" 0 || echo "device-measure: the discarded run did not end ok (not counted)"
fi

# ab_row <tag>: "<top> <bottom> <2+ top> <2+ bottom> <silence> <LOAD guest> <LOAD app>" from <out>/<tag>.attr, "-" for what is missing
ab_row() {
  f=$OUT/$1.attr
  [ -s "$f" ] || { echo "- - - - - - -"; return; }
  t=$(sed -n 's/^attribute: top on time \([0-9.]*\) %.*/\1/p' "$f" | head -n 1)
  b=$(sed -n 's/^attribute: bottom on time \([0-9.]*\) %.*/\1/p' "$f" | head -n 1)
  lt=$(sed -n 's/^attribute: top on time .*by 2+ \([0-9]*\),.*/\1/p' "$f" | head -n 1)
  lb=$(sed -n 's/^attribute: bottom on time .*by 2+ \([0-9]*\),.*/\1/p' "$f" | head -n 1)
  sl=$(sed -n 's/^attribute: silence .*counted (D35[^)]*) \([0-9.]*\) %.*/\1/p' "$f" | head -n 1)
  lg=$(sed -n 's/^perf: LOAD [^ ]* guest \([0-9.]*\) app .*/\1/p' "$f" | head -n 1)
  la=$(sed -n 's/^perf: LOAD [^ ]* guest [0-9.]* app \([0-9.]*\).*/\1/p' "$f" | head -n 1)
  echo "${t:--} ${b:--} ${lt:--} ${lb:--} ${sl:--} ${lg:--} ${la:--}"
}
# ab_cell <side> <field 1-7>: that field of each of the side's runs, in run order
ab_cell() {
  out=
  for w in $SEQ; do
    case $w in "$1"*) ;; *) continue ;; esac
    v=$(ab_row "$PROFILE-$1-${w#?}" | cut -d' ' -f"$2")
    out="${out:+$out }$v"
  done
  echo "$out"
}
ab_late() { # ab_late <side>: the 2+ late pictures "top/bottom" of each run
  out=
  for w in $SEQ; do
    case $w in "$1"*) ;; *) continue ;; esac
    r=$(ab_row "$PROFILE-$1-${w#?}")
    out="${out:+$out }$(echo "$r" | cut -d' ' -f3)/$(echo "$r" | cut -d' ' -f4)"
  done
  echo "$out"
}
ab_summary() {
  echo "AB $PROFILE, $N runs a side, run order $(echo $SEQ | tr ' ' ','); A: '$EXA'  B: '$EXB'"
  printf '%-22s | %-26s | %s\n' "metric (runs in order)" A B
  for spec in "1 on time % top" "2 on time % bottom" "5 silence % (counted)" "6 LOAD guest ms" "7 LOAD app ms"; do
    fld=${spec%% *}; name=${spec#* }
    printf '%-22s | %-26s | %s\n' "$name" "$(ab_cell A "$fld")" "$(ab_cell B "$fld")"
  done
  printf '%-22s | %-26s | %s\n' "late 2+ top/bottom" "$(ab_late A)" "$(ab_late B)"
  printf '%-22s | %-26s | %s\n' "runs ok" "$okA of $N" "$okB of $N"
}

ok=0; okA=0; okB=0
for w in $SEQ; do
  if [ "$AB" -eq 1 ]; then
    side=${w%%[0-9]*}; k=${w#?}
    tag=$PROFILE-$side-$k
    case $side in A) EXTRA="$BASE_EXTRA $EXA" ;; *) EXTRA="$BASE_EXTRA $EXB" ;; esac
  else
    k=$w; tag=$PROFILE-$w
  fi
  attempt "$tag" "$k"; r=$?
  if [ -s "$OUT/$tag.log" ]; then
    attr "$PROFILE" "$OUT/$tag.log" "$OUT/$tag.guest.log" >"$OUT/$tag.attr" 2>&1
    tail -n 1 "$OUT/$tag.attr"
    check "$PROFILE" "$OUT/$tag.log" 2>&1 | tail -n 1
  fi
  if [ "$r" -eq 0 ]; then
    ok=$((ok + 1))
    if [ "$AB" -eq 1 ]; then if [ "$side" = A ]; then okA=$((okA + 1)); else okB=$((okB + 1)); fi; fi
  else
    echo "device-measure: run $k of $N FAILED ($tag)"
  fi
done
[ "$AB" -eq 1 ] && ab_summary
echo "MEASURE-RUN: $ok of $TOTAL $PROFILE $OUT"
[ "$ok" -eq "$TOTAL" ]
