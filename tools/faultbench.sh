#!/bin/sh
# Round 164 (ROADMAP item 107, lever 2): the write fault's round-trip cost on the RG DS.
#
# Usage: sh tools/faultbench.sh [--host] [pages] [repeats]
# Builds tools/faultbench.c as an armv7 Android executable (the NDK's armv7a-linux-androideabi29
# clang: the guest's own ABI), pushes it to /data/local/tmp/oot3ds/ (the only place this repository
# writes on the device), runs it, prints its lines and removes it. With --host it builds and runs
# it with the host's cc instead (a smoke test; the numbers are the host's). The device serial is
# the one `make device-info` names (ANDROID_SERIAL overrides); adb: DM_ADB or the SDK's.
# Run it with the screen unlocked, no other app and the thermal baseline of docs/perf.md.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(dirname "$here")
host=0
if [ "${1:-}" = --host ]; then host=1; shift; fi
pages=${1:-2048}
reps=${2:-7}
out=${FB_OUT:-$root/build/faultbench}
mkdir -p "$out"
if [ "$host" = 1 ]; then
  cc -O2 -Wall -Wextra -Werror -o "$out/faultbench-host" "$here/faultbench.c"
  exec "$out/faultbench-host" "$pages" "$reps"
fi
NDK=${ANDROID_NDK:-/home/ben/Tools/android-sdk/ndk/27.2.12479018}
CC=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi29-clang
ADB=${DM_ADB:-/home/ben/Tools/android-sdk/platform-tools/adb}
"$CC" -O2 -static -Wall -Wextra -Werror -o "$out/faultbench-arm" "$here/faultbench.c"
dir=/data/local/tmp/oot3ds
"$ADB" shell "mkdir -p $dir"
"$ADB" push "$out/faultbench-arm" "$dir/faultbench" >/dev/null
trap '"$ADB" shell "rm -f $dir/faultbench" >/dev/null 2>&1 || true' EXIT
"$ADB" shell "chmod 755 $dir/faultbench && $dir/faultbench $pages $reps"
