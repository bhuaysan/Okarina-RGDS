#!/bin/bash
# Host-only catalogue for the complete recorded encounter.
set -euo pipefail
if (( $# > 1 )) || [[ $# == 1 && $1 != --check-state ]]; then
  echo "usage: $0 [--check-state]" >&2
  exit 2
fi
src=tools/linux/vulkan
d=build/vk/fight
mkdir -p "$d/sequence"
c++ -std=c++20 -O2 -Wall -Wextra -Werror -Wno-unused-function -fno-rtti -fno-exceptions \
  -DBOSS_CATALOGUE -DBOSS_REPLAY -I"$src" -Iruntime/pica -Iruntime/pica/replay \
  "$src/replay-native.cpp" runtime/pica/replay/{pipeline,targets,replay}.cpp \
  build/libpica_gl.a build/libpica.a -lEGL -lGLESv2 -o "$d/catalogue"
if (( $# )); then
  exec bash "$src/check-state.sh"
fi
(
  cd "$d/sequence"
  ../catalogue ../../encounter/state/renderer.bin ../../encounter/cap/{capture,index}.bin
)
python3 "$src/shaders.py" fight/sequence
python3 "$src/vertex.py" fight
for stage in vert frag; do
  glslangValidator --quiet -V "$src/transfer.$stage" -o "$d/sequence/0.$stage.spv"
done
