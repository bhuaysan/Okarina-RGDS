#!/bin/sh
# A player's APK built by hand from the template (ROADMAP item 138, docs/builder.md; the builder of
# slice 2 replaces this): the template's entries plus assets/game/code.elf (deflated),
# assets/game/romfs.bin (STORED, 4-byte aligned by zipalign: the app reads it in place from the
# installed APK) and assets/settings.properties, aligned and signed with the SDK's debug key.
# Usage: sh tests/app/hand-build-apk.sh <template.apk> <code.elf> <romfs.bin> <settings.properties> <out.apk>
# The inputs are never changed; a scratch directory beside <out.apk> holds the working files and
# is removed. romfs.bin is exactly the RomFS bytes (`romtool romfs-range`'s offset and size cut out
# of the dump), so the app's offset inside it is 0. Prints "HAND BUILD: PASS <out.apk>".
set -eu
[ $# -eq 5 ] || { echo "usage: hand-build-apk.sh <template.apk> <code.elf> <romfs.bin> <settings.properties> <out.apk>"; exit 2; }
TPL=$1; ELF=$2; ROMFS=$3; PROPS=$4; OUT=$5
for f in "$TPL" "$ELF" "$ROMFS" "$PROPS"; do
  [ -f "$f" ] || { echo "HAND BUILD: FAIL no such file: $f"; exit 1; }
done
SDK=${ANDROID_SDK:-/home/ben/Tools/android-sdk}
BT=$SDK/build-tools/35.0.0
KS=${DEBUG_KEYSTORE:-$HOME/.android/debug.keystore}
[ -f "$KS" ] || { echo "HAND BUILD: FAIL no debug keystore at $KS (sh app/build.sh creates it)"; exit 1; }
# A template must say what it is: assets/template.json with "template": 3.
unzip -p "$TPL" assets/template.json | grep -q '"template": *3[,}]' ||
  { echo "HAND BUILD: FAIL $TPL has no assets/template.json of format 3"; exit 1; }
OUTDIR=$(dirname "$OUT")
mkdir -p "$OUTDIR"
OUTDIR=$(cd "$OUTDIR" && pwd)
OUT=$OUTDIR/$(basename "$OUT")
W=$(mktemp -d "$OUTDIR/.hand-build.XXXXXX")
trap 'rm -rf "$W"' EXIT
mkdir -p "$W/tree/assets/game"
# Links, not copies: the RomFS is ~470 MB and the zip reads it from where it is. A relative path
# of the inputs is made absolute first, the links being made elsewhere.
abs() { case $1 in /*) printf '%s' "$1" ;; *) printf '%s/%s' "$(pwd)" "$1" ;; esac; }
ln -s "$(abs "$ELF")" "$W/tree/assets/game/code.elf"
ln -s "$(abs "$ROMFS")" "$W/tree/assets/game/romfs.bin"
cp "$PROPS" "$W/tree/assets/settings.properties"
cp "$TPL" "$W/work.apk"
# -X: no extra file attributes (the links are followed: the content is stored, not the link).
# zip wants the archive path relative to the tree it runs in.
(cd "$W/tree" && zip -q -X "$W/work.apk" assets/settings.properties assets/game/code.elf &&
   zip -q -X -0 "$W/work.apk" assets/game/romfs.bin)
rm -f "$W/aligned.apk" "$OUT"
"$BT/zipalign" -f -p 4 "$W/work.apk" "$W/aligned.apk"
"$BT/apksigner" sign --v4-signing-enabled false --ks "$KS" --ks-pass pass:android --key-pass pass:android --out "$OUT" "$W/aligned.apk"
"$BT/apksigner" verify "$OUT"
echo "HAND BUILD: PASS $OUT"
