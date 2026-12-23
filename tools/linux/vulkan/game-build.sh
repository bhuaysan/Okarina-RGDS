#!/bin/bash
# The fixed benchmark by default. PLUS_VULKAN=1 builds the free play
# renderer with glslang and SPIRV-Tools for the target. CC and CXX target
# aarch64 Linux and provide GLES, GBM, libdrm, ALSA and Vulkan headers.
set -eu
src=tools/linux/vulkan
out=build/vk/game
if [[ ${PLUS_VULKAN:-0} == 1 ]]; then out=build/vk/play; fi
spv=build/vk/sequence
if [[ -n ${LINUX_PLAYER:-} ]]; then out=$LINUX_PLAYER; spv=$out; fi
mkdir -p "$out/obj" "$spv"
for stage in vert frag; do
  glslangValidator --quiet -V "$src/transfer.$stage" -o "$spv"/0.$stage.spv
done
# Use the developer renderer so an unsupported draw invalidates a trial.
flags=(-DBOSS_GAME -DBOSS_REPLAY -O2 -Wall -Wextra -Werror
       -I"$src" -Iapp/jni -Iapp/linux -Iruntime/pica -Iruntime/pica/replay)
if [[ -n ${LINUX_PLAYER:-} ]]; then flags+=(-DOOT3D_PLAYER_MODE=1); fi
if [[ ${TUNE_PLUS:-0} == 1 ]]; then
  flags+=(-O3 -mcpu=cortex-a55 -flto=thin)
  GAME_LDFLAGS="-flto=thin ${GAME_LDFLAGS:-}"
fi
files=("$src/replay-native.cpp" app/jni/{app,motion_core,input_core,shader_link}.cpp
       app/linux/{evdev,main,kms,platform_linux,log_ring,drm_ops,cli,standins,audio_alsa,alsa_ops,text,message,message_show,prelink,prelink_run}.cpp
       runtime/pica/*.cpp runtime/pica/replay/*.cpp)
if [[ ${PLUS_VULKAN:-0} == 1 ]]; then
  flags+=(-DPLUS_VULKAN)
  if [[ -n ${LINUX_PLAYER:-} ]]; then
    flags+=(-DLIVE_CATALOG)
    files+=("$src/live-catalog.cpp")
  fi
  if [[ -n ${PLAY_ROM:-} ]]; then
    if [[ -n ${PLAY_CATALOG:-} || -n ${PLAY_RECIPES:-} ]]; then
      echo "PLAY_ROM generates its own catalogue" >&2
      exit 1
    fi
    PLAY_CATALOG="$out/rom-catalog"
    python3 "$src/rom-recipes.py" "$PLAY_ROM" "$PLAY_CATALOG"
  fi
  if [[ -n ${PLAY_CATALOG:-} ]]; then
    [[ -z ${PLAY_RECIPES:-} ]] || { echo "Choose PLAY_CATALOG or PLAY_RECIPES" >&2; exit 1; }
    python3 "$src/recipes.py" --precompile --catalog "$PLAY_CATALOG" > "$out/recipes.inc"
  elif [[ -n ${PLAY_RECIPES:-} ]]; then
    python3 "$src/recipes.py" "$PLAY_RECIPES" > "$out/recipes.inc"
  else
    echo 'static const BootRecipe recipes[] = {};' > "$out/recipes.inc"
  fi
  flags+=(-DPLAY_PREPARE -I"$out")
  files+=("$src/play-shader.cpp")
  GAME_LDFLAGS="${GAME_LDFLAGS:-} -lglslang -lglslang-default-resource-limits -lSPIRV -lSPIRV-Tools-opt -lSPIRV-Tools"
fi
objects=()
pids=()
join_batch() {
  local pid
  for pid in "${pids[@]}"; do wait "$pid"; done
  pids=()
}
jobs=$(sh tools/jobs.sh)
for file in "${files[@]}"; do
  case "$file" in */replay/main.cpp|*/replay/live.cpp) continue;; esac
  obj="$out/obj/${file//\//_}.o"
  objects+=("$obj")
  ${CXX:-g++} "${flags[@]}" -std=c++20 -fno-exceptions -fno-rtti -c "$file" -o "$obj" &
  pids+=("$!")
  if (( ${#pids[@]} >= jobs )); then join_batch; fi
done
join_batch
${CC:-gcc} "${flags[@]}" -Wno-unused-function -c "$src/boss-vk.c" -o "$out/native.o"
${CXX:-g++} -o "$out/okarina-linux" "$out/native.o" "${objects[@]}" ${GAME_LDFLAGS:-} \
  -static-libstdc++ -static-libgcc -Wl,--no-undefined -lEGL -lGLESv2 -lgbm -ldrm -lasound -lpthread -lm -l:libvulkan.so.1
