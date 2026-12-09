#!/bin/sh
# The builder APK (ROADMAP item 155, D58), built without Gradle like app/build.sh (aapt2 -> javac ->
# d8 -> zip -> zipalign -> apksigner with the SDK's debug keystore). It carries the game's template
# (app/build.sh --template's oot3d-template.apk) STORED as assets/template.apk and no game data.
# Usage: sh builder-apk/build.sh [--debug] <template.apk> <out-dir>
#   release (default): not debuggable; the template must be dev.oot3dnative.game's.
#   --debug: android:debuggable="true" (aapt2 --debug-mode); the template must be the development
#            package dev.oot3dnative.s36game's (GameTarget: a debuggable builder builds only that one,
#            so it never reaches the owner's dev.oot3dnative.game). Make that template with a copy of
#            app/build.sh whose TEMPLATE_PACKAGE is dev.oot3dnative.s36game.
# Prints "BUILDER APK: PASS <out-dir>/oot3d-builder[-debug].apk".
set -eu
DEBUG=0
if [ "${1:-}" = --debug ]; then
  DEBUG=1
  shift
fi
[ $# -eq 2 ] || { echo "usage: builder-apk/build.sh [--debug] <template.apk> <out-dir>"; exit 2; }
TPL=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
OUT=$2
cd "$(dirname "$0")/.."
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
SDK=${ANDROID_SDK:-/home/ben/Tools/android-sdk}
BT=$SDK/build-tools/35.0.0
JAR=$SDK/platforms/android-34/android.jar

# The template's package must be the one this kind of builder builds (GameTarget); the core checks
# it again before every build, this only refuses a builder that could never build.
if [ "$DEBUG" -eq 1 ]; then WANT=dev.oot3dnative.s36game; NAME=oot3d-builder-debug; else WANT=dev.oot3dnative.game; NAME=oot3d-builder; fi
HAVE=$(python3 -I -c 'import json, sys, zipfile
print(json.loads(zipfile.ZipFile(sys.argv[1]).read("assets/template.json"))["package"])' "$TPL" 2>/dev/null) ||
  { echo "BUILDER APK: FAIL $TPL is no game template (no assets/template.json)"; exit 1; }
[ "$HAVE" = "$WANT" ] ||
  { echo "BUILDER APK: FAIL the template is $HAVE's; a $( [ "$DEBUG" -eq 1 ] && echo debug || echo release) builder builds only $WANT"; exit 1; }

rm -rf "$OUT/classes" "$OUT/dex" "$OUT/apk" "$OUT/base.apk" "$OUT/unsigned.apk" "$OUT/aligned.apk" "$OUT/$NAME.apk"
mkdir -p "$OUT/classes" "$OUT/dex" "$OUT/apk/assets" "$OUT/apk/lib/arm64-v8a"
# The native half (builder-apk/jni/dump.cpp, item 155 step 4): the dump's check, code.elf and
# icon by romtool's core, compiled as app/build.sh compiles it into the app (NDK aarch64,
# -DROMTOOL_NO_MAIN, no exceptions or RTTI); --no-undefined: a missing source fails here.
NDK_BIN=$SDK/ndk/27.2.12479018/toolchains/llvm/prebuilt/linux-x86_64/bin
"$NDK_BIN/aarch64-linux-android33-clang++" -std=c++20 -O2 -shared -fPIC -Wall -Wextra -Werror \
  -fno-exceptions -fno-rtti -I romtool/src -DROMTOOL_NO_MAIN -Wl,--no-undefined \
  -o "$OUT/liboot3dbuilder.unstripped.so" builder-apk/jni/dump.cpp romtool/src/romtool.cpp -static-libstdc++
"$NDK_BIN/llvm-strip" --strip-debug -o "$OUT/apk/lib/arm64-v8a/liboot3dbuilder.so" "$OUT/liboot3dbuilder.unstripped.so"
if [ "$DEBUG" -eq 1 ]; then
  "$BT/aapt2" link -o "$OUT/base.apk" --manifest builder-apk/AndroidManifest.xml -I "$JAR" --debug-mode
else
  "$BT/aapt2" link -o "$OUT/base.apk" --manifest builder-apk/AndroidManifest.xml -I "$JAR"
fi
# The core (no android.*), the app layer, and the app's screen pieces the builder's screens share
# as they are (item 155 step 4: the look, the settings screen, the import's refusal words);
# -Werror as tests/builder-apk compiles the core.
APP_SHARED="Look Ui Settings SettingsText SettingsScreen GameImport"
# shellcheck disable=SC2046
javac --release 11 -Xlint:all -Xlint:-options -Werror -cp "$JAR" -d "$OUT/classes" \
  $(find builder-apk/src builder-apk/app/src -name '*.java' | sort) \
  $(for c in $APP_SHARED; do echo "app/src/dev/oot3dnative/app/$c.java"; done)
find "$OUT/classes" -name '*.class' -print0 | xargs -0 "$BT/d8" --release --lib "$JAR" --min-api 33 --output "$OUT/dex"
cp "$OUT/dex/classes.dex" "$OUT/apk/"
cp "$TPL" "$OUT/apk/assets/template.apk"
# The screens' ground, as app/build.sh carries it (Look.STONE).
mkdir -p "$OUT/apk/assets/ui"
cp app/ui/stone-light.jpg "$OUT/apk/assets/ui/"
cp "$OUT/base.apk" "$OUT/unsigned.apk"
(cd "$OUT/apk" && zip -q ../unsigned.apk classes.dex lib/arm64-v8a/liboot3dbuilder.so assets/ui/stone-light.jpg &&
  zip -q -0 ../unsigned.apk assets/template.apk)
"$BT/zipalign" -f -p 4 "$OUT/unsigned.apk" "$OUT/aligned.apk"

KS=$HOME/.android/debug.keystore
if [ ! -f "$KS" ]; then
  mkdir -p "$HOME/.android"
  keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias androiddebugkey \
    -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US" >/dev/null 2>&1
fi
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
  --out "$OUT/$NAME.apk" "$OUT/aligned.apk"
"$BT/apksigner" verify "$OUT/$NAME.apk"
echo "BUILDER APK: PASS $OUT/$NAME.apk"
