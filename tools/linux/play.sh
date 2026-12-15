#!/bin/sh
# play — Okarina on the RG DS Plus, driven from the host over SSH: install the package, swap the
# save, start a played run and bring its recording home.
#
#   sh tools/linux/play.sh status              what is installed, the saves, the recordings
#   sh tools/linux/play.sh install             build/linux-release/Okarina.sh (tools/linux/package.sh)
#                                              into roms/3ds and run there over SSH: the programs
#                                              are unpacked as a player's start unpacks them, with
#                                              no text on the panels and no key asked for
#   sh tools/linux/play.sh install --menu      the same file started through the menu, as a
#                                              player starts it; the panels then ask for A
#   sh tools/linux/play.sh save <dir>          the device's save is kept (on the device under
#                                              /data/okarina/save-backups/<time>/ and on the host
#                                              under <out>/saves/<time>/), then <dir>'s save0N.bin
#                                              and system.dat become the game's save
#   sh tools/linux/play.sh save --empty        the same, and the game starts without a save
#   sh tools/linux/play.sh save --restore <time>   a kept save back in place
#   sh tools/linux/play.sh start <name>        the game started as the player starts it, a memory
#                                              line every 10 s while it runs; when it has ended
#                                              (home key held 1.5 s), fetch
#   sh tools/linux/play.sh fetch <name>        the newest recording, the run's logs and a summary
#                                              into <out>/<recording's time>-<name>/
#   sh tools/linux/play.sh replay <run> <name> [options]
#                                              <run>'s recording (a folder fetch made) played
#                                              again by the game itself, with okarina-linux's
#                                              [options] added (an A/B: --lever 56); the log, the
#                                              memory lines and a summary into
#                                              <out>/replays/<time>-<name>/. It runs in a folder of
#                                              its own, /data/okarina/replay/<tag> (REPLAY_TAG,
#                                              default base), seeded once with the game's code.elf
#                                              and shader caches: the player's folder is not
#                                              touched. The options go to the game through
#                                              /data/okarina/next-run.txt, which run.sh reads for
#                                              one start.
#   sh tools/linux/play.sh state <state> <save> <name> [options]
#                                              the game started from the savestate folder <state>
#                                              (guest.bin, renderer.bin: tools/room-state.py make,
#                                              tools/boss.py) with a fresh copy of <save>'s
#                                              save0N.bin and system.dat; played as after start,
#                                              the log, the memory lines and a summary into
#                                              <out>/<tag>/<time>-<name>/ (no recording: a run from
#                                              a state makes none). It runs in
#                                              /data/okarina/replay/<tag> as replay does (REPLAY_TAG,
#                                              default boss); the state is that folder's slot 1, so
#                                              the in-game menu's load of slot 1 starts it again. A
#                                              save the player made there into slot 1 is replaced.
#
# Nothing here stops the menu or a game. A game is started the way BananaOS's own apps start one:
# the game's path written into /run/banana/launch, which the menu reads (its log then says
# "launch ..." or "launch file: no game at ..."; seen on BananaOS 0.7.0, 2026-12-13). So a run
# gets the shelf's clock profile, pick.sh and run.sh exactly as from the menu.
#
# PLUS=<ssh host> (default banana), PLAY_OUT=<dir> (default build/plus-runs; game data, never in
# git), DUMP=<path on the device> (default: the one .cci or .3ds in /data/roms/3ds).
# Exit: 0 done; 1 the device refused or the run did not start; 2 usage or a missing file.
set -eu
cd "$(dirname "$0")/../.."
PLUS=${PLUS:-banana}
OUT=${PLAY_OUT:-build/plus-runs}
O=/data/okarina
SHELF=/data/roms/3ds
PKG=build/linux-release/Okarina.sh

