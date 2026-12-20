#!/bin/sh
# tests/builder-apk: the builder APK's core (builder-apk/src) on the host
# JVM, judged by the SDK's apksigner and zipalign and compared byte for byte with the PC builder
# (builder/oot3d_builder, the reference) on synthetic inputs (tests/builder-apk/pyref.py; no ROM
# data). Run by tests/run.sh, or alone: sh tests/builder-apk/run.sh
# CORE: the core's sources under test (a mutant copy in revert experiments); default the checkout's.
. "$(dirname "$0")/../lib.sh"

W=$FIX/builder-apk
CORE=${CORE:-builder-apk/src}
rm -rf "$W"
mkdir -p "$W/classes"
SDK=${ANDROID_SDK:-$HOME/Tools/android-sdk}
BT=$SDK/build-tools/35.0.0
# Without the SDK nothing judges the signature: the area fails rather than pass on less.
{ [ -x "$BT/apksigner" ] && [ -x "$BT/zipalign" ]; } ||
  { echo "FAIL: no apksigner/zipalign at $BT (ANDROID_SDK): the signature cannot be judged"; fail=1; }

# (1) The core runs on the host JVM and on the device: no android.* import in it.
if grep -rn '^import android\.' "$CORE" >"$W/android.txt"; then
  echo "FAIL: the core imports android.* (it must compile on the host JVM):"; sed 's/^/      /' "$W/android.txt"; fail=1
else
  echo "ok:   the core has no android.* import"
fi
if javac --release 11 -Xlint:all -Werror -d "$W/classes" $(find "$CORE" tests/builder-apk -name '*.java' | sort) \
     app/src/dev/okarina/app/SharedFolder.java >"$W/javac.txt" 2>&1; then
  echo "ok:   the core and its tests compile for Java 11 without warnings"
else
  echo "FAIL: javac:"; sed 's/^/      /' "$W/javac.txt" | head -n 20; fail=1
  area_done builder-apk
fi
J="java -cp $W/classes"

python3 tests/builder-apk/pyref.py key "$W/key-a"
python3 tests/builder-apk/pyref.py key "$W/key-b"
python3 tests/builder-apk/pyref.py zips "$W/zips"

verify() { # verify <label> <apk>: apksigner says v2 verified, zipalign -c -p 4 passes
  if "$BT/apksigner" verify -v --min-sdk-version 26 "$2" >"$W/v.txt" 2>&1 &&
     grep -q 'Verified using v2 scheme (APK Signature Scheme v2): true' "$W/v.txt" &&
     "$BT/zipalign" -c -p 4 "$2" >>"$W/v.txt" 2>&1; then
    echo "ok:   $1: apksigner verify (v2) and zipalign -c -p 4 pass"
  else
    echo "FAIL: $1: apksigner/zipalign:"; sed 's/^/      /' "$W/v.txt" | tail -n 8; fail=1
  fi
}

# (2) The signer (V2Signer, seam): for three zips (section 1 under one chunk, exactly two, over
# three with an odd tail) the streamed signature verifies and is byte-identical to sign.py's with
# the same key (RSASSA-PKCS1-v1_5 is deterministic).
for z in small exact multi; do
  if $J dev.okarina.builder.SignZip "$W/zips/$z.zip" "$W/key-a/signing-key.pem" "$W/$z-java.apk" >"$W/sign.txt" 2>&1; then
    verify "signer, $z.zip" "$W/$z-java.apk"
    python3 tests/builder-apk/pyref.py sign "$W/zips/$z.zip" "$W/key-a" "$W/$z-py.apk"
    if cmp -s "$W/$z-java.apk" "$W/$z-py.apk"; then
      echo "ok:   signer, $z.zip: byte-identical to sign.py's ($(stat -c %s "$W/$z-java.apk") bytes)"
    else
      echo "FAIL: signer, $z.zip: differs from sign.py's: $(cmp "$W/$z-java.apk" "$W/$z-py.apk" 2>&1 | head -n 1)"; fail=1
    fi
  else
    echo "FAIL: signer, $z.zip:"; sed 's/^/      /' "$W/sign.txt" | tail -n 8; fail=1
  fi
