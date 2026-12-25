#!/bin/sh
# Build the app's APK without Gradle, as spikes S8, S11 and S13 did (aapt2 -> javac -> d8 -> zip
# -> zipalign -> apksigner), plus the native library (NDK aarch64, runtime/pica and its GL half)
# and, in the arm64 library directory the installer extracts (S8), both guests and the
# synthetic program it runs (tests/guest/f_boundary_draw.c; no game data).
# Usage: sh app/build.sh <out-dir>     (ANDROID_SDK may override the SDK)
# Prints "APP BUILD: PASS <out-dir>/oot3d.apk". The debug keystore is the SDK's standard one in
# ~/.android and never enters the repo.
#        sh app/build.sh --template [--version-code N] <out-dir>
#        sh app/build.sh --launcher [--version-code N] <out-dir>
# The standalone player imports a card directly. Okarina.apk uses the local
# debug certificate for testing. Sign aligned.apk separately for distribution.
# The template for the APK builder and the release shell (docs/builder.md): package dev.okarina.game,
# not debuggable, without the synthetic program,
# unsigned and zipaligned, with assets/template.json. The builder adds assets/game/ and
# assets/settings.properties and signs; `oot3d-builder shell` signs it as it is (the release
# shell, which imports the ROM on the device). N is the APK's versionCode (default 1): a shell
# that replaces an installed one needs one at least as high.
# Prints "APP TEMPLATE: PASS <out-dir>/oot3d-template.apk".
set -eu
TEMPLATE=0
TEMPLATE_VERSION_CODE=1
LAUNCHER=0
if [ "${1:-}" = --launcher ]; then LAUNCHER=1; fi
if [ "${1:-}" = --template ] || [ "$LAUNCHER" = 1 ]; then
  TEMPLATE=1
  shift
  if [ "${1:-}" = --version-code ]; then
    TEMPLATE_VERSION_CODE=${2:?usage: app/build.sh --template [--version-code N] <out-dir>}
    shift 2
    case $TEMPLATE_VERSION_CODE in
      ''|*[!0-9]*|0*) echo "APP TEMPLATE: FAIL --version-code wants a whole number from 1"; exit 1 ;;
    esac
  fi
