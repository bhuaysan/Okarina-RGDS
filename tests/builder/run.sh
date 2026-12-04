#!/bin/sh
# tests/builder: the APK builder (builder/oot3d_builder, ROADMAP item 138, docs/builder.md) on
# synthetic inputs (no ROM data).
# Run by tests/run.sh, or alone: sh tests/builder/run.sh
# With the Android SDK (ANDROID_SDK, default /home/ben/Tools/android-sdk) apksigner judges the
# signature, and the signature's mutations must fail apksigner; without it those checks are named
# as skipped.
. "$(dirname "$0")/../lib.sh"

B=$FIX/builder
rm -rf "$B"
mkdir -p "$B"
SDK=${ANDROID_SDK:-/home/ben/Tools/android-sdk}
BT=$SDK/build-tools/35.0.0
have_sdk=0
[ -x "$BT/apksigner" ] && [ -x "$BT/zipalign" ] && have_sdk=1

# The signer on its own (tests/builder/sign_check.py): the key's reuse, its refusals, and with
# the SDK apksigner over the unchanged signer and five mutations of the spec's rules (chunk size
# twice, section order, chunk order, section 4's offset field), each of which must fail.
AS=""
[ "$have_sdk" -eq 1 ] && AS=$BT/apksigner
if python3 tests/builder/sign_check.py "$B/sign" $AS >"$B/sign.txt" 2>&1 && grep -qx 'SIGN CHECK: PASS' "$B/sign.txt"; then
  sed -n 's/^ok:   /ok:   signer: /p' "$B/sign.txt"
else
  echo "FAIL: the signer's check:"; sed 's/^/      /' "$B/sign.txt"; fail=1
fi

area_done builder
