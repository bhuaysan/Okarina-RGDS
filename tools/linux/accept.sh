#!/bin/sh
# accept — the RG DS Plus's acceptance runs (docs/architecture/09-performance.md, "The ship gate
# on the RG DS Plus"), over tools/linux/play.sh; tools/linux/accept.py judges what they left.
#
#   sh tools/linux/accept.sh rate  [--room C]   P1: each scene once uncounted, then three times
#   sh tools/linux/accept.sh first [--room C]   P5: kokiri in a new folder with empty shader caches,
#                                               the panels captured while it waits
#   sh tools/linux/accept.sh heat  [--room C]   P2, P3, P7: the three scenes twice without a break,
#                                               on the charger or on battery, as the device is; it
#                                               ends when that changes
#   sh tools/linux/accept.sh report [--played ok|"what was wrong"]
#                                               P1 to P7: pass, fail or not measured, from the
#                                               newest run of each kind; --played keeps the
#                                               maintainer's word on the newest played run (P6:
#                                               play.sh start accept-played)
#
# A run measures what is installed and installs nothing. It waits while a game runs and ends none.
# Each command's folder is <out>/accept/<time>-<kind>/: conditions.txt, and runs.txt with one line
# a replay (kind, scene, number, the replay's folder; number 0 is not counted).
# PLUS and PLAY_OUT as in play.sh. --room is the room's temperature in degrees C.
# Exit: 0 the runs were made (whatever the verdicts); 1 a run could not be made; 2 usage.
set -eu
cd "$(dirname "$0")/../.."
PLUS=${PLUS:-banana}
OUT=${PLAY_OUT:-build/plus-runs}
export PLUS PLAY_OUT="$OUT"
O=/data/okarina
PLAY="sh tools/linux/play.sh"
WAIT_STEP=${ACCEPT_WAIT_STEP:-30}; WAIT_MAX=${ACCEPT_WAIT_MAX:-60}   # a running game: 60 x 30 s

