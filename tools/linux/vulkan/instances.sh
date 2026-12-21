#!/bin/sh
# Launch via BananaOS's 3DS shelf for the game clocks.
set -eu
cd /data/okarina/replay/vk21/sequence
export XDG_CACHE_HOME="$PWD" XDG_RUNTIME_DIR="$PWD"
exec >inst-progress.log 2>&1
gpu=/sys/class/devfreq/fde60000.gpu
sample() {
  echo "$1 $(cat "$gpu/governor") $(cat "$gpu/cur_freq") $(cat /sys/class/thermal/thermal_zone0/temp) $(cat /sys/class/thermal/cooling_device*/cur_state | tr '\n' ' ') $(grep MemAvailable /proc/meminfo)"
}
trial() {
  sample "$1"
  case $2 in
    gl-inst) ./inst-gl sequence gl-inst >"$1.log" ;;
    gl) ./inst-gl sequence >"$1.log" ;;
    *) LD_LIBRARY_PATH="$PWD/../lib" VK_DRIVER_FILES="$PWD/../lib/pan.json" \
      PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1 ./inst-vk sequence "$2" >"$1.log" ;;
  esac
  test "$(grep -c '^frame ' "$1.log")" = 180
  sample end
}
trial inst-gl1 gl
trial inst-cache1 cache
trial inst-vk-inst1 vk-inst
trial inst-gl-inst1 gl-inst
trial inst-gl-inst2 gl-inst
trial inst-vk-inst2 vk-inst
trial inst-cache2 cache
trial inst-gl2 gl
export VERIFY=1 SAVE_GL=1
trial inst-verify-gl gl
trial inst-verify-gl-inst gl-inst
trial inst-verify-cache cache
trial inst-verify-vk-inst vk-inst
echo finished
