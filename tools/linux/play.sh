#!/bin/sh
# play — Okarina on the RG DS Plus, driven from the host over SSH: install the package, swap the
# save, start a played run and bring its recording home.
#
#   sh tools/linux/play.sh status              what is installed, the saves, the recordings
#   sh tools/linux/play.sh install             build/linux-release/Okarina.sh (tools/linux/package.sh)
#                                              into roms/3ds and started through the menu; the
#                                              panels then ask for A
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
printf "%s\n" "$SHELF/Okarina.sh" >/run/banana/launch.tmp && mv /run/banana/launch.tmp /run/banana/launch
' "$sum"
  echo "play: Okarina.sh is on the shelf and started. On the device: read the panels, press A."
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
  n=0; g=
  while [ "$n" -lt 60 ]; do
    g=$(dev 'game; true')
    [ -n "$g" ] && break
    sleep 2; n=$((n + 1))
  done
  if [ -z "$g" ]; then
    dev 'tail -n 4 /data/banana/logs/banana-ui.log; l=$(ls -1t "$O"/logs/okarina-*.log 2>/dev/null | head -n 1); [ -n "$l" ] && tail -n 5 "$l"'
    err "the game did not start within 2 minutes"
  fi
  mkdir -p "$OUT/.running"
  echo "play: the game runs (pid $g). Play; hold the home key 1.5 s to end. A memory line every 10 s:"
  # One connection for the whole run; when it breaks, the game goes on and fetch still works.
  dev '
G=$1
while kill -0 "$G" 2>/dev/null; do
  q=$(pgrep -f libguest.so | head -n 1)
  echo "mem $(cut -d " " -f 1 /proc/uptime) avail $(sed -n "s/^MemAvailable: *\([0-9]*\).*/\1/p" /proc/meminfo) free $(sed -n "s/^MemFree: *\([0-9]*\).*/\1/p" /proc/meminfo) shmem $(sed -n "s/^Shmem: *\([0-9]*\).*/\1/p" /proc/meminfo) cmafree $(sed -n "s/^CmaFree: *\([0-9]*\).*/\1/p" /proc/meminfo) app-rss $(sed -n "s/^VmRSS:[^0-9]*\([0-9]*\).*/\1/p" /proc/$G/status 2>/dev/null) guest-rss $(sed -n "s/^VmRSS:[^0-9]*\([0-9]*\).*/\1/p" /proc/${q:-0}/status 2>/dev/null) temp $(cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null) gpu $(cat /sys/class/devfreq/*gpu*/governor 2>/dev/null) $(cat /sys/class/devfreq/*gpu*/cur_freq 2>/dev/null) cpu $(cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor 2>/dev/null) $(cat /sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq 2>/dev/null)"
  sleep 10
done
' "$g" | tee "$OUT/.running/mem.txt" || echo "play: the connection broke; the game goes on (play.sh fetch $name when it has ended)"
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
  grep -E '^(END |pica: STOP|MESA: error|okarina: exit|okarina-linux: )' "$dst/okarina.log" | cut -c1-260 | sed 's/^/  /'
  echo "  shader lines: $(grep -c '^shader' "$dst/okarina.log" || true), AUDIO lines: $(grep -c '^AUDIO' "$dst/okarina.log" || true)"
  if [ -s "$dst/mem.txt" ]; then
    awk '$1 == "mem" { n++; a = $4; r = $12; s = $8; if (n == 1) { a0 = a; r0 = r; s0 = s; amin = a } if (a < amin) amin = a; if (r > rmax) rmax = r }
         END { if (n) printf "  memory over %d samples: available %d -> %d MB (lowest %d), app %d -> %d MB (highest %d), shmem %d -> %d MB\n", n, a0/1024, a/1024, amin/1024, r0/1024, r/1024, rmax/1024, s0/1024, s/1024 }' "$dst/mem.txt"
  fi
  ;;
*)
  sed -n '2,19p' "$0" | sed 's/^# \{0,1\}//'
  exit 2
  ;;
esac
