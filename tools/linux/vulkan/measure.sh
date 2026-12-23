#!/bin/sh
set -eu
# Run via the BananaOS 3DS shelf for the game clock profile.
cd /data/okarina/replay/vk21/boss
case ${1:-baseline} in
 baseline) modes="gl vk vk gl"; exec >timing.log 2>&1 ;;
 indices) modes="gl vk expanded stream linear expanded vk gl"; exec >indices.log 2>&1 ;;
 *) echo "usage: measure.sh [baseline|indices]" >&2; exit 2 ;;
esac
export XDG_CACHE_HOME="$PWD" XDG_RUNTIME_DIR="$PWD"
gpu=/sys/class/devfreq/fde60000.gpu
cat "$gpu/governor" "$gpu/max_freq" /sys/devices/system/cpu/cpufreq/policy0/scaling_max_freq
for frame in 9950 9900 10000; do
 for mode in $modes; do
  echo "before $(cat "$gpu/cur_freq") $(cat /sys/class/thermal/thermal_zone0/temp) $(cat /sys/class/thermal/cooling_device*/cur_state | tr '\n' ' ') $(grep MemAvailable /proc/meminfo)"
  case $mode in
    gl) ./boss-gl "$frame" ;;
    *) LD_LIBRARY_PATH="$PWD/../lib" VK_DRIVER_FILES="$PWD/../lib/pan.json" PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1 ./boss-vk "$frame" "$mode"
       if [ "$mode" != vk ]; then cmp "$frame.vk.rgba" "$frame.$mode.rgba"; fi ;;
  esac
  echo "after $(cat "$gpu/cur_freq") $(cat /sys/class/thermal/thermal_zone0/temp) $(cat /sys/class/thermal/cooling_device*/cur_state | tr '\n' ' ')"
 done
done
echo finished
