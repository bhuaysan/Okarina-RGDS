#!/bin/sh
# Host only. Pass the renderer state and the guest capture directory.
set -eu
src=tools/linux/vulkan
out=build/vk
mkdir -p "$out/raw" "$out/sequence"
# Preserve PICA draw order, including draws normally grouped as instances.
sed '/pipeline.hold_repeats();/d' runtime/pica/replay/replay.cpp >"$out/replay.cpp"
c++ -std=c++20 -O2 -Iruntime/pica -Iruntime/pica/replay \
  "$src/capture.cpp" "$out/replay.cpp" build/libpica_gl.a build/libpica.a \
  -Wl,--wrap=glLinkProgram -Wl,--wrap=glDrawRangeElements -lEGL -lGLESv2 -o "$out/capture"
if [ "$1" = lower ]; then
  mkdir -p "$out/lower"
  LIBGL_ALWAYS_SOFTWARE=1 "$out/capture" lower
  exit 0
fi
LIBGL_ALWAYS_SOFTWARE=1 "$out/capture" "${1:?renderer.bin}" "${2:?capture directory}" ${3:+"$3"}
python3 "$src/shaders.py" "${3:-raw}"
