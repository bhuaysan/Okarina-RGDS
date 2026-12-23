#!/bin/sh
# Install a separate Plus shelf entry. Run from the repository root.
# Pass the private PanVK directory (loader, ICD, pan.json and dependencies)
# on the first install, or reuse the copy from the Plus benchmark.
set -eu
host=${PLUS:-banana}
root=/data/okarina/replay/vulkan-play
out=build/vk/play
test -x "$out/guest" && test -x "$out/okarina-linux" || exit 1
ssh "$host" sh -s <<'DEVICE'
set -eu
o=/data/okarina
r=$o/replay/vulkan-play
if pgrep -f '[o]karina-linux --files' >/dev/null; then echo 'Game running' >&2; exit 1; fi
mkdir -p "$r/player"
set -- /data/roms/3ds/*.cci
test "$#" = 1 && test -f "$1" || { echo 'Expected one installed USA CCI' >&2; exit 1; }
id=$("$o/okarina-import" id "$1")
test "${id#* }" = USA
original=$o/${id%% *}
test -s "$original/code.elf"
range=$(awk '$1 == "romfs" {print $2 ":" $3}' "$original/rom.txt")
test -n "$range"
printf '%s:%s\n' "$1" "$range" > "$r/romfs.txt"
cp "$original/code.elf" "$r/player/code.elf"
if [ ! -e "$r/player/save" ]; then
  test ! -e "$r/player/save.new"
  cp -r "$original/save" "$r/player/save.new"
  mv "$r/player/save.new" "$r/player/save"
fi
if [ ! -e "$r/player/settings.txt" ] && [ -f "$original/settings.txt" ]; then
  cp "$original/settings.txt" "$r/player/"
fi
DEVICE
if [ "$#" = 1 ]; then
  test -s "$1/pan.json"
  ssh "$host" "mkdir -p $root/lib"
  tar -C "$1" -cf - . | ssh "$host" "tar -C $root/lib -xf -"
else
  ssh "$host" "test -d $root/lib || cp -r /data/okarina/replay/vk21/sequence/live-libs $root/lib"
fi
printf '#!/bin/sh\nexec sh %s/play.sh\n' "$root" > "$out/Okarina-Vulkan.sh"
cp "$out/guest" "$out/libguest.so"
tar -cf - -C "$PWD/tools/linux/vulkan" play.sh launch.sh -C "$PWD/build/vk/sequence" 0.frag.spv 0.vert.spv \
  -C "$PWD/$out" libguest.so okarina-linux Okarina-Vulkan.sh | ssh "$host" "set -e
  cd $root
  test -s lib/pan.json
  tar -xf -
  chmod +x okarina-linux libguest.so Okarina-Vulkan.sh
  cp Okarina-Vulkan.sh /data/roms/3ds/Okarina-Vulkan.sh
  sync"