done
if $J dev.okarina.builder.V2SignerTest "$W/key-a/signing-key.pem" "$W/key-b/signing-key.pem" >"$W/t.txt" 2>&1 &&
   [ "$(tail -n 1 "$W/t.txt")" = "PASS v2signer" ]; then
  echo "ok:   V2SignerTest: $(grep -c '^ok:' "$W/t.txt") checks (refusals: another key's certificate, too long, too short, a wrong end record, twice, Zip64; the promised length)"
else
  echo "FAIL: V2SignerTest:"; sed 's/^/      /' "$W/t.txt" | tail -n 12; fail=1
fi

# (2b) The player's key (PlayerKey, item 155 step 3): made on the first build, the same on the
# second, refused when damaged; the file it keeps is the PC builder's format: keys.py loads it and
# signs with it, byte-identical to the core's signature, and apksigner verifies both.
rm -rf "$W/pk"; mkdir -p "$W/pk"
if $J dev.okarina.builder.PlayerKeyTest "$W/pk" "$W/key-a" "$W/key-b" >"$W/t.txt" 2>&1 &&
   [ "$(tail -n 1 "$W/t.txt")" = "PASS playerkey" ]; then
  echo "ok:   PlayerKeyTest: $(grep -c '^ok:' "$W/t.txt") checks (made once and reused, the certificate, the PC builder's file, damaged files refused and kept, a race)"
  if $J dev.okarina.builder.SignZip "$W/zips/multi.zip" "$W/pk/signing-key.pem" "$W/pk-java.apk" >"$W/sign.txt" 2>&1 &&
     python3 tests/builder-apk/pyref.py sign "$W/zips/multi.zip" "$W/pk" "$W/pk-py.apk" >>"$W/sign.txt" 2>&1; then
    verify "signed with the key PlayerKey made" "$W/pk-java.apk"
    if cmp -s "$W/pk-java.apk" "$W/pk-py.apk"; then
      echo "ok:   keys.py loads the key PlayerKey made and signs byte-identically with it"
    else
      echo "FAIL: keys.py's signature with PlayerKey's key differs from the core's"; fail=1
    fi
  else
    echo "FAIL: signing with the key PlayerKey made:"; sed 's/^/      /' "$W/sign.txt" | tail -n 8; fail=1
  fi
else
  echo "FAIL: PlayerKeyTest:"; sed 's/^/      /' "$W/t.txt" | tail -n 12; fail=1
fi

# (2c) The driver's decisions (InstallDecision, BuildRequest): install, update or reinstall
# needed; the one-shot request; the settings, whose defaults are the PC builder's file but for
# its first (comment) line.
if $J dev.okarina.builder.DriverTest "$W/settings-default.properties" "$W/key-a/signing-key.pem" \
     "$W/key-b/signing-key.pem" >"$W/t.txt" 2>&1 && [ "$(tail -n 1 "$W/t.txt")" = "PASS driver" ]; then
  echo "ok:   DriverTest: $(grep -c '^ok:' "$W/t.txt") checks (install/update/reinstall needed, one-shot request, settings)"
else
  echo "FAIL: DriverTest:"; sed 's/^/      /' "$W/t.txt" | tail -n 12; fail=1
fi
if $J dev.okarina.builder.FlowTest >"$W/t.txt" 2>&1 && [ "$(tail -n 1 "$W/t.txt")" = "PASS flow" ]; then
  echo "ok:   FlowTest: $(grep -c '^ok:' "$W/t.txt") checks (the screens' order; no access, a refused shared folder (item 160), no dump, refused, no space, no install permission held and continued, failed, cancelled, reinstall; words EN/DE; the settings file as the request's)"
else
  echo "FAIL: FlowTest:"; grep '^FAIL' "$W/t.txt" | sed 's/^/      /' | head -n 12; tail -n 3 "$W/t.txt" | sed 's/^/      /'; fail=1
fi
if $J dev.okarina.builder.FlowEdgeTest >"$W/t.txt" 2>&1 && [ "$(tail -n 1 "$W/t.txt")" = "PASS flow-edge" ]; then
  echo "ok:   FlowEdgeTest: $(grep -c '^ok:' "$W/t.txt") checks (a held build goes on only when access, dump, space and permission all hold again; nothing starts while busy)"
else
  echo "FAIL: FlowEdgeTest:"; grep '^FAIL' "$W/t.txt" | sed 's/^/      /' | head -n 12; tail -n 3 "$W/t.txt" | sed 's/^/      /'; fail=1
