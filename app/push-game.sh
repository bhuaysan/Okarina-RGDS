#!/bin/sh
# Copy the owner's program image and container into the app's private storage (round 079,
# AGENTS.md section 6). The sources are the device copies the guest runs use,
# /data/local/tmp/oot3ds/code.elf and /data/local/tmp/oot3ds/oot3d.cci; they are only read,
# never moved or changed. The copy runs as the app's own user (run-as; the APK is debuggable),
# so the files belong to the app and nothing else on the device can read them. Nothing here
# goes through the host, the APK or git: they are ROM-derived (AGENTS.md section 1).
# Then: adb shell am start -n dev.oot3dnative.app/.Main --es image code.elf \
#         --es romfs oot3d.cci:0x2fd800:0x1c00c3f0 --es save <fresh name> --ei frames <n>
# Usage: sh app/push-game.sh            (ADB may override the adb binary)
# Prints "PUSH GAME: PASS" when both copies have the md5 of their source.
set -eu
ADB=${ADB:-/home/ben/Tools/android-sdk/platform-tools/adb}
APP=dev.oot3dnative.app
SRC=/data/local/tmp/oot3ds
# Without adb every command below would fail with nothing on stdout (set -e): say so (round 092).
[ -x "$ADB" ] || { echo "PUSH GAME: FAIL no adb at $ADB (set ADB)"; exit 2; }
for f in code.elf oot3d.cci; do
  want=$("$ADB" shell md5sum "$SRC/$f" | cut -d' ' -f1)
  # adb shell passes an error text through as output, so "no md5" is "not 32 hex digits".
  if ! printf '%s' "$want" | grep -Eq '^[0-9a-f]{32}$'; then
    echo "PUSH GAME: FAIL $f: no md5 for $SRC/$f (is it on the device?): $want"
    exit 1
  fi
  have=$("$ADB" shell run-as "$APP" md5sum "files/$f" 2>/dev/null | cut -d' ' -f1 || true)
  if [ "$want" != "$have" ]; then
    "$ADB" shell run-as "$APP" cp "$SRC/$f" "files/$f.part"
    "$ADB" shell run-as "$APP" mv "files/$f.part" "files/$f"
  fi
  "$ADB" shell run-as "$APP" chmod 600 "files/$f"  # cp keeps the source's mode
  if [ "$want" != "$have" ]; then
    have=$("$ADB" shell run-as "$APP" md5sum "files/$f" | cut -d' ' -f1)
  fi
  if [ -z "$want" ] || [ "$want" != "$have" ]; then
    echo "PUSH GAME: FAIL $f: md5 $have in the app, $want in $SRC"
    exit 1
  fi
  echo "push-game: $f md5 $have"
done
echo "PUSH GAME: PASS"
