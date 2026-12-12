#!/bin/sh
# The BananaOS release folder (ROADMAP item 147 slice 6, D64): build/linux-release/okarina/ with
# exactly okarina-linux, okarina-import, libguest.so (the NDK guest, build/guest/guest), run.sh,
# pick.sh, install.sh, "Install Okarina.sh", "Uninstall Okarina.sh" (the player copies those two to
# the 3DS shelf's folder) and README.txt (tools/linux/banana/). No game data: the player's dump stays
# theirs, the import makes the rest on the card. Each file is checked for its kind (the two
# programs AArch64 ELF, the guest 32-bit ARM ELF, the rest text), nothing else is copied.
#   sh tools/linux/package.sh [--bin DIR] [--guest FILE] [OUT]
#     --bin DIR     okarina-linux and okarina-import already built (default: tools/linux/build.sh
#                   into build/linux-arm64)
#     --guest FILE  the guest (default build/guest/guest)
#     OUT           the folder to make (default build/linux-release/okarina; made anew)
set -eu
here=$(cd "$(dirname "$0")/../.." && pwd)
bin="" guest="$here/build/guest/guest" out="$here/build/linux-release/okarina"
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
else:
    print("text" if b"\0" not in d else "other")' "$1"
}
need() {  # need FILE KIND
  [ -f "$1" ] || { echo "package: missing $1" >&2; exit 1; }
  k=$(kind "$1")
  [ "$k" = "$2" ] || { echo "package: $1 is $k, not $2" >&2; exit 1; }
}
need "$bin/okarina-linux" aarch64
need "$bin/okarina-import" aarch64
need "$guest" arm32
for f in run.sh pick.sh install.sh "Install Okarina.sh" "Uninstall Okarina.sh" README.txt; do
  need "$here/tools/linux/banana/$f" text
done
rm -rf "$out"
mkdir -p "$out"
cp "$bin/okarina-linux" "$bin/okarina-import" "$out/"
cp "$guest" "$out/libguest.so"
for f in run.sh pick.sh install.sh "Install Okarina.sh" "Uninstall Okarina.sh" README.txt; do
  cp "$here/tools/linux/banana/$f" "$out/"
done
chmod 755 "$out/okarina-linux" "$out/okarina-import" "$out/libguest.so" "$out/run.sh" "$out/pick.sh" "$out/install.sh" \
  "$out/Install Okarina.sh" "$out/Uninstall Okarina.sh"
chmod 644 "$out/README.txt"
echo "package: $out ($(ls "$out" | tr '\n' '|' | sed 's/|$//; s/|/, /g'))"
