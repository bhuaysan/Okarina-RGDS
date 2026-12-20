#!/bin/sh
# Build the builder APK without Gradle. See docs/toolchain.md for release signing.
# The game template is stored unchanged as assets/template.apk.
# Usage: sh builder-apk/build.sh [--debug] <template.apk> <out-dir>
#   release (default): not debuggable; the template must be dev.okarina.game's.
#   --debug: android:debuggable="true" (aapt2 --debug-mode); the template must be the development
#            package dev.okarina.s36game's (GameTarget: a debuggable builder builds only that one,
#            so it never reaches the owner's dev.okarina.game). Make that template with a copy of
#            app/build.sh whose TEMPLATE_PACKAGE is dev.okarina.s36game.
# Prints "BUILDER APK: PASS <out-dir>/oot3d-builder[-debug].apk".
set -eu
fail() { echo "BUILDER APK: FAIL $1" >&2; exit 1; }

# Dedicated dev.okarina.builder release certificate (docs/toolchain.md). Changing this
# breaks in-place updates unless Android also accepts the new signing lineage.
RELEASE_SHA256=5183a6c0ceb86cf6d8088e216490b1fd1a76253749daa95110ef8bc8cb100ad5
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
SDK=${ANDROID_SDK:-$HOME/Tools/android-sdk}
BT=$SDK/build-tools/35.0.0
JAR=$SDK/platforms/android-34/android.jar

# The builder distributes the template unchanged. Check its package (GameTarget)
# and reject game assets or missing notices before signing the outer APK.
if [ "$DEBUG" -eq 1 ]; then WANT=dev.okarina.s36game; NAME=oot3d-builder-debug; else WANT=dev.okarina.game; NAME=oot3d-builder; fi
HAVE=$(python3 -I -c 'import json, sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as apk:
    if any(name.startswith("assets/game/") for name in apk.namelist()):
        sys.exit("BUILDER APK: FAIL template contains game data")
    for name in ("assets/licenses/LICENSE", "assets/licenses/THIRD-PARTY.txt"):
        if name not in apk.namelist() or not apk.getinfo(name).file_size:
            sys.exit("BUILDER APK: FAIL missing or empty " + name)
    print(json.loads(apk.read("assets/template.json"))["package"])' "$TPL") ||
  fail "$TPL is not a game-free template with licenses"
[ "$HAVE" = "$WANT" ] ||
  { echo "BUILDER APK: FAIL the template is $HAVE's; a $( [ "$DEBUG" -eq 1 ] && echo debug || echo release) builder builds only $WANT"; exit 1; }

rm -rf "$OUT/classes" "$OUT/dex" "$OUT/apk" "$OUT/base.apk" "$OUT/unsigned.apk" "$OUT/aligned.apk" "$OUT/$NAME.apk"
if [ "$DEBUG" -eq 0 ]; then
  [ -f "${BUILDER_KEYSTORE:-}" ] && [ -r "$BUILDER_KEYSTORE" ] ||
    fail "release requires a readable BUILDER_KEYSTORE"
  [ -n "${BUILDER_KEY_ALIAS:-}" ] || fail "release requires BUILDER_KEY_ALIAS"
  [ -f "${BUILDER_STORE_PASS_FILE:-}" ] && [ -s "$BUILDER_STORE_PASS_FILE" ] &&
    [ -r "$BUILDER_STORE_PASS_FILE" ] || fail "release requires a readable, nonempty BUILDER_STORE_PASS_FILE"
  [ -f "${BUILDER_KEY_PASS_FILE:-}" ] && [ -s "$BUILDER_KEY_PASS_FILE" ] &&
    [ -r "$BUILDER_KEY_PASS_FILE" ] || fail "release requires a readable, nonempty BUILDER_KEY_PASS_FILE"
fi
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
APP_SHARED="Look Ui Settings SettingsText SettingsScreen GameImport SharedFolder"
# shellcheck disable=SC2046
javac --release 11 -Xlint:all -Xlint:-options -Werror -cp "$JAR" -d "$OUT/classes" \
  $(find builder-apk/src builder-apk/app/src -name '*.java' | sort) \
  $(for c in $APP_SHARED; do echo "app/src/dev/okarina/app/$c.java"; done)
find "$OUT/classes" -name '*.class' -print0 | xargs -0 "$BT/d8" --release --lib "$JAR" --min-api 33 --output "$OUT/dex"
cp "$OUT/dex/classes.dex" "$OUT/apk/"
cp "$TPL" "$OUT/apk/assets/template.apk"
# The screens' ground, as app/build.sh carries it (Look.STONE).
sh tools/package-licenses.sh android "$OUT/apk/assets/licenses"
mkdir -p "$OUT/apk/assets/ui"
cp app/ui/stone-light.jpg "$OUT/apk/assets/ui/"
cp "$OUT/base.apk" "$OUT/unsigned.apk"
(cd "$OUT/apk" && zip -q ../unsigned.apk classes.dex lib/arm64-v8a/liboot3dbuilder.so assets/ui/stone-light.jpg assets/licenses/LICENSE assets/licenses/THIRD-PARTY.txt &&
  zip -q -0 ../unsigned.apk assets/template.apk)
"$BT/zipalign" -f -p 4 "$OUT/unsigned.apk" "$OUT/aligned.apk"

# Publish only a verified APK. Never fall back to a developer key for release.
SIGNED=$OUT/signed.apk
trap 'rm -f "$SIGNED"' EXIT
if [ "$DEBUG" -eq 1 ]; then
  KS=$HOME/.android/debug.keystore
  if [ ! -f "$KS" ]; then
    mkdir -p "$HOME/.android"
    keytool -genkeypair -keystore "$KS" -storepass android -keypass android -alias androiddebugkey \
      -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US" >/dev/null 2>&1
  fi
  set -- --ks "$KS" --ks-pass pass:android --key-pass pass:android
else
  set -- --ks "$BUILDER_KEYSTORE" --ks-key-alias "$BUILDER_KEY_ALIAS" \
    --ks-pass "file:$BUILDER_STORE_PASS_FILE" --key-pass "file:$BUILDER_KEY_PASS_FILE"
fi
"$BT/apksigner" sign "$@" --v4-signing-enabled false --out "$SIGNED" "$OUT/aligned.apk" ||
  fail "signing failed (check keystore, alias and password files)"
certs=$("$BT/apksigner" verify --print-certs "$SIGNED") || fail "signature verification failed"
if [ "$DEBUG" -eq 0 ]; then
  # Exact comparison also rejects extra signers.
  actual=$(printf '%s\n' "$certs" | sed -n 's/^Signer #[0-9]* certificate SHA-256 digest: //p')
  [ "$actual" = "$RELEASE_SHA256" ] || fail "release certificate SHA-256 mismatch (expected $RELEASE_SHA256)"
fi
mv "$SIGNED" "$OUT/$NAME.apk"
echo "BUILDER APK: PASS $OUT/$NAME.apk"
