#!/bin/sh
# Launch via BananaOS's 3DS shelf for the game clocks.
set -eu
cd /data/okarina/replay/vk21/sequence
export XDG_CACHE_HOME="$PWD" XDG_RUNTIME_DIR="$PWD"
prefix=live
case ${1:-} in
  dma|sync|preload|reuse|gpu|mixed|packed|vertex|commands|native|extra|dual|early) prefix=$1 ;;
  "") ;;
  *) exit 2 ;;
esac
exec >"$prefix-progress.log" 2>&1
gpu=/sys/class/devfreq/fde60000.gpu
sample() {
  echo "$1 $(cat "$gpu/governor") $(cat "$gpu/cur_freq") $(cat /sys/class/thermal/thermal_zone0/temp) $(cat /sys/class/thermal/cooling_device*/cur_state | tr '\n' ' ') $(grep MemAvailable /proc/meminfo)"
}
export LD_LIBRARY_PATH="$PWD/live-libs"
export VK_DRIVER_FILES="$PWD/live-libs/pan.json"
export PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1
trial() {
  sample "$1"
  ./"$prefix-boss" "$2" >"$prefix-$1.log"
  test "$(grep -c '^live ' "$prefix-$1.log")" = 180
  sample end
}
unset STAGE_RGBA CACHED_RGBA DMA_RGBA DMA_SYNC CHECK_HANDOFF VERIFY PRELOAD_GLSL PROFILE_DRAWS REUSE_VERTEX_GLSL
unset SUBMIT_FIRST DUAL_SCREEN COUNT_GPU SPLIT_GPU MIXED_INDEX PACK_VERTEX PAD_VERTEX VS_BENCH KEEP_COMMANDS SECOND_COMMAND REFIT_MESH NATIVE_KEYS COMPARE_KEYS
if [ "$prefix" = gpu ] || [ "$prefix" = mixed ] ||
   [ "$prefix" = packed ] || [ "$prefix" = vertex ] || [ "$prefix" = commands ] ||
   [ "$prefix" = native ] || [ "$prefix" = extra ] || [ "$prefix" = dual ] || [ "$prefix" = early ]; then
  # Endpoint samples cost time. Hardware counters are off in the timing runs.
  switch=/sys/bus/platform/devices/fde60000.gpu/profiling
  test "$(cat "$switch")" = 0
  counters_on=true
  case "$prefix" in
    commands|native|extra|dual|early) counters_on=false ;;
    *) trap 'echo 0 >"$switch"' EXIT ;;
  esac
  trap 'exit 1' INT TERM HUP
  gpu_trial() (
    if [ "$2" = gl ]; then
      trial "${1}gl$3" gl
      exit 0
    fi
    export DMA_RGBA=1 DMA_SYNC=1 PRELOAD_GLSL=1 REUSE_VERTEX_GLSL=1
    case "$2" in
      reuse) ;;
      mixed) export MIXED_INDEX=1 ;;
      padded) export PACK_VERTEX=1 PAD_VERTEX=1 ;;
      packed) export PACK_VERTEX=1 ;;
      dual|early)
        if [ "$2" = early ]; then export SUBMIT_FIRST=1; fi
        unset DMA_RGBA DMA_SYNC
        export DUAL_SCREEN=1 PACK_VERTEX=1 VS_BENCH=both KEEP_COMMANDS=1 SECOND_COMMAND=1 NATIVE_KEYS=1
        ;;
      uv|fold|both)
        export PACK_VERTEX=1 VS_BENCH="$2" KEEP_COMMANDS=1 SECOND_COMMAND=1 NATIVE_KEYS=1
        ;;
      native|keep|pair|refit)
        export PACK_VERTEX=1 VS_BENCH=address KEEP_COMMANDS=1
        if [ "$2" != keep ]; then export SECOND_COMMAND=1; fi
        if [ "$2" = refit ]; then export REFIT_MESH=1; fi
        if [ "$2" = native ]; then export NATIVE_KEYS=1; fi
        ;;
      branch|vary|address|math) export PACK_VERTEX=1 VS_BENCH="$2" ;;
      *) exit 2 ;;
    esac
    trial "$1$2$3" vk
  )
  series() {
    case "$prefix-$2" in
      gpu-1) modes="gl reuse" ;;
      gpu-2) modes="reuse gl" ;;
      mixed-1) modes="reuse mixed" ;;
      mixed-2) modes="mixed reuse" ;;
      early-1) modes="dual early" ;;
      early-2) modes="early dual" ;;
      dual-1) modes="both dual" ;;
      dual-2) modes="dual both" ;;
      extra-1) modes="native uv fold both" ;;
      extra-2) modes="both fold uv native" ;;
      native-1) modes="packed pair native" ;;
      native-2) modes="native pair packed" ;;
      commands-1) modes="address keep pair refit" ;;
      commands-2) modes="refit pair keep address" ;;
      vertex-1) modes="packed branch vary address math" ;;
      vertex-2) modes="math address vary branch packed" ;;
      packed-1) modes="reuse padded packed" ;;
      packed-2) modes="packed padded reuse" ;;
    esac
    for mode in $modes; do gpu_trial "$1" "$mode" "$2"; done
  }
  counters() (
    echo 1 >"$switch"
    if [ "$1" = 1 ]; then export SPLIT_GPU=1; else export COUNT_GPU=1; fi
    if [ "$1" = 1 ]; then
      if [ "$prefix" != vertex ]; then series split- 1; fi
      unset SPLIT_GPU
      export COUNT_GPU=1
      series whole- 1
    else
      series whole- 2
      unset COUNT_GPU
      export SPLIT_GPU=1
      if [ "$prefix" != vertex ]; then series split- 2; fi
    fi
    echo 0 >"$switch"
  )
  if [ "$counters_on" = true ]; then counters 1; fi
  if [ "$prefix" != gpu ]; then trial gl1 gl; fi
  series "" 1
  series "" 2
  if [ "$prefix" != gpu ]; then trial gl2 gl; fi
  if [ "$counters_on" = true ]; then counters 2; fi
  if [ "$prefix" = native ]; then
    (export COMPARE_KEYS=1; gpu_trial check- native "")
  fi
  export VERIFY=1
  if [ "$prefix" = early ]; then
    for mode in early dual; do gpu_trial verify- "$mode" ""; done
  elif [ "$prefix" = dual ]; then
    for mode in dual both; do gpu_trial verify- "$mode" ""; done
  elif [ "$prefix" = extra ]; then
    for mode in both fold uv; do gpu_trial verify- "$mode" ""; done
  elif [ "$prefix" = commands ]; then
    for mode in refit pair keep; do gpu_trial verify- "$mode" ""; done
  elif [ "$prefix" = vertex ]; then
    for mode in math address vary branch; do gpu_trial verify- "$mode" ""; done
  elif [ "$prefix" != gpu ]; then
    gpu_trial verify- "$prefix" ""
  fi
  if [ "$prefix" = packed ]; then gpu_trial verify- padded ""; fi
  echo finished
  exit 0
