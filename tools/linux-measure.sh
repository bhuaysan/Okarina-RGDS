#!/bin/sh
# One measured run of okarina-linux on the RG DS under BananaOS, over SSH (ROADMAP item 147, D63; the
# Linux counterpart of tools/device-measure.sh, kept small: no thermal wait, no retry).
#
# Usage: sh tools/linux-measure.sh <profile> [options]
#   <profile>     p5-scene1, p5-scene2 or p5-scene3 (docs/perf.md "Profiles": the owner's recorded plays)
#   --host H      the device (LM_HOST); required
#   --user U      the SSH user (LM_USER, default: root)
#   --key K       the SSH key file (LM_KEY; default: ssh's own)
#   --port P      the SSH port (LM_PORT, default: 22)
#   --dir D       the run's directory on the device (LM_DIR, default: /data/okarina/run: BananaOS's
#                 root is read-only and /tmp is RAM on a 1 GB device; /data is FAT)
#   --gpu-governor G  the GPU's devfreq governor during the run (LM_GPU_GOVERNOR, default: performance):
#                 G is written to /sys/class/devfreq/*gpu*/governor before the run and the old value
#                 put back after it, also when the run failed ("powersave" ran p5-scene2 at half the speed)
#   --kit K       a directory with okarina-linux, libguest.so and code.elf (LM_KIT, default:
#                 build/linux-kit); copied to D, D/libs and D/files
#   --romfs SPEC  the RomFS on the device, FILE:OFFSET:SIZE with an absolute FILE (LM_ROMFS); required
#   --out O       where the logs go (default: build/measure/linux-<profile>-<date>)
#   --app-args A  more okarina-linux options, appended to the run's (LM_APP_ARGS; words of
#                 letters, digits and - _ : . only), e.g. an A/B lever "--audio-hw 24"
#   --mesa-cache C  the Mesa shader cache all runs share on the device (LM_MESA_CACHE, default
#                 /data/okarina/mesa-cache, outside every run dir; created, never emptied here)
#   --cold-mesa   this run gets an empty Mesa cache of its own, D/cache-cold-<stamp> (the first play's
#                 case: spike S44, Panfrost compiles its AFBC blit in a texture upload, 3-5 s, once
#                 per cache); the shared cache is left alone
#   --app-cache C  the app's own shader cache (okarina-linux's <files>/shader-cache with its
#                 preload.keys) all runs share on the device (LM_APP_CACHE, default
#                 /data/okarina/app-shader-cache; created, never emptied here). The app refuses a
#                 symlink there (private_dir.h), so a run copies it into D/files/shader-cache before
#                 the run and back after it: runs on one device are serial, as the owner's play is
#   --cold-shaders  this run starts with an empty app shader cache and does not copy it back; the
#                 shared one is left alone (what a first play in a new files dir meets)
#   --dry-run     print the steps (PLAN: lines) and exit 0; nothing is copied or started
#
# Each scene is its recorded input from the boot and the save as it was (<scenes>/<profile>/play.input
# and save/, never in git; <scenes> is DM_SCENES, else build/scenes of this checkout, else of the main
# checkout). The save goes to D/files/<fresh name>/, the input to D/files/<profile>.input; the run is
# okarina-linux with the profile's --frames, --warmup and --measure and --profile 1 (docs/perf.md, the
# app's extras of the same names) and --profile-off 1: the GPU timer queries left out, which on Panfrost
# halved p5-scene2's rate (round 298; the on-time, WINDOW, LEDGER and MEASURE lines stay), its stderr the
# log. After it: D's log and files/guest.log are copied
# to <out>/<profile>-1.log and .guest.log, and tools/perf-attribute.py reads them. What could differ
# between sessions (spike S39) is read on the device just before the run (after the governor is
# set) and just after it, into <out>/<profile>-1.state-start and .state-end (uptime, the GPU's
# devfreq governor, frequency and trans_stat, the CPU's cpufreq governor, frequency and
# time_in_state, the thermal zones, banana-ui parked or running), and tools/linux-state.py prints
# their difference (a "linux-state:" line); a state not read is named, the run goes on. A run waits at most
# the profile's length + 120 s (timeout on the device); the save's name is fresh per run, nothing on the
# device is deleted. The run's MESA_SHADER_CACHE_DIR is the shared cache (above; Mesa's default under
# /root cannot be created there), so a new run dir is not cold, or D/cache-cold-<stamp> with --cold-mesa.
# The cache state goes to a "linux-measure: mesa cache: ..." line and <out>/<profile>-1.mesa-cache
# ("shared <path>" or "cold <path>"): a perf row states it ("shared" is warm only after an earlier run
# on the same device compiled what the scene needs). The app's shader cache is shared the same way (--app-cache): D/files/shader-cache is
# the shared one's copy before the run and is removed after it, after the run's new files were copied
# back; --cold-shaders leaves it empty and copies nothing back. Its state goes to a "linux-measure: app
# shader cache: ..." line and <out>/<profile>-1.app-cache ("shared <path>" or "cold"). The run's
# D/cache-cold-<stamp> of --cold-mesa is removed after the run too. A rm names only those two dirs. Nothing under /root, /run/banana or dropbear is touched. Exit 2: an argument or a scene file missing.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
PROFILE=${1:-}
[ -n "$PROFILE" ] && shift || { sed -n '4,33p' "$0" >&2; exit 2; }
case "$PROFILE" in
  p5-scene1) FRAMES=3100; WARMUP=13; MEASURE=38; LEN=120 ;;
  p5-scene2) FRAMES=6731; WARMUP=11; MEASURE=101; LEN=200 ;;
  p5-scene3) FRAMES=6298; WARMUP=25; MEASURE=79; LEN=200 ;;
  *) echo "linux-measure: unknown profile $PROFILE (p5-scene1, p5-scene2, p5-scene3)" >&2; exit 2 ;;