fi
if PYTHONPATH=builder python3 -I -c 'import sys; sys.path.insert(0, "builder"); from oot3d_builder.settings import Settings
sys.stdout.buffer.write(Settings().properties())' >"$W/settings-pc.properties" 2>&1 &&
   [ "$(tail -n +2 "$W/settings-pc.properties")" = "$(tail -n +2 "$W/settings-default.properties")" ]; then
  echo "ok:   the builder APK's default settings are the PC builder's (but its comment line)"
else
  echo "FAIL: default settings differ from the PC builder's:"; diff "$W/settings-pc.properties" "$W/settings-default.properties" | sed 's/^/      /'; fail=1
fi

# (3) The game APK (GameApk): from the synthetic template (deflated and stored entries, a 1.5 MiB
# .so), the same template written with data descriptors, and the signed release shell, each with
# and without the dump's icon: the APK verifies, its romfs.bin is STORED, 4-byte aligned and the
# dump's range byte for byte, and it is byte-identical to the PC builder's (apk.py + sign.py) from
# the same inputs and key, its deflate given the core's compressed bytes (pyref.py deflated_from:
# DEFLATE output differs between zlib implementations; the bytes are checked to inflate to the input).
python3 tests/builder-apk/pyref.py inputs "$W/in" "$W/key-a"
read -r OFF SIZE <"$W/in/range.txt"
for t in template template-dd template-signed; do
  for ic in "" "$W/in/icon.png"; do
    label="game APK from $t.apk${ic:+ with the dump's icon}"
    if $J dev.okarina.builder.HostBuild "$W/in/$t.apk" "$W/in/settings.properties" "$W/in/code.elf" \
         "$W/in/dump.bin" "$OFF" "$SIZE" "$W/key-a/signing-key.pem" "$W/game.apk" $ic >"$W/b.txt" 2>&1; then
      verify "$label" "$W/game.apk"
      if python3 tests/builder-apk/pyref.py check "$W/game.apk" "$W/in/dump.bin" "$OFF" "$SIZE" \
           "$W/in/settings.properties" "$W/in/code.elf" $ic >"$W/c.txt" 2>&1; then
        echo "ok:   $label: $(cut -d' ' -f3- "$W/c.txt"), code.elf and settings inflate to their inputs"
      else
        echo "FAIL: $label:"; sed 's/^/      /' "$W/c.txt"; fail=1
      fi
      if python3 tests/builder-apk/pyref.py build --deflated-from "$W/game.apk" "$W/in/$t.apk" "$W/in/settings.properties" \
           "$W/in/code.elf" "$W/in/dump.bin" "$OFF" "$SIZE" "$W/key-a" "$W/game-py.apk" $ic >"$W/p.txt" 2>&1 &&
         cmp -s "$W/game.apk" "$W/game-py.apk"; then
        echo "ok:   $label: byte-identical to the PC builder's ($(stat -c %s "$W/game.apk") bytes)"
      else
        echo "FAIL: $label: differs from the PC builder's: $(cat "$W/p.txt"; cmp "$W/game.apk" "$W/game-py.apk" 2>&1 | head -n 1)"; fail=1
      fi
    else
      echo "FAIL: $label:"; sed 's/^/      /' "$W/b.txt" | tail -n 8; fail=1
    fi
  done
done
if $J dev.okarina.builder.GameApkTest "$W/in" "$W/key-a/signing-key.pem" >"$W/t.txt" 2>&1 &&
   [ "$(tail -n 1 "$W/t.txt")" = "PASS gameapk" ]; then
  echo "ok:   GameApkTest: $(grep -c '^ok:' "$W/t.txt") checks (ten refused templates, size(), a RomFS changed or short, Zip64 at plan)"
else
  echo "FAIL: GameApkTest:"; sed 's/^/      /' "$W/t.txt" | tail -n 12; fail=1
fi