fi
OUT=${1:?usage: app/build.sh [--template|--launcher [--version-code N]] <out-dir>}
# Nothing after the out-dir: a --version-code there would be dropped and the build still pass.
[ $# -eq 1 ] || { echo "usage: app/build.sh [--template|--launcher [--version-code N]] <out-dir> (nothing after it)"; exit 2; }
# The template's format (assets/template.json "template": what the builder may expect inside) and
# its version code; the builder refuses a template whose number it does not know. Format 3: the
# template may come signed as the release shell (builder/oot3d_builder/apk.py).
TEMPLATE_FORMAT=3
TEMPLATE_PACKAGE=dev.okarina.game
if [ "$LAUNCHER" = 1 ]; then TEMPLATE_PACKAGE=dev.okarina.launcher; fi
cd "$(dirname "$0")/.."
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
SDK=${ANDROID_SDK:-$HOME/Tools/android-sdk}
BT=$SDK/build-tools/35.0.0
JAR=$SDK/platforms/android-34/android.jar
BIN=$SDK/ndk/27.2.12479018/toolchains/llvm/prebuilt/linux-x86_64/bin
LIB=$OUT/apk/lib/arm64-v8a
rm -rf "$OUT/classes" "$OUT/dex" "$OUT/apk"
mkdir -p "$OUT/classes" "$OUT/dex" "$LIB" "$OUT/guest"

# The guest and its program, built the way tests/run.sh builds them.
sh tools/build-guest.sh "$OUT/guest" >/dev/null
cp "$OUT/guest/guest" "$LIB/libguest.so"
# The one for a CPU without 32-bit state (the RG DDS), which translates the game's code; the app
# picks on the device (app/jni/guest_pick.h). Without its debug information: 1.2 MB, not 4.
sh tools/build-guest64.sh "$OUT/guest" >/dev/null
"$BIN/llvm-strip" --strip-debug -o "$LIB/libguest64.so" "$OUT/guest/guest64"
if [ "$TEMPLATE" -eq 0 ]; then
  sh tests/guest/build.sh "$OUT/guest" >/dev/null
  cp "$OUT/guest/f_boundary_draw.elf" "$LIB/libf_boundary_draw.so"
fi

# The native library: every runtime/pica source, the replay's GL half without its two programs
# (headless egl.cpp only links), the app, and romtool's core for the import
# (romtool.cpp without its main, romcore.h). --no-undefined: a missing source fails the build,
# not the library's load on the device.
PICA=$(ls runtime/pica/*.cpp runtime/pica/replay/*.cpp | grep -v -e '/replay/main.cpp$' -e '/replay/live.cpp$')
# The mode follows the build, nothing else. Every
# release build (the template, so every app the builder makes from it) is the player's mode - a
# renderer's draw STOP is left out and the game plays on (app/jni/app.cpp) - with no switch to
# turn it off; the developer build keeps the hard STOP, as every host tool does.
MODE=
[ "$TEMPLATE" -eq 1 ] && MODE=-DOOT3D_PLAYER_MODE=1
[ "$LAUNCHER" = 1 ] && MODE="$MODE -DOKARINA_LAUNCHER"
# Both guests publish the same draw stream. Only the arm64 app needs Vulkan.
VK=tools/linux/vulkan
VKFLAGS="-DBOSS_GAME -DBOSS_REPLAY -DPLUS_VULKAN -DVK_USE_PLATFORM_ANDROID_KHR
         -DPLAY_PREPARE -DLIVE_CATALOG -I$VK -Iapp/jni -Ibuild/android-shaderc/include"
NDK=$SDK/ndk/27.2.12479018
SHADERC=$PWD/build/android-shaderc
mkdir -p "$SHADERC"
"$NDK/ndk-build" -C "$NDK/sources/third_party/shaderc" NDK_PROJECT_PATH=. \
  APP_BUILD_SCRIPT=Android.mk NDK_OUT="$SHADERC/obj" NDK_LIBS_OUT="$SHADERC/lib" \
  APP_ABI=arm64-v8a APP_PLATFORM=android-26 APP_STL=c++_static -j"$(sh tools/jobs.sh)" \
  libshaderc_combined
sh tools/compile.sh "$BIN/clang" --target=aarch64-linux-android34 -O2 -g1 -fPIC \
  -Wall -Wextra -Werror -Wno-unused-function $VKFLAGS -c "$VK/boss-vk.c" -o "$OUT/vulkan.o"
. tools/ndk-link.sh
ndk_link "$BIN/aarch64-linux-android34-clang++" "$OUT/liboot3d.unstripped.so" \
  "-std=c++20 -O2 -fPIC -Wall -Wextra -Werror -g1 -fno-exceptions -fno-rtti
   -I runtime/pica -I runtime/pica/replay -I romtool/src -DROMTOOL_NO_MAIN $MODE $VKFLAGS" \
  "-shared -Wl,--no-undefined -landroid -ljnigraphics -llog -lEGL -lGLESv3 -laaudio -lvulkan -static-libstdc++" \
  app/jni/launcher.cpp app/jni/vulkan_android.cpp "$VK/replay-native.cpp" "$VK/play-shader.cpp" "$VK/live-catalog.cpp" \
  app/jni/app.cpp app/jni/app_android.cpp app/jni/audio.cpp app/jni/input.cpp app/jni/input_core.cpp \
  app/jni/motion.cpp app/jni/motion_core.cpp app/jni/import.cpp app/jni/shaders.cpp app/jni/shader_link.cpp romtool/src/romtool.cpp app/linux/text.cpp $PICA \
  "$OUT/vulkan.o" "$SHADERC/lib/c++_static/arm64-v8a/libshaderc.a"
# The APK carries the library without its line tables; the one with them (-g1: function names and
# source lines, no change to the code) stays beside it for tools/device-profile.sh --target app.
"$BIN/llvm-strip" --strip-debug -o "$LIB/liboot3d.so" "$OUT/liboot3d.unstripped.so"
# The library's mode, by the line only that mode's code logs at a run's start (app.cpp).
if [ "$TEMPLATE" -eq 1 ]; then WANT="player mode: a draw"; else WANT="developer mode: a renderer STOP"; fi
grep -q -a "$WANT" "$LIB/liboot3d.so" ||
  { echo "APP BUILD: FAIL the native library is not built in the mode of this build ($WANT)"; exit 1; }

MANIFEST=app/AndroidManifest.xml
if [ "$TEMPLATE" -eq 1 ]; then
  # The release manifest is the developer one with three changes: the package, the activity's
  # class by its full name (the class stays dev.okarina.app.Main, which the native library's
  # symbols name), and no debuggable flag. Only Main is a launcher entry (the
  # builder and the game); only the builder template exports SettingsScreen.
  MANIFEST=$OUT/AndroidManifest.xml
  sed -e "s|package=\"dev.okarina.app\" android:versionCode=\"1\"|package=\"$TEMPLATE_PACKAGE\" android:versionCode=\"$TEMPLATE_VERSION_CODE\"|" \
      -e 's| android:debuggable="true"||' \
      -e 's|android:name="\.Main"|android:name="dev.okarina.app.Main"|' \
      -e 's|android:name="\.SettingsScreen"|android:name="dev.okarina.app.SettingsScreen"|' \
      -e 's|android:label="Okarina RGDS Settings"|android:label="@string/settings_label"|' \
      -e 's|<application |<application android:icon="@mipmap/ic_launcher" |' \
      -e '/android:name="dev.okarina.app.Main"/,/Fullscreen" \/>/ s|android:theme="@android:style/Theme.NoTitleBar.Fullscreen" />|android:theme="@android:style/Theme.NoTitleBar.Fullscreen">\
            <intent-filter>\
                <action android:name="android.intent.action.MAIN" />\
                <category android:name="android.intent.category.LAUNCHER" />\
            </intent-filter>\
        </activity>|' \
      app/AndroidManifest.xml >"$MANIFEST"
  if [ "$LAUNCHER" = 1 ]; then
    sed -i -e 's/android:label="Okarina RGDS"/android:label="Okarina"/' \
           -e 's/android:versionName="[^"]*"/android:versionName="0.0.4"/' \
           -e '/<activity android:name="dev.okarina.app.SettingsScreen"/,/\/>/d' "$MANIFEST"
  fi
  grep -q "package=\"$TEMPLATE_PACKAGE\"" "$MANIFEST" && ! grep -q debuggable "$MANIFEST" &&
    grep -q 'android:name="dev.okarina.app.Main"' "$MANIFEST" &&
    grep -q 'android.intent.category.LAUNCHER' "$MANIFEST" && grep -q '@mipmap/ic_launcher' "$MANIFEST" &&
    [ "$(grep -c 'android.intent.category.LAUNCHER' "$MANIFEST")" -eq 1 ] &&
    [ "$(grep -c 'android:name="dev.okarina.app.SettingsScreen"' "$MANIFEST")" -eq "$((1 - LAUNCHER))" ] ||
    { echo "APP TEMPLATE: FAIL the release manifest was not made from app/AndroidManifest.xml"; exit 1; }
fi
if [ "$TEMPLATE" -eq 1 ]; then
  # The launcher icon: a placeholder of our own (builder/oot3d_builder/icon.py), which the builder
  # replaces with the dump's own icon; the template names its path in assets/template.json.
  rm -rf "$OUT/res" "$OUT/res.flat.zip"
  mkdir -p "$OUT/res/mipmap-mdpi"
  PYTHONPATH=builder python3 -m oot3d_builder.icon "$OUT/res/mipmap-mdpi/ic_launcher.png"
  # The settings screen's label (its task title, not a launcher entry), English and German.
  mkdir -p "$OUT/res/values" "$OUT/res/values-de"
  printf '<resources><string name="settings_label">Okarina RGDS Settings</string></resources>\n' \
    >"$OUT/res/values/strings.xml"
  printf '<resources><string name="settings_label">Okarina RGDS Einstellungen</string></resources>\n' \
    >"$OUT/res/values-de/strings.xml"
  # --no-crunch: the PNG goes in as written (the builder swaps its bytes, not a resource).
  "$BT/aapt2" compile --no-crunch --dir "$OUT/res" -o "$OUT/res.flat.zip"
  "$BT/aapt2" link -o "$OUT/base.apk" --manifest "$MANIFEST" -I "$JAR" -R "$OUT/res.flat.zip" \
    --auto-add-overlay
else
  "$BT/aapt2" link -o "$OUT/base.apk" --manifest "$MANIFEST" -I "$JAR"
fi
javac --release 11 -Xlint:-options -cp "$JAR" -d "$OUT/classes" \
  app/src/dev/okarina/app/GameStore.java app/src/dev/okarina/app/Launcher.java app/src/dev/okarina/app/Main.java app/src/dev/okarina/app/Input.java \
  app/src/dev/okarina/app/Settings.java app/src/dev/okarina/app/Volume.java \
  app/src/dev/okarina/app/GameImport.java app/src/dev/okarina/app/SettingsScreen.java \
  app/src/dev/okarina/app/SettingsText.java app/src/dev/okarina/app/Look.java \
  app/src/dev/okarina/app/Ui.java app/src/dev/okarina/app/Shaders.java \
  app/src/dev/okarina/app/Pad.java app/src/dev/okarina/app/SharedFolder.java
# xargs -0: the path may hold spaces (a checkout under "3DS Port OoT"), which a $(find) would split.
find "$OUT/classes" -name '*.class' -print0 |
  xargs -0 "$BT/d8" --lib "$JAR" --min-api 26 --output "$OUT/dex"
cp "$OUT/dex/classes.dex" "$OUT/apk/"
cp "$OUT/base.apk" "$OUT/unsigned.apk"
# The app's own screens' background (docs/builder.md "The look on the device"): the light stone,
# made from builder/oot3d_builder/stone.jpg (the one-off script that made it is in the git history). Both builds carry it.
sh tools/package-licenses.sh android "$OUT/apk/assets/licenses"
mkdir -p "$OUT/apk/assets/ui"
cp app/ui/stone-light.jpg "$OUT/apk/assets/ui/"
if [ "$TEMPLATE" -eq 1 ] && [ "$LAUNCHER" = 0 ]; then
  ICON=$(unzip -Z1 "$OUT/base.apk" | grep -x 'res/mipmap-mdpi[^/]*/ic_launcher.png') ||
    { echo "APP TEMPLATE: FAIL no launcher icon in the linked resources"; exit 1; }
  printf '{"template": %s, "package": "%s", "versionCode": %s, "icon": "%s"}\n' "$TEMPLATE_FORMAT" \
    "$TEMPLATE_PACKAGE" "$TEMPLATE_VERSION_CODE" "$ICON" >"$OUT/apk/assets/template.json"
  (cd "$OUT/apk" && zip -q -r ../unsigned.apk classes.dex lib assets)
  rm -f "$OUT/oot3d-template.apk"
  "$BT/zipalign" -f -p 4 "$OUT/unsigned.apk" "$OUT/oot3d-template.apk"
  "$BT/zipalign" -c -p 4 "$OUT/oot3d-template.apk"
  echo "APP TEMPLATE: PASS $OUT/oot3d-template.apk"
  exit 0
fi
(cd "$OUT/apk" && zip -q -r ../unsigned.apk classes.dex lib assets)
"$BT/zipalign" -f -p 4 "$OUT/unsigned.apk" "$OUT/aligned.apk"

NAME=oot3d
if [ "$LAUNCHER" = 1 ]; then NAME=Okarina; fi
KS=$HOME/.android/debug.keystore
if [ ! -f "$KS" ]; then
  mkdir -p "$HOME/.android"
  keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias androiddebugkey \
    -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US" >/dev/null 2>&1
fi
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
  --out "$OUT/$NAME.apk" "$OUT/aligned.apk"
"$BT/apksigner" verify "$OUT/$NAME.apk"
echo "APP BUILD: PASS $OUT/$NAME.apk"
