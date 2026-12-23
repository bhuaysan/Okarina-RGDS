#!/bin/sh
# Launch via BananaOS's 3DS shelf for the game clocks.
set -eu
cd /data/okarina/replay/vk21/sequence
export XDG_CACHE_HOME="$PWD" XDG_RUNTIME_DIR="$PWD"
exec >progress.log 2>&1
gpu=/sys/class/devfreq/fde60000.gpu
sample() {
  echo "$1 $(cat "$gpu/governor") $(cat "$gpu/cur_freq") $(cat /sys/class/thermal/thermal_zone0/temp) $(cat /sys/class/thermal/cooling_device*/cur_state | tr '\n' ' ') $(grep MemAvailable /proc/meminfo)"
}
trial() {
  sample "$1"
  case $2 in
    gl) ./boss-gl sequence >"$1.log" ;;
    *) LD_LIBRARY_PATH="$PWD/../lib" VK_DRIVER_FILES="$PWD/../lib/pan.json" \
      PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1 ./boss-vk sequence "$2" >"$1.log" ;;
  esac
  test "$(grep -c '^frame ' "$1.log")" = 180
  sample end
}
trial gl1 gl
trial stream1 stream
trial cache1 cache
trial cache2 cache
trial stream2 stream
trial gl2 gl
export VERIFY=1
trial verify-stream stream
trial verify-cache cache
trial verify-gl gl
echo finished