# (4) The builder APK itself (builder-apk/build.sh, item 155 step 3): a release builder from the
# synthetic dev.okarina.game template and a debug builder from the development one build and
# verify; each refuses the other's template; the release one is not debuggable, the debug one is
# (GameTarget's pin); the template is carried STORED and unchanged, the key is never backed up,
# and the driver activity only the adb shell may start (android.permission.DUMP).
A=$W/builder-out
badging() { "$BT/aapt2" dump badging "$1" 2>/dev/null; }
# Empty stand-ins must be ignored and rejected even if force-added.
guard=$PWD/tools/guard-repo.sh
mkdir "$W/guard"
cp .gitignore "$W/guard/"
if (
  unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE
  cd "$W/guard" && git init -q || exit 1
  for file in builder.p12 builder.pfx store-password key-password; do
    touch "$file" && git check-ignore -q "$file" && git add -f "$file" || exit 1
    if sh "$guard" >guard.log 2>&1 || ! grep -Fq "$file" guard.log; then exit 1; fi
  done
); then
  echo "ok:   release keystores and password files are ignored and refused by the guard"
else
  echo "FAIL: signing material could enter the repository"; fail=1
fi

# Use a private copy of the build script with a disposable pin. The real release
# pin must reject this same key. Never read a developer's signing configuration.
unset BUILDER_KEYSTORE BUILDER_KEY_ALIAS BUILDER_STORE_PASS_FILE BUILDER_KEY_PASS_FILE
if sh builder-apk/build.sh "$W/in/template-game.apk" "$W/refused" >"$W/r.txt" 2>&1 ||
   ! grep -q 'FAIL template contains game data' "$W/r.txt"; then
  echo "FAIL: builder packaging must reject a game APK before signing"; fail=1
fi
cp "$W/in/template.apk" "$W/unlicensed.apk"
zip -qd "$W/unlicensed.apk" assets/licenses/THIRD-PARTY.txt
if sh builder-apk/build.sh "$W/unlicensed.apk" "$W/refused" >"$W/r.txt" 2>&1 ||
   ! grep -q 'FAIL missing or empty assets/licenses/THIRD-PARTY.txt' "$W/r.txt"; then
  echo "FAIL: builder packaging must reject missing template notices"; fail=1
fi
S=$(realpath "$W")/signing
mkdir -p "$S/home-a" "$S/home-b"
export ANDROID_SDK="$SDK"
export HOME="$S/home-a"
if sh builder-apk/build.sh "$W/in/template.apk" "$W/refused" >"$W/r.txt" 2>&1 ||
   ! grep -q 'FAIL .*BUILDER_KEYSTORE' "$W/r.txt" || [ -e "$W/refused/oot3d-builder.apk" ]; then
  echo "FAIL: release must require explicit signing configuration"; fail=1
fi
printf '%s\n' disposable >"$S/password"
export BUILDER_KEYSTORE="$S/test.jks" BUILDER_KEY_ALIAS=test
cp "$S/password" "$S/key-password"
export BUILDER_STORE_PASS_FILE="$S/password" BUILDER_KEY_PASS_FILE="$S/key-password"
keytool -genkeypair -keystore "$BUILDER_KEYSTORE" -alias test -storepass:file "$S/password" \
  -keypass:file "$S/password" -keyalg RSA -dname CN=Fixture >"$W/keytool.txt" 2>&1
keytool -exportcert -keystore "$BUILDER_KEYSTORE" -alias test -storepass:file "$S/password" -file "$S/cert.der"
pin=$(sha256sum "$S/cert.der" | cut -d' ' -f1)
cp -R builder-apk "$S/"
ln -s "$PWD/app" "$PWD/romtool" "$PWD/LICENSE" "$PWD/licenses" "$PWD/tools" "$S/"
sed -i "s/^RELEASE_SHA256=.*/RELEASE_SHA256=$pin/" "$S/builder-apk/build.sh"
release_fixture() {
  sh "$S/builder-apk/build.sh" "$W/in/template.apk" "$(realpath -m "$1")"
}
certificate() {
  "$BT/apksigner" verify --print-certs "$1" >"$W/certs.txt" 2>&1 || return 1
  sed -n 's/^Signer #1 certificate SHA-256 digest: //p' "$W/certs.txt"
}
if sh builder-apk/build.sh "$W/in/template.apk" "$W/refused" >"$W/r.txt" 2>&1 ||
   ! grep -q 'FAIL release certificate SHA-256 mismatch' "$W/r.txt" ||
   [ -e "$W/refused/oot3d-builder.apk" ] || [ -e "$W/refused/signed.apk" ]; then
  echo "FAIL: release accepted a foreign certificate or left a signed APK"; fail=1