esac
HOST=${LM_HOST:-}; USER_=${LM_USER:-root}; KEY=${LM_KEY:-}; PORT=${LM_PORT:-22}
DIR=${LM_DIR:-/data/okarina/run}; GOV=${LM_GPU_GOVERNOR:-performance}; KIT=${LM_KIT:-$here/../build/linux-kit}; ROMFS=${LM_ROMFS:-}
OUT=; DRY=0; COLD=0; COLDS=0; APPC=${LM_APP_CACHE:-/data/okarina/app-shader-cache}; MESA=${LM_MESA_CACHE:-/data/okarina/mesa-cache}; APPARGS=${LM_APP_ARGS:-}
while [ $# -gt 0 ]; do
  case "$1" in
    --dry-run) DRY=1; shift; continue ;;
    --cold-mesa) COLD=1; shift; continue ;;
    --cold-shaders) COLDS=1; shift; continue ;;
    --host|--user|--key|--port|--dir|--kit|--romfs|--out|--gpu-governor|--app-args|--mesa-cache|--app-cache)
      [ $# -ge 2 ] || { echo "linux-measure: $1 needs a value" >&2; exit 2; } ;;
    *) echo "linux-measure: unknown option $1" >&2; exit 2 ;;
  esac
  case "$1" in
    --host) HOST=$2 ;; --user) USER_=$2 ;; --key) KEY=$2 ;; --port) PORT=$2 ;;
    --dir) DIR=$2 ;; --kit) KIT=$2 ;; --romfs) ROMFS=$2 ;; --out) OUT=$2 ;; --gpu-governor) GOV=$2 ;; --app-args) APPARGS=$2 ;; --mesa-cache) MESA=$2 ;; --app-cache) APPC=$2 ;;
  esac
  shift 2