err() { echo "play: $*" >&2; exit "${2:-1}"; }
# dev <script> [args]: a script for the device's sh, the helpers below before it.
dev() {
  script=$1; shift
  ssh -o BatchMode=yes -o ConnectTimeout=10 "$PLUS" sh -s -- "$@" <<EOF
O=$O; SHELF=$SHELF; DUMP='${DUMP:-}'
dump() { if [ -n "\$DUMP" ]; then echo "\$DUMP"; else ls "\$SHELF"/*.cci "\$SHELF"/*.3ds 2>/dev/null | head -n 1; fi; }
# The game's folder: the build okarina-import names for the dump, else the one folder with a code.elf.
build() {
  d=\$(dump); b=
  [ -x "\$O/okarina-import" ] && [ -n "\$d" ] && b=\$("\$O/okarina-import" id "\$d" 2>/dev/null | cut -d ' ' -f 1)
  if [ -n "\$b" ]; then echo "\$O/\$b"; else ls -d "\$O"/*/code.elf 2>/dev/null | head -n 1 | sed 's:/code.elf\$::'; fi
}
game() { pgrep -f 'okarina-linux --files' | head -n 1; }
$script
EOF
}
stamp() { date +%Y%m%d-%H%M%S; }
# The device's loop while game $1 runs: a memory line every 10 s. $2, when given, is the longest
# the run may take in seconds; after it the game (started here) gets SIGTERM. summary reads the
# line by fixed columns, tools/linux/accept.py by the names: a new field goes to the line's end,
# and v() gives it a value without a space always (- when the device has none).
SAMPLER='
v() { x=$(cat "$1" 2>/dev/null | tr " " "_"); echo "${x:--}"; }
G=$1; MAX=${2:-0}; T=0
while kill -0 "$G" 2>/dev/null; do
  q=$(pgrep -f libguest.so | head -n 1)
  echo "mem $(cut -d " " -f 1 /proc/uptime) avail $(sed -n "s/^MemAvailable: *\([0-9]*\).*/\1/p" /proc/meminfo) free $(sed -n "s/^MemFree: *\([0-9]*\).*/\1/p" /proc/meminfo) shmem $(sed -n "s/^Shmem: *\([0-9]*\).*/\1/p" /proc/meminfo) cmafree $(sed -n "s/^CmaFree: *\([0-9]*\).*/\1/p" /proc/meminfo) app-rss $(sed -n "s/^VmRSS:[^0-9]*\([0-9]*\).*/\1/p" /proc/$G/status 2>/dev/null) guest-rss $(sed -n "s/^VmRSS:[^0-9]*\([0-9]*\).*/\1/p" /proc/${q:-0}/status 2>/dev/null) temp $(cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null) gpu $(cat /sys/class/devfreq/*gpu*/governor 2>/dev/null) $(cat /sys/class/devfreq/*gpu*/cur_freq 2>/dev/null) cpu $(cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor 2>/dev/null) $(cat /sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq 2>/dev/null) gputemp $(v /sys/class/thermal/thermal_zone1/temp) cool $(v /sys/class/thermal/cooling_device0/cur_state) $(v /sys/class/thermal/cooling_device1/cur_state) cpumax $(v /sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq) gpumax $(v /sys/class/devfreq/*gpu*/max_freq) bat $(v /sys/class/power_supply/battery/status) $(v /sys/class/power_supply/battery/capacity) $(v /sys/class/power_supply/battery/current_avg) $(v /sys/class/power_supply/battery/voltage_avg) charger $(v /sys/class/power_supply/charger/online) light $(v /sys/class/backlight/backlight0/brightness) $(v /sys/class/backlight/backlight1/brightness)"
  sleep 10; T=$((T + 10))
  if [ "$MAX" -gt 0 ] && [ "$T" -ge "$MAX" ]; then echo "play: longer than $MAX s: ended" >&2; kill "$G"; break; fi
done
'
# A replay's or a state's folder on the device, $1: no game may run; made once with the game's
# code.elf and shader caches. $B is the player's folder, only read.
PREPARE='
g=$(game); [ -z "$g" ] || { echo "play: a game is running (pid $g); end it first" >&2; exit 1; }
[ -x "$O/okarina-linux" ] || { echo "play: Okarina is not installed (play.sh install)" >&2; exit 1; }
B=$(build); [ -n "$B" ] || { echo "play: no game folder under $O yet" >&2; exit 1; }
R=$1; mkdir -p "$R"
if [ ! -f "$R/code.elf" ]; then
  cp "$B/code.elf" "$R/code.elf.part" && mv "$R/code.elf.part" "$R/code.elf"
  for c in shader-cache mesa-cache; do [ -d "$B/$c" ] && cp -r "$B/$c" "$R/$c"; done
  chmod 700 "$R/shader-cache" 2>/dev/null
  sync; echo "play: $R seeded from $B ($(ls "$R/shader-cache" 2>/dev/null | wc -l) shader files)"