err() { echo "accept: $*" >&2; exit "${2:-1}"; }
on() { ssh -o BatchMode=yes -o ConnectTimeout=10 "$PLUS" "$@"; }
# The scene's recording in <out>, and its window. The warm-up leaves out the boot, the title and
# the save's load; the window ends 5 s before the recording does, so no run is cut short in it.
scene() {
  case "$1" in
    kokiri) RUN=$OUT/20261213-165552-kokiri; WINDOW="--warmup 30 --measure 300" ;;  # 336 s
    hyrule) RUN=$OUT/20261213-170224-hyrule; WINDOW="--warmup 30 --measure 200" ;;  # 235 s
    boss) RUN=$OUT/20261213-170701-boss; WINDOW="--warmup 30 --measure 185" ;;      # 220 s
  esac
  [ -f "$RUN/recording/play.input" ] || err "no recording of $1 in $RUN (PLAY_OUT names the folder)" 2
}
installed() { printf '%s\n' "$1" | sed -n 's/^installed: //p'; }
# free: waits until no game runs; then the installed version must be the one this command began with.
free() {
  i=0
  while :; do
    st=$($PLAY status) || err "the device does not answer"
    case "$(printf '%s\n' "$st" | sed -n 's/^game running: //p')" in
      no) break ;;
      [0-9]*) ;;
      *) err "play.sh status does not say whether a game runs" ;;
    esac
    i=$((i + 1)); [ "$i" -le "$WAIT_MAX" ] || err "a game still runs after $((WAIT_STEP * WAIT_MAX)) s; not ended here"
    [ "$i" -gt 1 ] || echo "accept: a game runs on the device; waiting"
    sleep "$WAIT_STEP"
  done
  now=$(installed "$st")
  [ -n "$now" ] && [ "$now" != no ] || err "Okarina is not installed"
  [ -z "${VERSION:-}" ] || [ "$now" = "$VERSION" ] || err "the installed version changed from $VERSION to $now"
  VERSION=$now
}
# begin <kind>: the command's folder and its conditions.
begin() {
  free
  # shellcheck disable=SC2016
  state=$(on 'echo "kernel $(uname -r)"
echo "brightness $(cat /sys/class/backlight/*/brightness | tr "\n" " ")of $(cat /sys/class/backlight/*/max_brightness | tr "\n" " ")"
set -- $(head -n 1 /run/banana/mixer 2>/dev/null)
echo "volume $(for m in "Left ${2:-PCM}" "Right ${2:-PCM}" "${2:-PCM}"; do amixer -c "${1:-0}" sget "$m" 2>/dev/null; done | sed -n "s/.*\[\([0-9]*%\)\].*/\1/p" | tr "\n" " ")"
echo "charger $(cat /sys/class/power_supply/charger/online)"
echo "battery $(cat /sys/class/power_supply/battery/status) $(cat /sys/class/power_supply/battery/capacity) %"
echo "start-temp cpu $(cat /sys/class/thermal/thermal_zone0/temp) gpu $(cat /sys/class/thermal/thermal_zone1/temp)"') ||
    err "the device's state could not be read"
  case "$(printf '%s\n' "$state" | sed -n 's/^charger //p')" in
    1) POWER=charger ;;
    0) POWER=battery ;;
    *) err "the device does not say whether the charger is on" ;;
  esac
  kind=$1; [ "$kind" != heat ] || kind=heat-$POWER
  DIR=$OUT/accept/$(date +%Y%m%d-%H%M%S)-$kind
  mkdir -p "$DIR"
  { echo "version $VERSION"; printf '%s\n' "$state"; echo "power $POWER"
    if [ -n "$ROOM" ]; then echo "room $ROOM"; else echo "room not given"; fi; } >"$DIR/conditions.txt"
  : >"$DIR/runs.txt"
  echo "accept: $DIR ($VERSION, $POWER)"
}
# one <kind> <scene> <number> <tag>: one replay, its line in runs.txt and its verdict.
one() {
  scene "$2"
  # shellcheck disable=SC2086
  REPLAY_TAG=$4 $PLAY replay "$RUN" "accept-$1-$2-$3" --profile 1 --profile-off 1 $WINDOW >"$DIR/play.txt" 2>&1 ||
    { tail -n 5 "$DIR/play.txt" >&2; err "the replay $1 $2 $3 was not made"; }
  got=$(sed -n 's/^play: \(.*\/replays\/.*\)$/\1/p' "$DIR/play.txt" | tail -n 1)
  [ -n "$got" ] && [ -f "$got/okarina.log" ] || err "play.sh named no folder for $1 $2 $3 ($DIR/play.txt)"
  case "$1" in
    rate) rule=--plus-p1 ;;
    heat) rule=--plus-p2 ;;
    *) rule= ;;
  esac
  python3 tools/perf-attribute.py ${rule:+"$rule"} "$2" "$got/okarina.log" "$got/guest.log" >"$got/verdict.txt" 2>&1 || true
  echo "$1 $2 $3 $(basename "$got")" >>"$DIR/runs.txt"
  echo "$1 $2 $3: $(tail -n 1 "$got/verdict.txt")  ($got)"
}

cmd=${1:-}
[ $# -eq 0 ] || shift
ROOM=; SAID=
case "$cmd" in rate | first | heat | report) ;; *) sed -n '2,24p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;; esac
while [ $# -gt 0 ]; do
  [ $# -ge 2 ] || err "$1 needs a value" 2
  case "$cmd $1" in
    "rate --room" | "first --room" | "heat --room")
      case "$2" in '' | *[!0-9.]*) err "--room takes degrees C, not '$2'" 2 ;; esac
      ROOM=$2 ;;
    "report --played") [ -n "$2" ] || err "--played takes ok or what was wrong" 2; SAID=$2 ;;
    *) err "$cmd does not take $1" 2 ;;
  esac
  shift 2
done

case "$cmd" in
rate)
  for s in kokiri hyrule boss; do scene "$s"; done
  begin rate
  for s in kokiri hyrule boss; do
    for n in 0 1 2 3; do free; one rate "$s" "$n" accept; done
  done
  ;;