done
[ -n "$HOST" ] || { echo "linux-measure: no device: --host or LM_HOST" >&2; exit 2; }
case "$ROMFS" in
  /*:*:*) ;;
  *) echo "linux-measure: --romfs (LM_ROMFS) must be FILE:OFFSET:SIZE with an absolute FILE on the device, got '$ROMFS'" >&2; exit 2 ;;
esac
case "$DIR" in
  /*) ;;
  *) echo "linux-measure: --dir must be an absolute path, got '$DIR'" >&2; exit 2 ;;
esac
case "$MESA" in
  /*) ;;
  *) echo "linux-measure: --mesa-cache must be an absolute path, got '$MESA'" >&2; exit 2 ;;
esac
case "$APPC" in
  /*) ;;
  *) echo "linux-measure: --app-cache must be an absolute path, got '$APPC'" >&2; exit 2 ;;
esac
case "$MESA$DIR$APPC" in *[!a-zA-Z0-9._/-]*) echo "linux-measure: --mesa-cache, --app-cache and --dir take only letters, digits and . _ / -" >&2; exit 2 ;; esac
case "$GOV" in ''|*[!a-z_0-9]*) echo "linux-measure: --gpu-governor $GOV is not a governor name (lower case letters, digits, _)" >&2; exit 2 ;; esac
case "$APPARGS" in *[!a-zA-Z0-9\ ._:-]*) echo "linux-measure: --app-args '$APPARGS' has a character other than letters, digits, space and - _ : ." >&2; exit 2 ;; esac
case "$PORT" in ''|*[!0-9]*) echo "linux-measure: --port $PORT is not a number" >&2; exit 2 ;; esac
for f in okarina-linux libguest.so code.elf; do
  [ -f "$KIT/$f" ] || { echo "linux-measure: the kit $KIT has no $f" >&2; exit 2; }
done
if [ -n "${DM_SCENES:-}" ]; then SCENE=$DM_SCENES/$PROFILE
elif [ -d "$here/../build/scenes/$PROFILE" ]; then SCENE=$here/../build/scenes/$PROFILE
else
  common=$(git -C "$here" rev-parse --path-format=absolute --git-common-dir 2>/dev/null || true)
  SCENE=${common:+$(dirname "$common")}/build/scenes/$PROFILE
fi
{ [ -f "$SCENE/play.input" ] && [ -d "$SCENE/save" ]; } ||
  { echo "linux-measure: $PROFILE needs $SCENE/play.input and $SCENE/save/ (the owner's recording, not in git; set DM_SCENES)" >&2; exit 2; }
STAMP=$(date +%Y%m%d-%H%M%S)
OUT=${OUT:-$here/../build/measure/linux-$PROFILE-$STAMP}
SAVE=lm-$STAMP
if [ "$COLD" -eq 1 ]; then MESADIR=$DIR/cache-cold-$STAMP; MESASTATE="cold $MESADIR"
else MESADIR=$MESA; MESASTATE="shared $MESADIR"; fi
if [ "$COLDS" -eq 1 ]; then APPSTATE="cold (empty D/files/shader-cache, shared $APPC left alone)"; else APPSTATE="shared $APPC"; fi
TAG=$PROFILE-1

SSH_OPTS="-o BatchMode=yes -p $PORT"; SCP_OPTS="-o BatchMode=yes -P $PORT"
[ -n "$KEY" ] && SSH_OPTS="$SSH_OPTS -i $KEY" && SCP_OPTS="$SCP_OPTS -i $KEY"
AT=$USER_@$HOST
step() {  # one step: printed as a PLAN line on --dry-run, else run
  if [ "$DRY" -eq 1 ]; then echo "PLAN: $*"; else "$@"; fi
}
GOVF="/sys/class/devfreq/*gpu*/governor"
GOVOLD=$DIR/gpu-governor.old
GOV_SET="mkdir -p $DIR; : >$GOVOLD; for f in $GOVF; do [ -e \$f ] || continue; echo \"\$f \$(cat \$f)\" >>$GOVOLD; echo $GOV >\$f; done; cat $GOVOLD"
GOV_BACK="[ -s $GOVOLD ] && while read f v; do echo \$v >\$f; done <$GOVOLD; true"
# The device's state (tools/linux-state.py reads it): sysfs and procfs files, only read.
STATE="echo uptime \$(cut -d' ' -f1 /proc/uptime); for d in /sys/class/devfreq/*gpu*; do [ -e \$d/governor ] || continue; echo gpu \$(cat \$d/governor) \$(cat \$d/cur_freq); echo gpu-trans; cat \$d/trans_stat; done; for p in /sys/devices/system/cpu/cpufreq/policy*; do [ -e \$p/scaling_governor ] || continue; echo cpu \$(cat \$p/scaling_governor) \$(cat \$p/scaling_cur_freq); echo cpu-time; cat \$p/stats/time_in_state; done; for z in /sys/class/thermal/thermal_zone*; do echo temp \$(cat \$z/type) \$(cat \$z/temp); done; echo banana-ui parked \$(grep -c ' /usr/bin/banana-ui ' /proc/mounts) running \$(pgrep -x banana-ui | wc -l)"
state_at() {  # $1: start or end; the state into <out>/<tag>.state-$1
  if [ "$DRY" -eq 1 ]; then echo "PLAN: ssh $SSH_OPTS $AT $STATE >$OUT/$TAG.state-$1"; return 0; fi
  ssh $SSH_OPTS "$AT" "$STATE" >"$OUT/$TAG.state-$1" || echo "linux-measure: the device's state ($1) not read" >&2
}
RUN="cd $DIR && MESA_SHADER_CACHE_DIR=$MESADIR timeout $((LEN + 120)) ./okarina-linux --files $DIR/files --libs $DIR/libs --image code.elf --romfs $ROMFS --save $SAVE --input $PROFILE.input --frames $FRAMES --profile 1 --profile-off 1 --warmup $WARMUP --measure $MEASURE${APPARGS:+ $APPARGS} 2>$DIR/$TAG.log; echo exit \$? >>$DIR/$TAG.log"

