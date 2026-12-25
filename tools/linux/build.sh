#!/bin/sh
# okarina-linux for the RG DS under BananaOS: cross-built for aarch64
# glibc in an arm64 Debian 12 container (glibc 2.36, not newer than BananaOS 0.5.0's 2.41; spike
# S28's way), libstdc++ and libgcc linked in, so the program needs only the device's libEGL,
# libGLESv2, libdrm and libgbm (Mesa) and libasound (alsa-lib). The GLES guest comes from
# build/guest/guest. The Plus player and its guest are built by vulkan/release.sh.
#
# Usage (from the repository root):
#   sh tools/linux/build.sh [out-dir]        build both players and okarina-import (default build/linux-arm64)
#   PLUS_VULKAN=0 sh tools/linux/build.sh    GLES only
#   sh tools/linux/build.sh --image          make the container image (once; needs the network)
#   sh tools/linux/build.sh --check          exit 3 when the image is missing (the gate's skip)
# It compiles tools/jobs.sh's number of files at once (OKARINA_JOBS=<n> sets it). It started all of
# them at once before: three builds side by side were 94 compilers with 8 GB, and the host ran out
# of memory (2026-12-19).
# The image is localhost/okarina-linux-arm64:12 (tools/linux/Containerfile); podman runs the arm64
# container through the host's qemu-aarch64 binfmt.
set -eu
IMAGE=${OKARINA_LINUX_IMAGE:-localhost/okarina-linux-arm64:12}  # another name: the gate's skip, tried
here=$(cd "$(dirname "$0")/../.." && pwd)
command -v podman >/dev/null 2>&1 || { echo "build-linux: no podman" >&2; exit 3; }
case "${1:-}" in
  --image)
    exec podman build --arch arm64 -t "$IMAGE" -f "$here/tools/linux/Containerfile" "$here/tools/linux" ;;
  --check)
    podman image exists "$IMAGE" || { echo "build-linux: no image $IMAGE" >&2; exit 3; }
    exit 0 ;;
esac
podman image exists "$IMAGE" || { echo "build-linux: no image $IMAGE (sh tools/linux/build.sh --image)" >&2; exit 3; }
jobs=$(sh "$here/tools/jobs.sh")
out=${1:-build/linux-arm64}
mkdir -p "$here/$out"
# The sources the APK's library has (app/build.sh) without Android's: the core, runtime/pica and
# its replay library without its two programs, and the Linux glue in place of app_android.cpp,
# audio.cpp (audio_alsa.cpp in its place), input.cpp (evdev.cpp in its place, the portable
# input_core.cpp kept), motion.cpp, import.cpp and shaders.cpp (its JNI; the links themselves,
# shader_link.cpp, are built, with prelink.cpp and prelink_run.cpp in place of the JNI).
# OOT3D_PLAYER_MODE: okarina-linux is the Plus's release build, so it is the player's mode as
# app/build.sh --template is: a renderer's draw STOP leaves that draw out,
# tells it once per kind (log line, a log in <files>/logs, a line over the game) and the game
# plays on. A guest STOP still ends the run. The host tools keep the hard STOP.
# shellcheck disable=SC2016
podman run --rm --arch arm64 --security-opt label=disable -v "$here:/src:ro" -v "$here/$out:/out" \
  -w /src -e JOBS="$jobs" "$IMAGE" sh -c '
set -eu
PICA=$(ls runtime/pica/*.cpp runtime/pica/replay/*.cpp | grep -v -e "/replay/main.cpp$" -e "/replay/live.cpp$")
mkdir -p /tmp/o
for f in app/jni/app.cpp app/jni/motion_core.cpp app/jni/input_core.cpp app/linux/evdev.cpp app/linux/main.cpp app/linux/kms.cpp app/linux/platform_linux.cpp \
         app/linux/log_ring.cpp \
         app/linux/drm_ops.cpp app/linux/cli.cpp app/linux/standins.cpp app/linux/audio_alsa.cpp \
         app/linux/alsa_ops.cpp app/linux/text.cpp app/linux/message.cpp app/linux/message_show.cpp \
         app/jni/shader_link.cpp app/linux/prelink.cpp app/linux/prelink_run.cpp $PICA; do
  echo "$f"
done | xargs -P "$JOBS" -I{} sh -c "
  o=/tmp/o/\$(echo {} | tr / _).o
  exec g++ -std=c++20 -O2 -Wall -Wextra -Werror -Wno-format-truncation -fno-exceptions -fno-rtti \
    -I app/jni -I app/linux -I runtime/pica -I runtime/pica/replay -I /usr/include/libdrm \
    -DOOT3D_PLAYER_MODE=1 -c {} -o \$o"
g++ -o /out/okarina-linux /tmp/o/*.o -static-libstdc++ -static-libgcc -Wl,--no-undefined \
  -lEGL -lGLESv2 -lgbm -ldrm -lasound -lpthread -lm
# A standalone installer display also works with a missing or damaged payload.
g++ -std=c++20 -Os -Wall -Wextra -Werror -Wno-format-truncation -fno-exceptions -fno-rtti \
  -ffunction-sections -fdata-sections -Wl,--gc-sections -s -static-libstdc++ -static-libgcc \
  -I app/jni -I app/linux -I /usr/include/libdrm -o /out/okarina-ui \
  app/linux/launcher_ui.cpp app/linux/message.cpp app/linux/message_show.cpp app/linux/text.cpp \
  app/linux/kms.cpp app/linux/drm_ops.cpp app/linux/evdev.cpp -lgbm -ldrm
# The program'"'"'s mode, by the line only that mode'"'"'s code logs at a run'"'"'s start (app.cpp).
grep -q "player mode: a draw the renderer cannot make is left out" /out/okarina-linux ||
  { echo "build-linux: okarina-linux is not the player'"'"'s mode" >&2; exit 1; }
# okarina-import, the helper of the BananaOS launcher (app/linux/import_cache.h): romcore without
# the main of romtool, as the APK has it.
mkdir -p /tmp/i
for f in app/linux/import_main.cpp app/linux/import_cache.cpp romtool/src/romtool.cpp; do
  echo "$f"
done | xargs -P "$JOBS" -I{} sh -c "
  exec g++ -std=c++20 -O2 -Wall -Wextra -Werror -fno-exceptions -fno-rtti -DROMTOOL_NO_MAIN \
    -I app/linux -I romtool/src -c {} -o /tmp/i/\$(basename {}).o"
g++ -o /out/okarina-import /tmp/i/*.o -static-libstdc++ -static-libgcc -Wl,--no-undefined -lpthread
/out/okarina-import 2>&1 | head -n 1
# The ETC1 decode with NEON exists on arm64 only (runtime/pica/texture.cpp): its test runs here.
g++ -std=c++20 -O2 -I runtime/pica -I tests/pica -o /tmp/t_texture tests/pica/t_texture.cpp runtime/pica/*.cpp
/tmp/t_texture
# It loads and runs on arm64 glibc: its usage, and its named refusal of a device without KMS.
/out/okarina-linux --help | head -n 1
/out/okarina-linux --files /tmp --image c --romfs /r:0:1 --card /dev/null 2>&1 | head -n 1
'
cd "$here"
rm -f "$out/vulkan.enabled"
if [ "${PLUS_VULKAN:-1}" = 1 ]; then
  sh tools/linux/vulkan/release.sh "$out" "$IMAGE"
  touch "$out/vulkan.enabled"
fi
echo "build-linux: $out/okarina-linux $out/okarina-import"
