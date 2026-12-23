#!/bin/sh
# From the repository root. Set CC and CXX for a Linux cross toolchain.
set -eu
src=tools/linux/vulkan
out=build/vk
mkdir -p "$out"
if [ "${1:-}" = live ]; then
  # Program zero is reserved for the two-screen DisplayTransfer pass.
  mkdir -p "$out/sequence"
  for stage in vert frag; do
    glslangValidator --quiet -V "$src/transfer.$stage" -o "$out/sequence/0.$stage.spv"
  done
  flags="-DBOSS_REPLAY -O2 -Wall -Wextra -Werror -I$src -Iruntime/pica -Iruntime/pica/replay"
  ${CC:-cc} $flags -Wno-unused-function -c "$src/boss-vk.c" -o "$out/native.o"
  set -- "$src/replay-native.cpp" runtime/pica/*.cpp
  for f in runtime/pica/replay/*.cpp; do
    case "$f" in */main.cpp|*/live.cpp) continue;; esac
    set -- "$@" "$f"
  done
  ${CXX:-c++} $flags -std=c++20 -fno-rtti -fno-exceptions "$@" "$out/native.o" \
    -lEGL -lGLESv2 -l:libvulkan.so.1 -lpthread -o "$out/live-boss"
  exit 0
fi
glslangValidator -V "$src/panel.comp" --vn panel -o "$out/panel.h"
glslangValidator -V "$src/panel.vert" --vn vertex -o "$out/vertex.h"
glslangValidator -V "$src/panel.frag" --vn fragment -o "$out/fragment.h"
${CC:-cc} -O2 -Wall -Wextra -Werror -I"$out" "$src/panel.c" -l:libvulkan.so.1 -o "$out/panel-vk"
${CXX:-c++} -O2 -Wall -Wextra -Werror -Iapp/jni "$src/gles.cpp" -lEGL -lGLESv2 -o "$out/panel-gl"
${CC:-cc} -O2 -Wall -Wextra -Werror "$src/boss-vk.c" -l:libvulkan.so.1 -o "$out/boss-vk"
${CC:-cc} -O2 -Wall -Wextra -Werror "$src/boss-gl.c" -lEGL -lGLESv2 -o "$out/boss-gl"