fi
if release_fixture "$A" >"$W/ba.txt" 2>&1 &&
   [ "$(certificate "$A/oot3d-builder.apk")" = "$pin" ] &&
   HOME="$S/home-b" release_fixture "$S/second" >>"$W/ba.txt" 2>&1 &&
   [ "$(certificate "$S/second/oot3d-builder.apk")" = "$pin" ] &&
   [ ! -e "$S/home-a/.android/debug.keystore" ] && [ ! -e "$S/home-b/.android/debug.keystore" ] &&
   sh builder-apk/build.sh --debug "$W/in/template-dev.apk" "$A" >>"$W/ba.txt" 2>&1 &&
   [ "$(certificate "$A/oot3d-builder-debug.apk")" != "$pin" ] &&
   tail -n 1 "$W/ba.txt" | grep -q '^BUILDER APK: PASS '; then
  echo "ok:   two clean release profiles use the pinned certificate, debug signs separately"
  if ! python3 -I tests/app/check-licenses.py "$A/oot3d-builder.apk" "$A/oot3d-builder-debug.apk"; then
    echo "FAIL: builder APK license bundle"; fail=1
  fi
  verify "the release builder APK" "$A/oot3d-builder.apk"
  verify "the debug builder APK" "$A/oot3d-builder-debug.apk"
  if badging "$A/oot3d-builder.apk" | grep -q "^package: name='dev.okarina.builder'" &&
     ! badging "$A/oot3d-builder.apk" | grep -q '^application-debuggable' &&
     badging "$A/oot3d-builder-debug.apk" | grep -q '^application-debuggable'; then
    echo "ok:   builder APK: package dev.okarina.builder; release not debuggable, debug debuggable"
  else
    echo "FAIL: builder APK: package or debuggable flag wrong"; fail=1
  fi
  "$BT/aapt2" dump xmltree --file AndroidManifest.xml "$A/oot3d-builder.apk" >"$W/xml.txt" 2>&1
  if grep -q 'allowBackup(0x01010280)=false' "$W/xml.txt" &&
     grep -A3 '"\.app\.Drive"' "$W/xml.txt" | grep -q 'permission(0x01010006)="android.permission.DUMP"'; then
    echo "ok:   builder APK: allowBackup false, the driver guarded by android.permission.DUMP"
  else
    echo "FAIL: builder APK: allowBackup or the driver's permission missing"; fail=1
  fi
  if unzip -lv "$A/oot3d-builder.apk" | grep -q ' Stored .* assets/template\.apk$' &&
     unzip -p "$A/oot3d-builder.apk" assets/template.apk | cmp -s - "$W/in/template.apk" &&
     unzip -p "$A/oot3d-builder.apk" classes.dex | grep -aq 'Ldev/okarina/builder/PlayerKey;'; then
    echo "ok:   builder APK: the template STORED and unchanged, the core in its dex"
  else
    echo "FAIL: builder APK: template not stored as given or the core missing"; fail=1
  fi
  # Item 155 step 4: the launcher entry is the screens; the app's settings screen and look ride
  # along unchanged (the same classes), not reachable from outside; the stone is there.
  if grep -B2 -A12 '"dev\.okarina\.app\.BuilderScreen"' "$W/xml.txt" | grep -q 'android.intent.category.LAUNCHER' &&
     grep -A3 '"dev\.okarina\.app\.SettingsScreen"' "$W/xml.txt" | grep -q 'exported(0x01010010)=false' &&
     ! grep -q '"\.app\.Main"' "$W/xml.txt" &&
     unzip -l "$A/oot3d-builder.apk" | grep -q ' assets/ui/stone-light\.jpg$' &&
     unzip -p "$A/oot3d-builder.apk" classes.dex | grep -aq 'Ldev/okarina/app/SettingsScreen;' &&
     unzip -p "$A/oot3d-builder.apk" classes.dex | grep -aq 'Ldev/okarina/builder/Flow;'; then
    echo "ok:   builder APK: the screens are the launcher entry, the app's settings screen inside and not exported, the stone carried"
  else
    echo "FAIL: builder APK: launcher, settings screen or stone not as the screens need"; fail=1
  fi
  rm -rf "$W/so"; mkdir -p "$W/so"
  if unzip -q -o "$A/oot3d-builder.apk" lib/arm64-v8a/liboot3dbuilder.so -d "$W/so" 2>/dev/null &&
     file "$W/so/lib/arm64-v8a/liboot3dbuilder.so" | grep -q 'ELF 64-bit LSB shared object, ARM aarch64' &&
     nm -D --defined-only "$W/so/lib/arm64-v8a/liboot3dbuilder.so" | grep -q ' Java_dev_okarina_builder_Dump_prepare$'; then
    echo "ok:   builder APK: the native half for arm64 (liboot3dbuilder.so, Dump.prepare exported)"
  else
    echo "FAIL: builder APK: no arm64 liboot3dbuilder.so exporting Dump.prepare"; fail=1
  fi