fi
'
# wait_game: waits up to 2 minutes for a game on the device; g is its pid, or empty.
wait_game() {
  n=0; g=
  while [ "$n" -lt 60 ]; do
    g=$(dev 'game; true')
    [ -n "$g" ] && break
    sleep 2; n=$((n + 1))
  done
}
# summary <dir>: the run's verdict lines, its speed and its memory from <dir>/okarina.log and mem.txt.
summary() {
  grep -E '^(END |pica: STOP|MESA: error|okarina: exit|okarina-linux: |Killed)' "$1/okarina.log" | cut -c1-260 | sed 's/^/  /'
  echo "  shader pairs loaded before play: $(sed -n 's/^shader preload: \([0-9]* of [0-9]*\) listed.*/\1/p' "$1/okarina.log" | tail -n 1); loaded in play $(grep -c '^shader binary load in play' "$1/okarina.log" || true), linked in play $(grep -c '^shader pair linked' "$1/okarina.log" || true)"
  # the game's speed: audio frames a second per 10 s, 200 is real time
  sed -n 's/^AUDIO at \([0-9]*\) s: read [0-9]* (\([0-9.]*\) a second.*underruns \([0-9]*\).*/\1 \2 \3/p' "$1/okarina.log" |
    awk 'NR > 1 { n++; if ($2 < 190) slow++; if (min == 0 || $2 < min) min = $2; sum += $2 } { u = $3 }
         END { if (n) printf "  speed after the first 10 s: mean %.0f %% of real time, lowest %.0f %%, %d of %d ten-second windows under 95 %%; underruns %d\n", sum / n / 2.04, min / 2.04, slow, n, u }'
  if [ -s "$1/mem.txt" ]; then
    awk '$1 == "mem" && $12 != "guest-rss" { n++; a = $4; r = $12; s = $8; if (n == 1) { a0 = a; r0 = r; s0 = s; amin = a } if (a < amin) amin = a; if (r > rmax) rmax = r }
         END { if (n) printf "  memory over %d samples: available %d -> %d MB (lowest %d), app %d -> %d MB (highest %d), shmem %d -> %d MB\n", n, a0/1024, a/1024, amin/1024, r0/1024, r/1024, rmax/1024, s0/1024, s/1024 }' "$1/mem.txt"
  fi
}

cmd=${1:-}
[ $# -gt 0 ] && shift
case "$cmd" in
status)
  [ -f "$PKG" ] && echo "host package: $(sed -n "s/^VERSION='\(.*\)'$/\1/p" "$PKG" | head -n 1)" || echo "host package: none ($PKG; sh tools/linux/package.sh)"
  dev '
echo "installed: $(cat "$O/VERSION" 2>/dev/null || echo no)"
echo "shelf: $(ls "$SHELF" | tr "\n" ";")"
B=$(build); echo "game folder: ${B:-none}"
[ -n "$B" ] && { echo "save:"; ls -l "$B/save/savedata" 2>/dev/null | sed 1d | sed "s/^/  /"; echo "recordings: $(ls "$B/recordings" 2>/dev/null | tr "\n" " ")"; }
echo "kept saves: $(ls "$O/save-backups" 2>/dev/null | tr "\n" " ")"
g=$(game); echo "game running: ${g:-no}"
echo "memory: $(sed -n "s/^MemAvailable: *//p" /proc/meminfo) available, $(sed -n "s/^CmaFree: *//p" /proc/meminfo) CMA free; card: $(df -h /data | sed -n "2s/  */ /gp")"
'
  ;;
