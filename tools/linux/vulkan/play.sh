#!/bin/sh
# Separate BananaOS launcher for the Plus. No installation or writes in
# the normal game's directory. A test harness can use a separate files tree.
set -eu
root=/data/okarina/replay/vulkan-play
cd "$root"
files=$root/player
if [ "${1:-}" = --test ]; then
  shift
  files=$root/test
else
  set --
fi
cd "$files"
if [ -f app.log ]; then mv -f app.log previous.log; fi
exec >app.log 2>&1
rom=$(cat "$root/romfs.txt")
test -s code.elf
export LD_LIBRARY_PATH="$root/lib" VK_DRIVER_FILES="$root/lib/pan.json"
export PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1 XDG_CACHE_HOME="$files" XDG_RUNTIME_DIR="$files"
export OKARINA_VULKAN_PLAY=1 DUAL_SCREEN=1 SUBMIT_FIRST=1 PACK_VERTEX=1
export KEEP_COMMANDS=1 SECOND_COMMAND=1 NATIVE_KEYS=1 OVERLAP=1 RECORD_AHEAD=1
export DEFER_IDLE=1 DIRECT_PANEL=1 QUICK_STORE=1 REUSE_STATE=1 STATE_TABLE=1 TEXTURE_PAGES=1
export PANEL_LEAD=4 READY_ONLY=1 PRIME_AUDIO=1 PACE_RESERVE=14 INITIALIZED_BUSY=1
export DIRECT_RECORD=1 VECTOR_BLOCKS=1 LIST_AHEAD=1
export VK_PARALLEL_BOOT=1
cd "$root"
# The player statically links the shader translator and compiler. Include
# the guest, game revision and private driver in the snapshot identity.
if hashes=$(cd "$files" && sha256sum code.elf "$root/okarina-linux" "$root/libguest.so" "$root/lib/libvulkan_panfrost.so"); then
  key=$(printf '%s\n' "$hashes" | cut -c1-64 | sha256sum)
  export VK_PLAY_KEY=${key%% *}
fi
exec "$root/okarina-linux" --files "$files" --libs "$root" --image code.elf \
  --romfs "$rom" --save save --native 2 --lever 1080 --audio 1 \
  --audio-hw 22 --audio-buffer 40 "$@"