else
  echo "FAIL: builder-apk/build.sh:"; sed 's/^/      /' "$W/ba.txt" | grep -v WARNING | tail -n 8; fail=1
fi
if sh builder-apk/build.sh "$W/in/template-dev.apk" "$W/refused" >"$W/r.txt" 2>&1 ||
   ! grep -q 'a release builder builds only dev.okarina.game' "$W/r.txt" ||
   sh builder-apk/build.sh --debug "$W/in/template.apk" "$W/refused" >"$W/r.txt" 2>&1 ||
   ! grep -q 'a debug builder builds only dev.okarina.s36game' "$W/r.txt"; then
  echo "FAIL: builder-apk/build.sh built a builder for the other kind's template:"; sed 's/^/      /' "$W/r.txt" | tail -n 3; fail=1
else
  echo "ok:   builder-apk/build.sh refuses the development template for release and the release one for debug"
fi

# (5) The driver's own decisions, read from its source (no host JVM runs android.*): the game
# package only from GameTarget.gamePackage(debuggable()), debuggable() the builder's own flag, the
# request number committed before the work. APP: a mutant copy of builder-apk/app/src in revert
# experiments.
if python3 -I tests/builder-apk/drive_pins.py "${APP:-builder-apk/app/src}" >"$W/t.txt" 2>&1 &&
   [ "$(tail -n 1 "$W/t.txt")" = "PASS drive" ]; then
  echo "ok:   drive_pins: $(grep -c '^ok:' "$W/t.txt") checks (game package from the builder's flag, one-shot request stored first)"
else
  echo "FAIL: drive_pins:"; grep '^FAIL' "$W/t.txt" | sed 's/^/      /'; fail=1
fi

# (6) The build from the dump alone (item 155 step 4): the builder's native half
# (builder-apk/jni/dump.cpp with romtool's core, built here for the host JVM) checks a synthetic
# card image, gives the RomFS range, code.elf and the icon, and the core builds the game from them;
# the APK equals, byte for byte, the PC builder's whole build of the same dump (build.build:
# rom.verify, romtool elf, the icon) with the same key, given the core's deflate bytes, icon IDAT
# and settings comment line (pyref.py pcbuild checks each first). Refused dumps say their kind.
# JNI: the native source under test (a mutant copy in revert experiments).
JNI=${JNI:-builder-apk/jni}
JINC=$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")/include
mkdir -p "$W/lib" "$W/dump" "$W/work"
rm -f "$W/lib/liboot3dbuilder.so"
if c++ -std=c++20 -O2 -shared -fPIC -Wall -Wextra -Werror -fno-exceptions -fno-rtti -I "$JINC" -I "$JINC/linux" \
     -I romtool/src -DROMTOOL_NO_MAIN -o "$W/lib/liboot3dbuilder.so" "$JNI/dump.cpp" romtool/src/romtool.cpp >"$W/cc.txt" 2>&1; then
  echo "ok:   the builder's native half (dump.cpp + romcore) builds for the host JVM"
else
  echo "FAIL: dump.cpp for the host:"; sed 's/^/      /' "$W/cc.txt" | head -n 12; fail=1
fi
genfix "$W/dump/good-icon.cci" python3 tests/fixtures/make_fixture.py "$W/dump/good-icon.cci" --icon >/dev/null
genfix "$W/dump/good.cci" python3 tests/fixtures/make_fixture.py "$W/dump/good.cci" >/dev/null
fixture_builds "$W/dump/good-icon.cci" "$W/dump/good.cci"
genfix "$W/dump/aqee.cci" python3 tests/builder/make_fixtures.py "$W/dump/good-icon.cci" "$W/dump" \
  "$("$ROMTOOL" romfs-range "$W/dump/good-icon.cci")" "$W/dump/good.cci"