install)
  [ -f "$PKG" ] || err "no $PKG (sh tools/linux/package.sh)" 2
  want=$(sed -n "s/^VERSION='\(.*\)'$/\1/p" "$PKG" | head -n 1)
  sum=$(sha256sum "$PKG" | cut -d ' ' -f 1)
  have=$(dev 'cat "$O/VERSION" 2>/dev/null; true')
  if [ "$have" = "$want" ]; then echo "play: $want is installed already"; exit 0; fi
  dev 'g=$(game); [ -z "$g" ] || { echo "play: a game is running (pid $g); end it first" >&2; exit 1; }'
  scp -q -o BatchMode=yes "$PKG" "$PLUS:$SHELF/Okarina.sh.part"
  dev '
[ "$(sha256sum "$SHELF/Okarina.sh.part" | cut -d " " -f 1)" = "$1" ] || { rm -f "$SHELF/Okarina.sh.part"; echo "play: the copy on the card differs from the package" >&2; exit 1; }
mv -f "$SHELF/Okarina.sh.part" "$SHELF/Okarina.sh" && sync
if [ "$2" = --menu ]; then
  printf "%s\n" "$SHELF/Okarina.sh" >/run/banana/launch.tmp && mv /run/banana/launch.tmp /run/banana/launch
else
  # OKARINA_SAY names the program that shows the text on the panels; with no such file nothing is
  # shown and no key is asked for (Okarina.sh, say)
  OKARINA_SAY=/data/okarina/.no-panels sh "$SHELF/Okarina.sh" >/dev/null 2>&1 || echo "play: Okarina.sh exited $?" >&2
fi
' "$sum" "${1:-}"
  [ "${1:-}" = --menu ] && echo "play: Okarina.sh is on the shelf and started. On the device: read the panels, press A."
  n=0
  while [ "$n" -lt 90 ]; do
    have=$(dev 'cat "$O/VERSION" 2>/dev/null; true')
    [ "$have" = "$want" ] && break
    sleep 2; n=$((n + 1))
  done
  dev 'tail -n 2 "$O/logs/install.log" 2>/dev/null; tail -n 2 /data/banana/logs/banana-ui.log'
  [ "$have" = "$want" ] || err "after 3 minutes the device has [$have], not [$want]"
  echo "play: installed $want"
  ;;
save)
  what=${1:-}
  [ -n "$what" ] || err "save <dir> | --empty | --restore <time>" 2
  t=$(stamp)
  if [ "$what" = --restore ]; then
    [ -n "${2:-}" ] || err "save --restore <time> (status lists the kept saves)" 2
  elif [ "$what" != --empty ]; then
    [ -d "$what" ] || err "no folder $what" 2
    ls "$what"/save0?.bin >/dev/null 2>&1 || err "$what holds no save0N.bin" 2
  fi
  # 1. keep what is there, on the device and on the host
  dev '
g=$(game); [ -z "$g" ] || { echo "play: a game is running (pid $g); end it first" >&2; exit 1; }
B=$(build); [ -n "$B" ] || { echo "play: no game folder under $O yet (start the game once)" >&2; exit 1; }
mkdir -p "$O/save-backups/$1" "$B/save/savedata" && cp -r "$B/save/." "$O/save-backups/$1/" && sync
echo "play: kept $O/save-backups/$1: $(ls "$O/save-backups/$1/savedata" | tr "\n" " ")"
' "$t"
  mkdir -p "$OUT/saves/$t"
  ssh -o BatchMode=yes "$PLUS" "tar -cf - -C $O/save-backups/$t ." | tar -xf - -C "$OUT/saves/$t"
  echo "play: kept $OUT/saves/$t"
  # 2. the new set
  case "$what" in
  --empty)
    dev 'B=$(build); rm -f "$B"/save/savedata/save0?.bin "$B/save/savedata/system.dat"; sync; echo "play: the game has no save now"' ;;
  --restore)
    dev '
