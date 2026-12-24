#!/bin/sh
# Stage the two readable files shared by the APKs and the BananaOS installer.
set -eu
target=${1:?expected android or plus}
out=${2:?expected destination directory}
sdk=${ANDROID_SDK:-$HOME/Tools/android-sdk}
ndk=${ANDROID_NDK:-$sdk/ndk/27.2.12479018}
llvm=$ndk/toolchains/llvm/prebuilt/linux-x86_64
for file in LICENSE licenses/Android.txt "$llvm/sysroot/NOTICE" "$llvm/NOTICE"; do
  [ -s "$file" ] || { echo "missing or empty license file: $file" >&2; exit 1; }
done
mkdir -p "$out"
cp LICENSE "$out/LICENSE"
{
  cat licenses/Android.txt
  printf '\n--- NDK sysroot ---\n'
  cat "$llvm/sysroot/NOTICE"
  printf '\n--- LLVM toolchain ---\n'
  cat "$llvm/NOTICE"
  case "$target" in
    android)
      printf '\n--- Android NDK shader compiler and dependencies ---\n'
      cat "$ndk/NOTICE.toolchain" ;;
    plus)
      printf '\n--- GCC runtime ---\n'
      cat licenses/Plus.txt licenses/GCC-exception.txt ;;
    *) echo "unknown license target: $target" >&2; exit 1 ;;
  esac
} >"$out/THIRD-PARTY.txt"
