#!/bin/sh
# tests/builder-apk: the builder APK's core (builder-apk/src, ROADMAP item 155, D58) on the host
# JVM, judged by the SDK's apksigner and zipalign and compared byte for byte with the PC builder
# (builder/oot3d_builder, the reference) on synthetic inputs (tests/builder-apk/pyref.py; no ROM
# data). Run by tests/run.sh, or alone: sh tests/builder-apk/run.sh
# CORE: the core's sources under test (a mutant copy in revert experiments); default the checkout's.
. "$(dirname "$0")/../lib.sh"

W=$FIX/builder-apk
CORE=${CORE:-builder-apk/src}
rm -rf "$W"
mkdir -p "$W/classes"
SDK=${ANDROID_SDK:-/home/ben/Tools/android-sdk}
BT=$SDK/build-tools/35.0.0
# Without the SDK nothing judges the signature: the area fails rather than pass on less.
{ [ -x "$BT/apksigner" ] && [ -x "$BT/zipalign" ]; } ||
  { echo "FAIL: no apksigner/zipalign at $BT (ANDROID_SDK): the signature cannot be judged"; fail=1; }

# (1) The core runs on the host JVM and on the device: no android.* import in it (D58 round 263).
if grep -rn '^import android\.' "$CORE" >"$W/android.txt"; then
  echo "FAIL: the core imports android.* (it must compile on the host JVM):"; sed 's/^/      /' "$W/android.txt"; fail=1
else
  echo "ok:   the core has no android.* import"
fi
if javac --release 11 -Xlint:all -Werror -d "$W/classes" $(find "$CORE" tests/builder-apk -name '*.java' | sort) >"$W/javac.txt" 2>&1; then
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
  if $J dev.oot3dnative.builder.SignZip "$W/zips/$z.zip" "$W/key-a/signing-key.pem" "$W/$z-java.apk" >"$W/sign.txt" 2>&1; then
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
if $J dev.oot3dnative.builder.V2SignerTest "$W/key-a/signing-key.pem" "$W/key-b/signing-key.pem" >"$W/t.txt" 2>&1 &&
   [ "$(tail -n 1 "$W/t.txt")" = "PASS v2signer" ]; then
  echo "ok:   V2SignerTest: $(grep -c '^ok:' "$W/t.txt") checks (refusals: another key's certificate, too long, too short, a wrong end record, twice, Zip64; the promised length)"
else
  echo "FAIL: V2SignerTest:"; sed 's/^/      /' "$W/t.txt" | tail -n 12; fail=1
fi

area_done builder-apk