fi
if [ "$prefix" = preload ] || [ "$prefix" = reuse ]; then
  test -s 10079.1.live.rgba
  before=sync
  if [ "$prefix" = reuse ]; then before=preload; fi
  variant() (
    export DMA_RGBA=1 DMA_SYNC=1
    case "$1" in
      reuse) export PRELOAD_GLSL=1 REUSE_VERTEX_GLSL=1 ;;
      preload) export PRELOAD_GLSL=1 ;;
      sync) ;;
      *) exit 2 ;;
    esac
    trial "$2$1$3" vk
  )
  compare() {
    variant "$before" "$1" 1
    variant "$prefix" "$1" 1
    variant "$prefix" "$1" 2
    variant "$before" "$1" 2
  }
  trial gl1 gl
  compare ""
  trial gl2 gl
  export PROFILE_DRAWS=1
  compare diag-
  unset PROFILE_DRAWS
  export VERIFY=1
  variant "$prefix" verify- ""
  echo finished
  exit 0
fi
if [ "$prefix" = sync ]; then
  # The dma comparison saved its GLES and cached readback references.
  test -s 10079.1.dma.rgba.cached
  trial gl1 gl
  export DMA_RGBA=1
  trial dma1 vk
  export DMA_SYNC=1
  trial sync1 vk
  trial sync2 vk
  unset DMA_SYNC
  trial dma2 vk
  unset DMA_RGBA
  trial gl2 gl
  export DMA_RGBA=1 DMA_SYNC=1 VERIFY=1 CHECK_HANDOFF=1
  trial verify-sync vk
  echo finished
  exit 0
fi
if [ "$prefix" = dma ]; then
  trial gl1 gl
  export CACHED_RGBA=1
  trial cached1 vk
  unset CACHED_RGBA
  export DMA_RGBA=1
  trial dma1 vk
  trial dma2 vk
  unset DMA_RGBA
  export CACHED_RGBA=1
  trial cached2 vk
  unset CACHED_RGBA
  trial gl2 gl
  export VERIFY=1 CHECK_HANDOFF=1
  trial verify-gl gl
  export CACHED_RGBA=1
  trial verify-cached vk
  unset CACHED_RGBA
  export DMA_RGBA=1
  trial verify-dma vk
  echo finished
  exit 0
fi
export VERIFY=1
trial verify-gl gl
trial verify-vk vk
unset VERIFY
trial gl1 gl
trial vk1 vk
trial vk2 vk
trial gl2 gl
trial direct1 vk
export STAGE_RGBA=1
trial staged1 vk
trial staged2 vk
unset STAGE_RGBA
trial direct2 vk
export STAGE_RGBA=1
export VERIFY=1
trial verify-staged vk
unset STAGE_RGBA VERIFY
export CACHED_RGBA=1
trial gl3 gl
trial cached1 vk
trial cached2 vk
trial gl4 gl
export VERIFY=1
trial verify-cached vk
echo finished
