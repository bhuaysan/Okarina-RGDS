#!/bin/sh
# Build the 64-bit guest process (runtime/guest64 + runtime/guest + runtime/hle) with the NDK: for
# devices whose CPU has no 32-bit state, where the game's code is translated (runtime/guest64/jit.cpp).
# Usage: sh tools/build-guest64.sh [out-dir]      default out-dir: build/guest64
# Prints "GUEST64 BUILD: PASS" and the path, or fails. ANDROID_NDK overrides the NDK location.
#   --image-base=0x5500000000   the loader must sit outside the 4 GB the game's addresses can name
#   -ffp-contract=off           no fused multiply-add in the sound mixer, which the 32-bit guest has not
set -eu
cd "$(dirname "$0")/.."
OUT=${1:-build/guest64}
NDK=${ANDROID_NDK:-$HOME/Tools/android-sdk/ndk/27.2.12479018}
CXX=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android34-clang++
[ -x "$CXX" ] || { echo "GUEST64 BUILD: FAIL - no NDK compiler at $CXX"; exit 2; }
mkdir -p "$OUT"
. tools/ndk-link.sh
ndk_link "$CXX" "$OUT/guest64" \
  "-std=c++20 -O2 -g -ffp-contract=off -fno-exceptions -fno-rtti -Wall -Wextra -Werror -Wno-c99-designator -Wno-int-to-pointer-cast" \
  "-static -Wl,--image-base=0x5500000000" \
  runtime/guest/main.cpp runtime/guest/loader.cpp runtime/guest/title.cpp runtime/guest64/jit.cpp \
  runtime/hle/*.cpp
echo "GUEST64 BUILD: PASS $OUT/guest64"
