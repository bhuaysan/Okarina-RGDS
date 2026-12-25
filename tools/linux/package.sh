#!/bin/sh
# The BananaOS release: build/linux-release/Okarina.sh - one file the
# player copies into /data/roms/3ds - and README.txt beside it (the release text; the same file is
# inside). Okarina.sh is tools/linux/banana/Okarina.sh with FILES, VERSION, SUM and SKIP filled in and a
# separately checked display in the header. The appended gzip archive holds
# okarina-linux, okarina-import, libguest.so (the NDK guest,
# build/guest/guest), run.sh, pick.sh, install.sh, README.txt, LICENSE, THIRD-PARTY.txt and
# VERSION, plus the Vulkan files listed below when enabled.
# No game data. Each binary is checked for its kind and only
# named files are packed. The tar uses fixed names, order, owner 0, mtime 0 and gzip -n, so
# the same files give the same Okarina.sh.
#   VERSION  "<git describe --always --dirty> <12 hex digits of the files' SHA-256s>": a start of
#            Okarina.sh unpacks only when /data/okarina/VERSION differs (Okarina.sh's head).
#   SUM      the SHA-256 of the appended tar (checked on the device before anything is unpacked)
#   SKIP     the head's length in bytes (the tar starts after it)
#   sh tools/linux/package.sh [--bin DIR] [--guest FILE] [OUT]
#     --bin DIR     okarina-linux and okarina-import already built (default: tools/linux/build.sh
#                   into build/linux-arm64)
#     --guest FILE  the guest (default build/guest/guest)
#     OUT           the folder to make (default build/linux-release; made anew)
set -eu
here=$(cd "$(dirname "$0")/../.." && pwd)
bin="" guest="$here/build/guest/guest" out="$here/build/linux-release"
while [ $# -gt 0 ]; do
  case "$1" in
    --bin) bin=$2; shift 2 ;;
    --guest) guest=$2; shift 2 ;;
    -*) echo "package: unknown option $1" >&2; exit 2 ;;
    *) out=$1; shift ;;
  esac
done
if [ -z "$bin" ]; then
  sh "$here/tools/linux/build.sh" build/linux-arm64 >&2
  bin="$here/build/linux-arm64"
fi
# kind FILE: aarch64, arm32 (an NDK build), arm32-not-ndk, text (no NUL byte) or other.
kind() {
  python3 -I -c '
import sys
d = open(sys.argv[1], "rb").read()
if d[:4] == b"\x7fELF":
    m = int.from_bytes(d[18:20], "little")
    k = {(2, 183): "aarch64", (1, 40): "arm32"}.get((d[4], m), "other")
    # The guest is the NDK build: its ELF note names Android (code.elf, also 32-bit ARM, has none).
    print(k if k != "arm32" or b"Android" in d else "arm32-not-ndk")
elif d[:4] == b"\x03\x02\x23\x07":
    print("spirv")
else:
    print("text" if b"\0" not in d else "other")' "$1"
}
need() {  # need FILE KIND
  [ -f "$1" ] || { echo "package: missing $1" >&2; exit 1; }
  k=$(kind "$1")
  [ "$k" = "$2" ] || { echo "package: $1 is $k, not $2" >&2; exit 1; }
}
scripts="run.sh pick.sh install.sh README.txt"
need "$bin/okarina-linux" aarch64
need "$bin/okarina-import" aarch64
need "$bin/okarina-ui" aarch64
need "$guest" arm32
for f in $scripts Okarina.sh; do
  need "$here/tools/linux/banana/$f" text
