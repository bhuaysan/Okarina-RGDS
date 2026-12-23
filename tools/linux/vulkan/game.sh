#!/bin/sh
# Launch via a temporary 3DS shelf entry. All writes stay in the test tree.
set -eu
cd /data/okarina/replay/vk21/sequence
R=/data/okarina/replay/vk21/game
tag=${1:?trial name}
shift
test -x "$R/$tag/okarina-linux"
exec >"$R/$tag/progress.log" 2>&1
rom=
for file in /data/roms/3ds/*.cci; do
  test -f "$file" && test -z "$rom"
  rom=$file
done
test -n "$rom"
export MESA_SHADER_CACHE_DIR="$R/mesa-cache" XDG_CACHE_HOME="$R" XDG_RUNTIME_DIR="$R"
export LD_LIBRARY_PATH="$PWD/live-libs" VK_DRIVER_FILES="$PWD/live-libs/pan.json"
export PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1
unset LATE_FIGHT LIST_AHEAD HISTORY_AHEAD QUAD_BLOCKS SHORT_AHEAD SPAN_TRACE FLOW_TRACE RESERVE_WAKE STEP_WAKE TEXTURE_PAGES STATE_TABLE FULL_FIGHT INITIALIZED_BUSY PACE_RESERVE VECTOR_BLOCKS DIRECT_RECORD PRIME_AUDIO STAGE_MESH REUSE_STATE QUICK_STORE ANCHOR_MESH PROBE_CEILING HALF_PERIOD ROLLING_BUDGET PIN_PAIR PARTS CPU_HEADROOM RECORD_AHEAD STABLE_MESH PASS_TIMES LOWER_CACHE GUARDED_FLOOR SHARP_ONLY DIRECT_PANEL PANEL_LEAD BOSS_PATTERN SHORT_RESERVE DEFER_IDLE RELEASE_EARLY READY_ONLY FIXED_SPACING KEEP_CHANGED OVERLAP DMA_RGBA DMA_SYNC VERIFY DUAL_SCREEN SUBMIT_FIRST VS_BENCH
sample() {
  local_limit=0
  if test -n "${FULL_FIGHT:-}"; then
    read -r local_limit </sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq
  fi
  echo "$1 $(cat /sys/class/devfreq/*gpu*/governor /sys/class/devfreq/*gpu*/cur_freq /sys/class/thermal/thermal_zone0/temp /sys/class/thermal/cooling_device*/cur_state | tr '\n' ' ') $(grep MemAvailable /proc/meminfo) cpu_limit_khz $local_limit"
}
trial() (
  name=$1
  dir="$R/$tag/$name"
  mkdir "$dir"
  save="save-$tag-$name"
  mkdir "$R/$save"
  state=boss
  last=10079
  measure=12
  case "$name" in *fight*)
    export FULL_FIGHT=1
    state=encounter
    last=16935
    measure=240
    cd "$R/$tag/sequence"
    ;;
  esac
  case "$name" in *latefight*)
    export LATE_FIGHT=1
    state=late15301
    measure=35
    ;;
  esac
  case "$name" in *flow*) export FLOW_TRACE=1 ;; esac
  case "$name" in *span*) export SPAN_TRACE=1 ;; esac
  case "$name" in *quad*) export QUAD_BLOCKS=1 ;; esac
  case "$name" in *narrow*) export SHORT_AHEAD=1 ;; esac
  case "$name" in *history*) export HISTORY_AHEAD=1 ;; esac
  case "$name" in *lists*) export LIST_AHEAD=1 ;; esac
  case "$name" in *wake*) export RESERVE_WAKE=1 ;; esac
  case "$name" in *stepwake*) export STEP_WAKE=1 ;; esac
  cp -r "$R/states/$state/savedata" "$R/$save/"
  guest="$R/guest"
  case "$name" in
    ovproof*)
      BOSS_PATTERN=$(cat "$R/$tag/decisions.txt")
      test "${#BOSS_PATTERN}" = 90
      export BOSS_PATTERN
      guest="$R/$tag/step-guest"
      ;;
  esac
  case "$name" in *trace*|*ready*) guest="$R/$tag/step-guest" ;; esac
  case "$name" in *ready*) export READY_ONLY=1 ;; esac
  case "$name" in
    *guardten*) export GUARDED_FLOOR=10 ;;
    *guardnine*) export GUARDED_FLOOR=9 ;;
  esac
  case "$name" in *init*) export INITIALIZED_BUSY=1 ;; esac
  case "$name" in *pacehigh*) export PACE_RESERVE=18 ;; *pace*) export PACE_RESERVE=14 ;; esac
  if test -n "${RESERVE_WAKE:-}"; then test "$PACE_RESERVE" = 14; fi
  case "$name" in *vector*) export VECTOR_BLOCKS=1 ;; esac
  case "$name" in *inplace*) export DIRECT_RECORD=1 ;; esac
  case "$name" in *copy*) export RELEASE_EARLY=1 ;; esac
  case "$name" in ov*idle*) export DEFER_IDLE=1 ;; esac
  case "$name" in *readyshort*) export SHORT_RESERVE=1 ;; esac
  case "$name" in
    *near*) export PANEL_LEAD=2 ;;
    *margin*) export PANEL_LEAD=4 ;;
    *medium*) export PANEL_LEAD=6 ;;
    *wide*) export PANEL_LEAD=8 ;;
  esac
  case "$name" in ov*direct*) export DIRECT_PANEL=1 ;; esac
  case "$name" in ov*direct*retain*) export LOWER_CACHE=1 ;; esac
  case "$name" in *burst*) export CPU_HEADROOM=1 ;; esac
  case "$name" in *ceiling*) export PROBE_CEILING=1 ;; esac
  case "$name" in *half*) export HALF_PERIOD=1 ;; esac
  case "$name" in *rolling*) export ROLLING_BUDGET=1 ;; esac
  case "$name" in *pin*) export PIN_PAIR=1 ;; esac
  case "$name" in ov*parts*) export PARTS=1 ;; esac
  case "$name" in ov*ahead*) export RECORD_AHEAD=1 ;; esac
  case "$name" in ov*stage*) export STAGE_MESH=1 ;; esac
  case "$name" in ov*state*) export REUSE_STATE=1 ;; esac
  case "$name" in ov*bank*) export STATE_TABLE=1 ;; esac
  case "$name" in ov*pages*) export TEXTURE_PAGES=1 ;; esac
  case "$name" in ov*quick*) export QUICK_STORE=1 ;; esac
  case "$name" in ov*anchor*) export ANCHOR_MESH=1 ;; esac
  case "$name" in ov*stable*) export STABLE_MESH=1 ;; esac
  case "$name" in ov*timed*) export PASS_TIMES=1 ;; esac
  case "$name" in *sharp*) export SHARP_ONLY=1 ;; esac
  test -x "$guest"
  case "$name" in *stamps*) guest_measure="--measure 30" ;; *) guest_measure="" ;; esac
  printf '#!/bin/sh\nunset LD_LIBRARY_PATH\nexec "%s" "$@" --input-script "%s/play.input" %s\n' "$guest" "$R" "$guest_measure" >"$dir/libguest.so"
  chmod +x "$dir/libguest.so"
  case "$name" in
    gl*) ;;
    vk*|ov*) export DUAL_SCREEN=1 SUBMIT_FIRST=1 PRELOAD_GLSL=1 REUSE_VERTEX_GLSL=1
         export PACK_VERTEX=1 VS_BENCH=both KEEP_COMMANDS=1 SECOND_COMMAND=1 NATIVE_KEYS=1 ;;
    *) exit 2 ;;
  esac
  case "$name" in ov*) export OVERLAP=1 ;; esac
  # Leave interpolation at the Plus default in the 30 Hz trials.
  case "$name" in *keep*) export KEEP_CHANGED=1 ;; esac
  case "$name" in *keepfixed*) export FIXED_SPACING=1 ;; esac
  lever=1080
  case "$name" in *base*) lever=56 ;; esac
  shot=0
  case "$name" in *shot) shot=9981 ;; esac
  high_water=16
  buffer_ms=40
  case "$name" in *prime*) export PRIME_AUDIO=1 ;; esac
  case "$name" in
    *room*) high_water=18 ;;
    *tank*) high_water=20 ;;
    *lake*) high_water=22 ;;
    *reserve24*) high_water=24 ;;
    *reserve26*) high_water=26 ;;
  esac
  case "$name" in *split*) buffer_ms=30 ;; esac
  profile_off=5
  case "$name" in *light*) profile_off=15 ;; esac
  sample "$name"
  rc=0
  player=okarina-linux
  case "$name" in *std*) player=base-linux ;; esac
  echo "PLAYER $player $profile_off" >"$dir/app.log"
  "$R/$tag/$player" --files "$R" --libs "$dir" --image code.elf \
    --romfs "$rom:3135488:469812208" --save "$save" --lever "$lever" \
    --state "$state" --frames "$last" --audio 1 --audio-hw "$high_water" --audio-buffer "$buffer_ms" \
    --profile 1 --profile-off "$profile_off" \
    --warmup 0 --measure "$measure" --shot "$shot" >>"$dir/app.log" 2>&1 &
  pid=$!
  if test -n "${FULL_FIGHT:-}"; then
    while kill -0 "$pid" 2>/dev/null; do
      sample "$(cut -d' ' -f1 /proc/uptime)" >>"$dir/system.log"
      sleep 1
    done
  fi
  wait "$pid" || rc=$?
  sample end
  if test -f "$R/guest.log"; then cp "$R/guest.log" "$dir/guest.log"; fi
  if test "$shot" != 0; then
    for screen in top bottom; do
      if test -s "$R/shot-$screen.ppm"; then mv "$R/shot-$screen.ppm" "$dir/"; fi
    done
  fi
  tail -4 "$dir/app.log"
  test "$rc" = 0 && grep -q '^END ok:' "$dir/app.log" || exit 1
  grep -q '^audio on' "$dir/app.log"
)
for name in "$@"; do trial "$name"; done
echo finished