heat)
  for s in kokiri hyrule boss; do scene "$s"; done
  begin heat
  for n in 1 2; do
    for s in kokiri hyrule boss; do
      one heat "$s" "$n" accept
      # the charger as every memory line of the run saw it
      want=1; [ "$POWER" = charger ] || want=0
      if sed -n 's/^mem .* charger \([^ ]*\) .*/\1/p' "$OUT/replays/$(tail -n 1 "$DIR/runs.txt" | cut -d ' ' -f 4)/mem.txt" | grep -qvx "$want"; then
        echo "changed in $s $n" >"$DIR/power-changed"
        err "the charger was plugged or unplugged during $s $n: the chain does not count"
      fi
    done
  done
  free   # the version is still the same
  ;;
first)
  scene kokiri
  SHOT=${DRMSHOT:-build/linux-arm64/drmshot}
  if [ ! -x "$SHOT" ]; then
    mkdir -p "$(dirname "$SHOT")"
    podman run --rm --arch arm64 --security-opt label=disable -v "$PWD:/w" -w /w localhost/okarina-linux-arm64:12 \
      gcc -O2 -Wall -I/usr/include/libdrm -o "$SHOT" tools/linux/drmshot.c -ldrm || err "drmshot was not built ($SHOT)"
  fi
  begin first
  tag=accept-$(basename "$DIR")
  R=$O/replay/$tag
  # A code.elf in the folder keeps play.sh from seeding it with the player's warm caches.
  # shellcheck disable=SC2016
  on "sh -s -- $R" <<'EOF' || err "the empty folder $R was not made"
R=$1; O=/data/okarina
[ ! -e "$R" ] || { echo "accept: $R exists" >&2; exit 1; }
b=$("$O/okarina-import" id "$(ls /data/roms/3ds/*.cci /data/roms/3ds/*.3ds 2>/dev/null | head -n 1)" 2>/dev/null | cut -d ' ' -f 1)
[ -n "$b" ] && [ -f "$O/$b/code.elf" ] || { echo "accept: no game folder for the dump" >&2; exit 1; }
mkdir -p "$R/shots" && cp "$O/$b/code.elf" "$R/code.elf" && sync
EOF
  scp -q -o BatchMode=yes "$SHOT" "$PLUS:$R/drmshot"
  # Beside the replay: the uptime at the game's start and at its first frame, the panels every 15 s.
  # By pidof: play.sh looks for a game with pgrep -f and would take a pgrep with the same words here
  # for one (it did on 2026-12-15), and this loop would take play.sh's.
  # shellcheck disable=SC2016
  on "sh -s -- $R" >"$DIR/wait.txt" 2>&1 <<'EOF' &
R=$1; i=0; g=
while [ -z "$g" ] && [ "$i" -lt 180 ]; do g=$(pidof okarina-linux | cut -d ' ' -f 1); i=$((i + 1)); sleep 1; done
[ -n "$g" ] || { echo "no game seen"; exit 1; }
echo "game $(cut -d ' ' -f 1 /proc/uptime)"
l=$(ls -1t /data/okarina/logs/okarina-*.log | head -n 1); i=0
while kill -0 "$g" 2>/dev/null && ! grep -q '^first frame shown' "$l"; do
  i=$((i + 1))
  case $((i % 15)) in 8) u=$(cut -d ' ' -f 1 /proc/uptime); "$R/drmshot" "$R/shots/$i" | sed "s/^/shot $i at $u: /" ;; esac
  sleep 1
done
grep -q '^first frame shown' "$l" && echo "frame $(cut -d ' ' -f 1 /proc/uptime)"
EOF
  watch=$!
  one first kokiri 1 "$tag"
  wait "$watch" || echo "accept: the watcher of the wait failed ($DIR/wait.txt)" >&2
  on "tar -cf - -C $R/shots ." | tar -xf - -C "$DIR" || echo "accept: the panel captures did not arrive" >&2
  echo "accept: look at $DIR/*.ppm, then: echo yes >$DIR/text-seen.txt (or no)"
  ;;
report)
  if [ -n "$SAID" ]; then
    d=$(ls -d "$OUT"/*-accept-played 2>/dev/null | tail -n 1)
    [ -n "$d" ] || err "no played run (sh tools/linux/play.sh start accept-played)"
    printf '%s\n' "$SAID" >"$d/said.txt"
  fi
  exec python3 tools/linux/accept.py "$OUT"
  ;;
esac
echo "accept: done: $DIR"