done
rm -rf "$out"
mkdir -p "$out/.stage"
st=$(cd "$out/.stage" && pwd)
cp "$bin/okarina-linux" "$bin/okarina-import" "$st/"
cp "$guest" "$st/libguest.so"
for f in $scripts; do cp "$here/tools/linux/banana/$f" "$st/"; done
(cd "$here" && sh tools/package-licenses.sh plus "$st")
need "$st/LICENSE" text
need "$st/THIRD-PARTY.txt" text
files="okarina-linux okarina-import libguest.so $scripts LICENSE THIRD-PARTY.txt"
if [ -f "$bin/vulkan.enabled" ]; then
  . "$here/tools/linux/vulkan/libraries.sh"
  vk=$bin/vulkan
  need "$vk/okarina-linux" aarch64
  need "$vk/libguest.so" arm32
  need "$vk/0.vert.spv" spirv
  need "$vk/0.frag.spv" spirv
  need "$vk/pan.json" text
  need "$vk/NOTICES.txt" text
  for f in $vulkan_libs; do need "$vk/$f" aarch64; done
  mkdir "$st/vulkan"
  cp "$here/tools/linux/vulkan/launch.sh" "$st/vulkan/"
  for f in okarina-linux libguest.so 0.vert.spv 0.frag.spv pan.json NOTICES.txt $vulkan_libs; do
    cp "$vk/$f" "$st/vulkan/"
    files="$files vulkan/$f"
  done
  files="$files vulkan/launch.sh"
  chmod 644 "$st"/vulkan/*
  chmod 755 "$st/vulkan/okarina-linux" "$st/vulkan/libguest.so"
  sed -i 's/^vulkan=0$/vulkan=1/' "$st/run.sh"
fi
chmod 755 "$st/okarina-linux" "$st/okarina-import" "$st/libguest.so" "$st/run.sh" "$st/pick.sh" "$st/install.sh"
chmod 644 "$st/README.txt" "$st/LICENSE" "$st/THIRD-PARTY.txt"
name=$(git -C "$here" describe --always --dirty 2>/dev/null || echo unknown)
# A launcher-only change also needs to reach play.sh install. Hash the
# inputs without their host paths so identical builds stay reproducible.
hash=$({
  sha256sum <"$here/tools/linux/banana/Okarina.sh"
  sha256sum <"$bin/okarina-ui"
  (cd "$st" && sha256sum $files)
} | sha256sum | cut -c 1-12)
version="$name $hash"
printf '%s\n' "$version" >"$st/VERSION"
chmod 644 "$st/VERSION"
tar -C "$st" --format=ustar --owner=0 --group=0 --numeric-owner --mtime=@0 -cf - $files VERSION |
  gzip -n -9 >"$out/payload.tgz"
python3 -I - "$here/tools/linux/banana/Okarina.sh" "$out/payload.tgz" "$out/Okarina.sh" "$version" "$files" "$bin/okarina-ui" "$st" <<'PYEOF'
import base64, gzip, hashlib, sys, os
head, payload, dest, version, files, ui, stage = sys.argv[1:]
h = open(head, encoding="utf-8").read()
display = open(ui, "rb").read()
h = h.replace("@DISPLAY@", base64.b64encode(gzip.compress(display, mtime=0)).decode())
h = h.replace("@DISPLAY_SUM@", hashlib.sha256(display).hexdigest())
size = sum(os.stat(os.path.join(stage, f)).st_size for f in files.split())
h = h.replace("@MIB@", str((size + 1048575) // 1048576))
p = open(payload, "rb").read()
h = h.replace("@FILES@", files)
for k in ("@VERSION@", "@SUM@", "@SKIP@"):
    assert h.count(k) == 1, k
h = h.replace("@VERSION@", version).replace("@SUM@", hashlib.sha256(p).hexdigest())
width = 12
n = len(h.replace("@SKIP@", " " * width).encode())
h = h.replace("@SKIP@", str(n).ljust(width))
b = h.encode()
assert len(b) == n
open(dest, "wb").write(b + p)
PYEOF
rm -rf "$st" "$out/payload.tgz"
cp "$here/tools/linux/banana/README.txt" "$out/README.txt"
chmod 755 "$out/Okarina.sh"
echo "package: $out/Okarina.sh ($(wc -c <"$out/Okarina.sh") bytes, version $version), $out/README.txt"
