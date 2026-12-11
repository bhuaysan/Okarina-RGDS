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
#   --dry-run     print the steps (PLAN: lines) and exit 0; nothing is copied or started
#
# Each scene is its recorded input from the boot and the save as it was (<scenes>/<profile>/play.input
# and save/, never in git; <scenes> is DM_SCENES, else build/scenes of this checkout, else of the main
# checkout). The save goes to D/files/<fresh name>/, the input to D/files/<profile>.input; the run is
# okarina-linux with the profile's --frames, --warmup and --measure and --profile 1 (docs/perf.md, the
# app's extras of the same names) and --profile-off 1: the GPU timer queries left out, which on Panfrost
# halved p5-scene2's rate (round 298; the on-time, WINDOW, LEDGER and MEASURE lines stay), its stderr the
# log. After it: D's log and files/guest.log are copied
# to <out>/<profile>-1.log and .guest.log, and tools/perf-attribute.py reads them. A run waits at most
# the profile's length + 120 s (timeout on the device); the save's name is fresh per run, nothing on the
# device is deleted. The run's MESA_SHADER_CACHE_DIR is D/cache (Mesa's default under /root cannot be
# created there; a cold link took up to 24 s). Nothing under /root, /run/banana or dropbear is touched. Exit 2: an argument or a scene file missing.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
PROFILE=${1:-}
[ -n "$PROFILE" ] && shift || { sed -n '4,21p' "$0" >&2; exit 2; }
case "$PROFILE" in
  p5-scene1) FRAMES=3100; WARMUP=13; MEASURE=38; LEN=120 ;;
  p5-scene2) FRAMES=6731; WARMUP=11; MEASURE=101; LEN=200 ;;
  p5-scene3) FRAMES=6298; WARMUP=25; MEASURE=79; LEN=200 ;;
  *) echo "linux-measure: unknown profile $PROFILE (p5-scene1, p5-scene2, p5-scene3)" >&2; exit 2 ;;
esac
HOST=${LM_HOST:-}; USER_=${LM_USER:-root}; KEY=${LM_KEY:-}; PORT=${LM_PORT:-22}
DIR=${LM_DIR:-/data/okarina/run}; GOV=${LM_GPU_GOVERNOR:-performance}; KIT=${LM_KIT:-$here/../build/linux-kit}; ROMFS=${LM_ROMFS:-}
OUT=; DRY=0; APPARGS=${LM_APP_ARGS:-}
while [ $# -gt 0 ]; do
  case "$1" in
    --dry-run) DRY=1; shift; continue ;;
    --host|--user|--key|--port|--dir|--kit|--romfs|--out|--gpu-governor|--app-args)
      [ $# -ge 2 ] || { echo "linux-measure: $1 needs a value" >&2; exit 2; } ;;
    *) echo "linux-measure: unknown option $1" >&2; exit 2 ;;
  esac
  case "$1" in
    --host) HOST=$2 ;; --user) USER_=$2 ;; --key) KEY=$2 ;; --port) PORT=$2 ;;
    --dir) DIR=$2 ;; --kit) KIT=$2 ;; --romfs) ROMFS=$2 ;; --out) OUT=$2 ;; --gpu-governor) GOV=$2 ;; --app-args) APPARGS=$2 ;;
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
RUN="cd $DIR && MESA_SHADER_CACHE_DIR=$DIR/cache timeout $((LEN + 120)) ./okarina-linux --files $DIR/files --libs $DIR/libs --image code.elf --romfs $ROMFS --save $SAVE --input $PROFILE.input --frames $FRAMES --profile 1 --profile-off 1 --warmup $WARMUP --measure $MEASURE${APPARGS:+ $APPARGS} 2>$DIR/$TAG.log; echo exit \$? >>$DIR/$TAG.log"

[ "$DRY" -eq 1 ] || mkdir -p "$OUT"
step ssh $SSH_OPTS "$AT" "mkdir -p $DIR/files $DIR/libs $DIR/cache"
step scp $SCP_OPTS "$KIT/okarina-linux" "$AT:$DIR/okarina-linux"
step scp $SCP_OPTS "$KIT/libguest.so" "$AT:$DIR/libs/libguest.so"
step scp $SCP_OPTS "$KIT/code.elf" "$AT:$DIR/files/code.elf"
step scp $SCP_OPTS "$SCENE/play.input" "$AT:$DIR/files/$PROFILE.input"
step scp $SCP_OPTS -r "$SCENE/save" "$AT:$DIR/files/$SAVE"
step ssh $SSH_OPTS "$AT" "$GOV_SET"
rc=0
step ssh $SSH_OPTS "$AT" "$RUN" || rc=$?
step ssh $SSH_OPTS "$AT" "$GOV_BACK"
[ "$rc" -eq 0 ] || { echo "linux-measure: the run's ssh failed (exit $rc); the governor is put back" >&2; exit "$rc"; }
step scp $SCP_OPTS "$AT:$DIR/$TAG.log" "$OUT/$TAG.log"
step scp $SCP_OPTS "$AT:$DIR/files/guest.log" "$OUT/$TAG.guest.log"
step python3 "$here/perf-attribute.py" "$PROFILE" "$OUT/$TAG.log" "$OUT/$TAG.guest.log" || true
[ "$DRY" -eq 1 ] || echo "linux-measure: $OUT/$TAG.log"