[ "$DRY" -eq 1 ] || { mkdir -p "$OUT"; echo "$MESASTATE" >"$OUT/$TAG.mesa-cache"; echo "$APPSTATE" >"$OUT/$TAG.app-cache"; }
echo "linux-measure: mesa cache: $MESASTATE"
echo "linux-measure: app shader cache: $APPSTATE"
APPD=$DIR/files/shader-cache
# Before the run: no copy of an earlier run is left in D, the shared cache is copied in (warm) or not (cold).
APP_SET="mkdir -p $APPC; [ ! -d $APPD ] || rm -r $APPD"
[ "$COLDS" -eq 1 ] || APP_SET="$APP_SET; mkdir $APPD && cp -R $APPC/. $APPD/"
# After the run, also a failed one: the new files go back to the shared cache (warm only), then D's copy
# and the run's own cold Mesa cache are removed.
APP_BACK="[ ! -d $APPD ] || { "
[ "$COLDS" -eq 1 ] || APP_BACK="$APP_BACK cp -R $APPD/. $APPC/ || echo 'linux-measure: the shader cache was not copied back' >&2;"
APP_BACK="$APP_BACK rm -r $APPD; }"
[ "$COLD" -eq 1 ] && APP_BACK="$APP_BACK; [ ! -d $MESADIR ] || rm -r $MESADIR"
APP_BACK="$APP_BACK; true"
step ssh $SSH_OPTS "$AT" "mkdir -p $DIR/files $DIR/libs $MESADIR"
step scp $SCP_OPTS "$KIT/okarina-linux" "$AT:$DIR/okarina-linux"
step scp $SCP_OPTS "$KIT/libguest.so" "$AT:$DIR/libs/libguest.so"
step scp $SCP_OPTS "$KIT/code.elf" "$AT:$DIR/files/code.elf"
step scp $SCP_OPTS "$SCENE/play.input" "$AT:$DIR/files/$PROFILE.input"
step scp $SCP_OPTS -r "$SCENE/save" "$AT:$DIR/files/$SAVE"
step ssh $SSH_OPTS "$AT" "$APP_SET"
step ssh $SSH_OPTS "$AT" "$GOV_SET"
state_at start
rc=0
step ssh $SSH_OPTS "$AT" "$RUN" || rc=$?
state_at end
step ssh $SSH_OPTS "$AT" "$APP_BACK" || echo "linux-measure: the caches' copy-back step failed" >&2
step ssh $SSH_OPTS "$AT" "$GOV_BACK"
[ "$rc" -eq 0 ] || { echo "linux-measure: the run's ssh failed (exit $rc); the governor is put back" >&2; exit "$rc"; }
step scp $SCP_OPTS "$AT:$DIR/$TAG.log" "$OUT/$TAG.log"
step scp $SCP_OPTS "$AT:$DIR/files/guest.log" "$OUT/$TAG.guest.log"
step python3 "$here/perf-attribute.py" "$PROFILE" "$OUT/$TAG.log" "$OUT/$TAG.guest.log" || true
step python3 "$here/linux-state.py" "$OUT/$TAG.state-start" "$OUT/$TAG.state-end" || true
[ "$DRY" -eq 1 ] || echo "linux-measure: $OUT/$TAG.log"