JD="java --enable-native-access=ALL-UNNAMED -Djava.library.path=$W/lib -cp $W/classes"
if $JD dev.okarina.builder.InstallerTest "$W/dump" >"$W/installer.txt" 2>&1 &&
   [ "$(tail -n 1 "$W/installer.txt")" = "PASS installer" ]; then
  echo "ok:   InstallerTest: dump checked before consent, session staged before removal, cancellation and errors"
else
  echo "FAIL: InstallerTest:"; tail -n 10 "$W/installer.txt"; fail=1
fi
for d in aqee aqee-noicon; do
  rm -f "$W/dump-$d.apk" "$W/pc-$d.apk"
  want=yes; [ "$d" = aqee-noicon ] && want=no
  if $JD dev.okarina.builder.HostDumpBuild "$W/dump/template.apk" "$W/dump/$d.cci" "$W/key-a/signing-key.pem" \
       "$W/work" "$W/dump-$d.apk" >"$W/d.txt" 2>&1 && grep -q "^BUILT .* icon $want$" "$W/d.txt"; then
    verify "the game APK built from $d.cci alone" "$W/dump-$d.apk"
    if python3 tests/builder-apk/pyref.py pcbuild "$W/dump-$d.apk" "$W/dump/$d.cci" "$W/dump/template.apk" "$ROMTOOL" \
         "$W/key-a" "$W/pc-$d.apk" >"$W/p.txt" 2>&1 && cmp -s "$W/dump-$d.apk" "$W/pc-$d.apk"; then
      echo "ok:   the game APK from $d.cci alone is byte-identical to the PC builder's build of it ($(stat -c %s "$W/pc-$d.apk") bytes, icon $want)"
    else
      echo "FAIL: the game APK from $d.cci alone differs from the PC builder's: $(tail -n 3 "$W/p.txt"; cmp "$W/dump-$d.apk" "$W/pc-$d.apk" 2>&1 | head -n 1)"; fail=1
    fi
  else
    echo "FAIL: the build from $d.cci alone (icon $want expected):"; sed 's/^/      /' "$W/d.txt" | tail -n 8; fail=1
  fi
done
for r in encrypted:encrypted foreign:foreign otherbuild:revision badmerkle:verif; do
  f=${r%%:*}; k=${r#*:}
  rm -f "$W/dump-$f.apk"
  rc=0
  $JD dev.okarina.builder.HostDumpBuild "$W/dump/template.apk" "$W/dump/$f.cci" "$W/key-a/signing-key.pem" \
    "$W/work" "$W/dump-$f.apk" >"$W/d.txt" 2>&1 || rc=$?
  if [ "$rc" -eq 3 ] && grep -q "^REFUSED $k " "$W/d.txt" && [ ! -e "$W/dump-$f.apk" ] && [ ! -e "$W/work/code.elf" ]; then
    echo "ok:   $f.cci is refused as $k before anything is built, no code.elf left"
  else
    echo "FAIL: $f.cci: exit $rc, $(head -n 2 "$W/d.txt")"; fail=1
  fi
done
# Dumps cut short or with header fields out of range are refused without a crash or a read past
# the end, a refusal removes an earlier code.elf, the icon takes exactly icon.py's SMDH sizes.
rc=0
$JD dev.okarina.builder.DumpEdgeTest "$W/dump/aqee.cci" "$W/dump/encrypted.cci" "$W/edge" >"$W/e.txt" 2>&1 || rc=$?
if [ "$rc" -eq 0 ] && [ "$(tail -n 1 "$W/e.txt")" = "PASS dump-edge" ]; then
  echo "ok:   DumpEdgeTest: $(grep -c '^ok:' "$W/e.txt") checks (cut and crafted dumps refused, no code.elf left, icon sizes)"
else
  echo "FAIL: DumpEdgeTest (exit $rc):"; grep '^FAIL' "$W/e.txt" | sed 's/^/      /' | head -n 12; tail -n 3 "$W/e.txt" | sed 's/^/      /'; fail=1
fi

area_done builder-apk