B=$(build); S="$O/save-backups/$1/savedata"
[ -d "$S" ] || { echo "play: no kept save $1" >&2; exit 1; }
rm -f "$B"/save/savedata/save0?.bin "$B/save/savedata/system.dat"
cp "$S"/* "$B/save/savedata/" 2>/dev/null; sync
echo "play: save $1 is back: $(ls "$B/save/savedata" | tr "\n" " ")"
' "$2" ;;
  *)
    files=$(cd "$what" && ls save0?.bin system.dat 2>/dev/null | tr '\n' ' ')
    # dev reads its script from stdin, so the files go in a second step
    ssh -o BatchMode=yes "$PLUS" "mkdir -p $O/.play-in && rm -f $O/.play-in/*"
    # shellcheck disable=SC2086
    tar -cf - -C "$what" $files | ssh -o BatchMode=yes "$PLUS" "tar -xf - -C $O/.play-in"
    dev '
B=$(build); rm -f "$B"/save/savedata/save0?.bin "$B/save/savedata/system.dat"
cp "$O"/.play-in/* "$B/save/savedata/" && rm -rf "$O/.play-in" && sync
echo "play: the save is now: $(ls -l "$B/save/savedata" | sed 1d | awk "{print \$NF \" \" \$5}" | tr "\n" ";")"
' ;;
  esac
  ;;
start)
  name=${1:-}
  [ -n "$name" ] || err "start <name>" 2
  case "$name" in *[!A-Za-z0-9._-]*) err "the name takes letters, digits, . _ - only" 2 ;; esac
  dev '
g=$(game); [ -z "$g" ] || { echo "play: a game is running already (pid $g)" >&2; exit 1; }
[ -f "$O/pick.sh" ] || { echo "play: Okarina is not installed (play.sh install)" >&2; exit 1; }
d=$(dump); [ -f "$d" ] || { echo "play: no .cci or .3ds in $SHELF" >&2; exit 1; }
printf "%s\n" "$d" >/run/banana/launch.tmp && mv /run/banana/launch.tmp /run/banana/launch
echo "play: asked the menu for $d"
'
  wait_game
  if [ -z "$g" ]; then
    dev 'tail -n 4 /data/banana/logs/banana-ui.log; l=$(ls -1t "$O"/logs/okarina-*.log 2>/dev/null | head -n 1); [ -n "$l" ] && tail -n 5 "$l"'
    err "the game did not start within 2 minutes"
  fi
  mkdir -p "$OUT/.running"
  echo "play: the game runs (pid $g). Play; hold the home key 1.5 s to end. A memory line every 10 s:"
  # One connection for the whole run; when it breaks, the game goes on and fetch still works.
  dev "$SAMPLER" "$g" | tee "$OUT/.running/mem.txt" || echo "play: the connection broke; the game goes on (play.sh fetch $name when it has ended)"
  if [ -n "$(dev 'game; true')" ]; then
    echo "play: the game still runs; sh tools/linux/play.sh fetch $name when it has ended"
    exit 0
  fi
  sleep 2
  exec sh tools/linux/play.sh fetch "$name"
  ;;
fetch)
  name=${1:-}
  [ -n "$name" ] || err "fetch <name>" 2
  case "$name" in *[!A-Za-z0-9._-]*) err "the name takes letters, digits, . _ - only" 2 ;; esac
  rec=$(dev 'B=$(build); ls -1 "$B/recordings" 2>/dev/null | tail -n 1')
  [ -n "$rec" ] || err "no recording on the device"
  dst=$OUT/$rec-$name
  mkdir -p "$dst/recording"
  B=$(dev 'build')
  ssh -o BatchMode=yes "$PLUS" "tar -cf - -C '$B/recordings/$rec' ." | tar -xf - -C "$dst/recording"
  dev '
B=$(build)
l=$(ls -1t "$O"/logs/okarina-*.log 2>/dev/null | head -n 1); [ -n "$l" ] && cat "$l"
' >"$dst/okarina.log"
  dev 'B=$(build); l=$(ls -1t "$B"/logs/*.txt 2>/dev/null | head -n 1); [ -n "$l" ] && cat "$l"; true' >"$dst/end-log.txt"
  dev 'cat "$O/VERSION" 2>/dev/null; uname -r; tail -n 20 /data/banana/logs/banana-ui.log; dmesg 2>/dev/null | tail -n 30' >"$dst/device.txt"
  [ -f "$OUT/.running/mem.txt" ] && mv "$OUT/.running/mem.txt" "$dst/mem.txt"
  echo "play: $dst"
  echo "  recording: $(ls "$dst/recording" | tr '\n' ' ') (play.input $(wc -c <"$dst/recording/play.input" 2>/dev/null || echo 0) bytes)"
  echo "  start: $(sed -n '1p' "$dst/okarina.log" | cut -c1-60)"
  summary "$dst"
  ;;
replay)
  run=${1:-}; name=${2:-}
  [ -n "$run" ] && [ -n "$name" ] || err "replay <run> <name> [okarina-linux options]" 2
  shift 2
  args=$*
  case "$name" in *[!A-Za-z0-9._-]*) err "the name takes letters, digits, . _ - only" 2 ;; esac
  case "$args" in *[!A-Za-z0-9\ ._:-]*) err "the options take letters, digits, space . _ : - only" 2 ;; esac
  tag=${REPLAY_TAG:-base}
  case "$tag" in *[!A-Za-z0-9._-]*) err "REPLAY_TAG takes letters, digits, . _ - only" 2 ;; esac
  in=$run/recording/play.input
  [ -f "$in" ] && [ -d "$run/recording/save" ] || err "no recording/play.input and recording/save in $run" 2
  frames=$(sed -n 's/^# end at frame \([0-9]*\)$/\1/p' "$in" | tail -n 1)
  [ -n "$frames" ] || err "$in has no '# end at frame N' line (the run did not end by itself)" 2
  R=$O/replay/$tag
  dev "$PREPARE"'
rm -rf "$R/replay-save" "$R/play.input"; mkdir -p "$R/replay-save"
' "$R"
  tar -cf - -C "$run/recording/save" . | ssh -o BatchMode=yes "$PLUS" "tar -xf - -C $R/replay-save"
  scp -q -o BatchMode=yes "$in" "$PLUS:$R/play.input"
  dev '
grep -q next-run.txt "$O/run.sh" || { echo "play: the installed run.sh reads no next-run.txt (install the current package)" >&2; exit 1; }
d=$(dump); [ -f "$d" ] || { echo "play: no .cci or .3ds in $SHELF" >&2; exit 1; }
R=$1; F=$2; shift 2   # the options arrive as words of their own (ssh joins, the shell splits)
echo "--files $R --save replay-save --input play.input --frames $F $*" >"$O/next-run.txt" && sync
printf "%s\n" "$d" >/run/banana/launch.tmp && mv /run/banana/launch.tmp /run/banana/launch
' "$R" "$frames" "$args"
  echo "play: replay of $frames frames asked of the menu${args:+, with $args}"
  wait_game
  dst=$OUT/replays/$(stamp)-$name
  mkdir -p "$dst"
  if [ -z "$g" ]; then
    dev 'rm -f "$O/next-run.txt"; tail -n 4 /data/banana/logs/banana-ui.log'
    err "the replay did not start within 2 minutes"
  fi
  dev "$SAMPLER" "$g" $((frames / 20 + 300)) | tee "$dst/mem.txt" || echo "play: the connection broke"
  sleep 2
  dev 'l=$(ls -1t "$O"/logs/okarina-*.log 2>/dev/null | head -n 1); [ -n "$l" ] && cat "$l"' >"$dst/okarina.log"
  dev 'cat "$1/guest.log" 2>/dev/null; true' "$R" >"$dst/guest.log"
  dev 'tail -n 6 /data/banana/logs/banana-ui.log; dmesg 2>/dev/null | grep -i -E "out of memory|oom-kill" | tail -n 3; true' >"$dst/device.txt"
  printf '%s\n' "run $run" "options $args" "tag $tag" "frames $frames" >"$dst/replay.txt"
  echo "play: $dst"
  summary "$dst"
  ;;
state)
  state=${1:-}; save=${2:-}; name=${3:-}
  [ -n "$state" ] && [ -n "$save" ] && [ -n "$name" ] || err "state <state> <save> <name> [okarina-linux options]" 2
  shift 3
  args=$*
  case "$name" in *[!A-Za-z0-9._-]*) err "the name takes letters, digits, . _ - only" 2 ;; esac
  case "$args" in *[!A-Za-z0-9\ ._:-]*) err "the options take letters, digits, space . _ : - only" 2 ;; esac
  tag=${REPLAY_TAG:-boss}
  case "$tag" in *[!A-Za-z0-9._-]*) err "REPLAY_TAG takes letters, digits, . _ - only" 2 ;; esac
  [ -f "$state/guest.bin" ] && [ -f "$state/renderer.bin" ] || err "$state holds no guest.bin and renderer.bin" 2
  ls "$save"/save0?.bin >/dev/null 2>&1 || err "$save holds no save0N.bin" 2
  R=$O/replay/$tag
  want=$(cat "$state/guest.bin" "$state/renderer.bin" | sha256sum | cut -d ' ' -f 1)
  # The state that is there is hashed each time: the player can save over slot 1 from the menu.
  dev "$PREPARE"'
cmp -s "$B/code.elf" "$R/code.elf" || { cp "$B/code.elf" "$R/code.elf.part" && mv "$R/code.elf.part" "$R/code.elf"; }
rm -rf "$R/state-save" "$R/states/in"; mkdir -p "$R/state-save/savedata" "$R/states"
' "$R"
  have=$(dev 'cat "$1/states/slot1/guest.bin" "$1/states/slot1/renderer.bin" 2>/dev/null | sha256sum | cut -d " " -f 1' "$R")
  if [ "$have" != "$want" ]; then
    echo "play: copying the state ($(du -sm "$state" | cut -f 1) MB)"
    tar -czf - -C "$state" . | ssh -o BatchMode=yes "$PLUS" "mkdir -p $R/states/in && tar -xzf - -C $R/states/in"
    dev '
S="$1/states"
[ "$(cat "$S/in/guest.bin" "$S/in/renderer.bin" | sha256sum | cut -d " " -f 1)" = "$2" ] || { rm -rf "$S/in"; echo "play: the state on the card differs from the host'"'"'s" >&2; exit 1; }
rm -rf "$S/slot1" && mv "$S/in" "$S/slot1" && sync
' "$R" "$want"
  fi
  # shellcheck disable=SC2046
  tar -cf - -C "$save" $(cd "$save" && ls save0?.bin system.dat 2>/dev/null) |
    ssh -o BatchMode=yes "$PLUS" "tar -xf - -C $R/state-save/savedata"
  dev '
grep -q next-run.txt "$O/run.sh" || { echo "play: the installed run.sh reads no next-run.txt (install the current package)" >&2; exit 1; }
d=$(dump); [ -f "$d" ] || { echo "play: no .cci or .3ds in $SHELF" >&2; exit 1; }
R=$1; shift
echo "--files $R --save state-save --state slot1 $*" >"$O/next-run.txt" && sync
printf "%s\n" "$d" >/run/banana/launch.tmp && mv /run/banana/launch.tmp /run/banana/launch
' "$R" "$args"
  echo "play: $name asked of the menu${args:+, with $args}"
  wait_game
  dst=$OUT/$tag/$(stamp)-$name
  mkdir -p "$dst"
  if [ -z "$g" ]; then
    dev 'rm -f "$O/next-run.txt"; tail -n 4 /data/banana/logs/banana-ui.log'
    err "the game did not start within 2 minutes"
  fi
  echo "play: the game runs (pid $g). Play; hold the home key 1.5 s to end. Slot 1 of the in-game menu starts it again."
  dev "$SAMPLER" "$g" | tee "$dst/mem.txt" || echo "play: the connection broke"
  if [ -n "$(dev 'game; true')" ]; then
    echo "play: the game still runs; its log stays in $O/logs on the device"
    exit 0
  fi
  sleep 2
  dev 'l=$(ls -1t "$O"/logs/okarina-*.log 2>/dev/null | head -n 1); [ -n "$l" ] && cat "$l"' >"$dst/okarina.log"
  dev 'cat "$1/guest.log" 2>/dev/null; true' "$R" >"$dst/guest.log"
  printf '%s\n' "state $state $want" "save $save" "options $args" "tag $tag" >"$dst/state.txt"
  echo "play: $dst"
  grep -a -E 'state: load refused|^FAIL |guest: (STOP|FAIL)' "$dst/okarina.log" "$dst/guest.log" | cut -c1-260 | sed 's/^/  /' || true
  summary "$dst"
  ;;
*)
  sed -n '2,46p' "$0" | sed 's/^# \{0,1\}//'
  exit 2
  ;;
esac
