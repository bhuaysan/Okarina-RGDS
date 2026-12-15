#!/bin/sh
# tests/builder: the APK builder (builder/oot3d_builder, ROADMAP item 138, docs/builder.md) on
# synthetic card images and templates (tests/builder/make_fixtures.py; no ROM data).
# Run by tests/run.sh, or alone: sh tests/builder/run.sh
# With the Android SDK (ANDROID_SDK, default $HOME/Tools/android-sdk) apksigner and zipalign
# judge the output, and the signature's mutations must fail apksigner; without it those checks
# are named as skipped.
. "$(dirname "$0")/../lib.sh"

B=$FIX/builder
# BUILDER: the builder under test (a mutant copy in revert experiments); default the checkout's.
BUILDER=${BUILDER:-builder}
export BUILDER
rm -rf "$B"
mkdir -p "$B/out"
KEYS=$B/keys
genfix "$FIX/good.cci" python3 tests/fixtures/make_fixture.py "$FIX/good.cci" >/dev/null
genfix "$B/good-icon.cci" python3 tests/fixtures/make_fixture.py "$B/good-icon.cci" --icon >/dev/null
fixture_builds "$B/good-icon.cci" "$FIX/good.cci"
RANGE=$("$ROMTOOL" romfs-range "$B/good-icon.cci")
OFF=$(echo "$RANGE" | awk -F: '{print $(NF-1)}')
SIZE=$(echo "$RANGE" | awk -F: '{print $NF}')
genfix "$B/aqee.cci" python3 tests/builder/make_fixtures.py "$B/good-icon.cci" "$B" "$RANGE" "$FIX/good.cci"
"$ROMTOOL" elf "$B/aqee.cci" --out "$B/elf" >/dev/null
SDK=${ANDROID_SDK:-$HOME/Tools/android-sdk}
BT=$SDK/build-tools/35.0.0
have_sdk=0
[ -x "$BT/apksigner" ] && [ -x "$BT/zipalign" ] && have_sdk=1
# Without the SDK nothing judges the signature: the area fails rather than pass on less.
[ "$have_sdk" -eq 1 ] || { echo "FAIL: no apksigner/zipalign at $BT (ANDROID_SDK): the signature cannot be judged"; fail=1; }

bld() { # bld <out.apk> <rom> [settings...]: the CLI with the fixture template, romtool and key dir
  o=$1; r=$2; shift 2
  python3 "$BUILDER/oot3d-builder" build --rom "$r" --out "$o" --template "$B/template.apk" \
    --romtool "$ROMTOOL" --key-dir "$KEYS" "$@"
}
DEFAULTS="native=2,lever=24,audio=1,gyro=1,gyrosens=100,gyroinvert=0,counter=0,lang=0"
check() { # check <label> <apk> <expected settings> [--cert-out f]
  label=$1; a=$2; w=$3; shift 3
  if python3 tests/builder/check_apk.py "$a" "$B/template.apk" "$B/aqee.cci" "$OFF" "$SIZE" \
       "$B/elf/code.elf" "$w" "$@" >"$B/check.txt" 2>&1 && grep -qx 'APK CHECK: PASS' "$B/check.txt"; then
    echo "ok:   $label: $(grep -c '^ok:' "$B/check.txt") checks (entries, alignment, romfs in place, code.elf, settings, signing block)"
  else
    echo "FAIL: $label:"; sed 's/^/      /' "$B/check.txt"; fail=1
  fi
}
verify() { # verify <label> <apk>: apksigner says v2 verified, zipalign -c -p 4 passes
  [ "$have_sdk" -eq 1 ] || return 0
  if "$BT/apksigner" verify -v --min-sdk-version 26 "$2" >"$B/v.txt" 2>&1 &&
     grep -q 'Verified using v2 scheme (APK Signature Scheme v2): true' "$B/v.txt" &&
     "$BT/zipalign" -c -p 4 "$2" >>"$B/v.txt" 2>&1; then
    echo "ok:   $1: apksigner verify (v2) and zipalign -c -p 4 pass"
  else
    echo "FAIL: $1: apksigner/zipalign:"; sed 's/^/      /' "$B/v.txt"; fail=1
  fi
}

# (1) A build with the defaults (D46/D47): exit 0, the APK checked and verified, a key made.
expect 0 "a build from the synthetic Rev 1 image passes" bld "$B/out/a.apk" "$B/aqee.cci"
case "$LAST_OUT" in
  *"made a new signing key"*"BUILD: PASS"*) echo "ok:   the first build makes the signing key and says what it is for" ;;
  *) echo "FAIL: the first build did not report a new key: $LAST_OUT"; fail=1 ;;
esac
case "$LAST_OUT" in
  *"launcher icon: the ROM's own"*) echo "ok:   the build says it uses the ROM's icon" ;;
  *) echo "FAIL: the build did not report the ROM's icon: $LAST_OUT"; fail=1 ;;
esac
check "default settings" "$B/out/a.apk" "$DEFAULTS" --cert-out "$B/cert-a.der" --icon rom
verify "default build" "$B/out/a.apk"
expect 0 "a build from the EUR card passes" bld "$B/out/eur.apk" "$B/aqep.cci"
expect 0 "a build from the JPN card passes" bld "$B/out/jpn.apk" "$B/aqej.cci"
expect 0 "a build from a card with title version 0 and no card info passes" bld "$B/out/tv0.apk" "$B/tv0.cci"
key_sum=$(sha256sum "$KEYS/signing-key.pem" | cut -d' ' -f1)
[ "$(stat -c %a "$KEYS/signing-key.pem")" = 600 ] && echo "ok:   the key file is readable by its owner only (600)" ||
  { echo "FAIL: the key file's mode is $(stat -c %a "$KEYS/signing-key.pem")"; fail=1; }

# (2) A second build with other settings: the same key and certificate (an update keeps the
# saves), the settings in the file.
expect 0 "a second build with other settings passes" bld "$B/out/b.apk" "$B/aqee.cci" \
  --resolution 1x --no-aspect-4-3 --no-gyro --gyro-sens 50 --gyro-invert both --counter --language de
case "$LAST_OUT" in *"made a new signing key"*) echo "FAIL: the second build made another key"; fail=1 ;; esac
check "other settings" "$B/out/b.apk" "native=0,lever=0,audio=1,gyro=0,gyrosens=50,gyroinvert=3,counter=1,lang=3" --cert-out "$B/cert-b.der" --icon rom
verify "second build" "$B/out/b.apk"
if [ "$(sha256sum "$KEYS/signing-key.pem" | cut -d' ' -f1)" = "$key_sum" ] && cmp -s "$B/cert-a.der" "$B/cert-b.der" && [ -s "$B/cert-a.der" ]; then
  echo "ok:   the second build reuses the key: key file unchanged, the same certificate in both APKs"
else
  echo "FAIL: the second build's key or certificate differs"; fail=1
fi
expect 0 "native resolution, the 3DS's shape" bld "$B/out/c.apk" "$B/aqee.cci" --resolution native --no-aspect-4-3
check "native without 4:3" "$B/out/c.apk" "native=1,lever=0,audio=1,gyro=1,gyrosens=100,gyroinvert=0,counter=0,lang=0" --icon rom
# A dump without an ExeFS icon: the build passes and keeps the template's placeholder.
expect 0 "a dump without an icon builds" bld "$B/out/n.apk" "$B/aqee-noicon.cci"
case "$LAST_OUT" in
  *"launcher icon: the template's placeholder (the ROM has no ExeFS icon)"*) echo "ok:   without an icon the build says it keeps the placeholder" ;;
  *) echo "FAIL: no placeholder note: $LAST_OUT"; fail=1 ;;
esac
verify "build without an icon" "$B/out/n.apk"
ICON=res/mipmap-mdpi-v4/ic_launcher.png
if [ "$(unzip -p "$B/out/n.apk" "$ICON" | sha256sum)" = "$(unzip -p "$B/template.apk" "$ICON" | sha256sum)" ]; then
  echo "ok:   without an icon the template's placeholder is in the APK unchanged"
else
  echo "FAIL: without an icon the APK's launcher icon is not the template's placeholder"; fail=1
fi
# The same inputs and key give the same bytes (PKCS#1 v1.5 is deterministic).
expect 0 "a repeat of the first build passes" bld "$B/out/a2.apk" "$B/aqee.cci"
cmp -s "$B/out/a.apk" "$B/out/a2.apk" && echo "ok:   the same inputs and key give the same APK, byte for byte" ||
  { echo "FAIL: two builds of the same inputs differ"; fail=1; }

# (2b) --shader-cache: a cache pulled from a device goes in as one STORED pack; a file cut short is
# left out and told, files of other names are not looked at.
mkdir -p "$B/cache" "$B/cache-cut" "$B/cache-none"
python3 - "$B/cache" <<'PY'
import struct, sys
for i, n in ((0xFEDCBA9876543210, 900), (0x11, 33), (0x2222, 5000)):
    with open(f"{sys.argv[1]}/{i:016x}.bin", "wb") as f:
        f.write(b"PICABIN1" + struct.pack("<II", 0x8F61, n) + bytes((i + k) & 255 for k in range(n)))
PY
echo "shader-list 2" >"$B/cache/list.stamp"
cp "$B/cache/"* "$B/cache-cut/"
head -c 400 "$B/cache/0000000000002222.bin" >"$B/cache-cut/0000000000003333.bin"
expect 0 "a build with a shader cache passes" bld "$B/out/s.apk" "$B/aqee.cci" --shader-cache "$B/cache"
check "with a shader cache" "$B/out/s.apk" "$DEFAULTS" --icon rom --shaders "$B/cache"
verify "build with a shader cache" "$B/out/s.apk"
expect 0 "a shader cache with a file cut short passes" bld "$B/out/s2.apk" "$B/aqee.cci" --shader-cache "$B/cache-cut"
case "$LAST_OUT" in
  *"1 files left out, not whole: 0000000000003333.bin"*) echo "ok:   the build names the file it left out" ;;
  *) echo "FAIL: the file cut short is not named: $LAST_OUT"; fail=1 ;;
esac
cmp -s "$B/out/s.apk" "$B/out/s2.apk" && echo "ok:   without it the pack is the whole cache's, byte for byte" ||
  { echo "FAIL: the cut file changed the APK"; fail=1; }

# (3) Refusals: each by name, exit 1, nothing written, an older file at the output kept.
echo "older file" >"$B/out/keep.apk"
refuse() { # refuse <label> <text in the message> <rom> [args...]
  label=$1; text=$2; r=$3; shift 3
  expect 1 "$label" bld "$B/out/keep.apk" "$r" "$@"
  case "$LAST_OUT" in
    *"$text"*"BUILD: FAIL"*) echo "ok:   $label: names it ($text)" ;;
    *) echo "FAIL: $label: no \"$text\" in: $LAST_OUT"; fail=1 ;;
  esac
  [ "$(cat "$B/out/keep.apk")" = "older file" ] || { echo "FAIL: $label: the older file at the output changed"; fail=1; }
}
refuse "an encrypted dump is refused" "is encrypted" "$B/encrypted.cci"
refuse "another title is refused" "only those are supported" "$B/foreign.cci"
refuse "a product code beside the three is refused" "CTR-P-AQEC" "$B/aqec.cci"
refuse "a EUR card with an unknown .code is refused" "the .code of this CTR-P-AQEP is not a build" "$B/aqep-otherbuild.cci"
refuse "another build is refused" "the .code of this CTR-P-AQEE is not a build" "$B/otherbuild.cci"
refuse "a dump romtool verif fails is refused" "romtool verif refused" "$B/badmerkle.cci"
refuse "a file that is no card image is refused" "no NCSD header" "$B/template.apk"
refuse "a template of the old format is refused" "template format 2" "$B/aqee.cci" --template "$B/template-v2.apk"
refuse "a template naming no icon of its own is refused" "names no launcher icon" "$B/aqee.cci" --template "$B/template-noicon.apk"
refuse "a template of another package is refused" "is not dev.okarina.game" "$B/aqee.cci" --template "$B/template-pkg.apk"
refuse "a template with game data is refused" "already holds assets/game/romfs.bin" "$B/aqee.cci" --template "$B/template-game.apk"
# The removed switches are refused by argparse, not taken silently (owner 2026-12-05).
for gone in --no-sound --sound --hud --no-hud --panel --no-panel; do
  expect 2 "the removed switch $gone is refused" bld "$B/out/keep.apk" "$B/aqee.cci" $gone
done
refuse "a folder without shader binaries is refused" "holds no shader binaries" "$B/aqee.cci" --shader-cache "$B/cache-none"
refuse "a shader cache that is no folder is refused" "is not a folder" "$B/aqee.cci" --shader-cache "$B/no-such"
refuse "a gyro sensitivity out of range is refused" "1-1000" "$B/aqee.cci" --gyro-sens 0
# The output never replaces an input: the dump, the template; a directory is not an output.
cp "$B/aqee.cci" "$B/out/dump.cci"; cp "$B/template.apk" "$B/out/tpl.apk"
expect 1 "the output naming the dump is refused" bld "$B/out/dump.cci" "$B/out/dump.cci"
case "$LAST_OUT" in *"would overwrite the ROM"*) ;; *) echo "FAIL: no \"would overwrite the ROM\": $LAST_OUT"; fail=1 ;; esac
cmp -s "$B/aqee.cci" "$B/out/dump.cci" && echo "ok:   the dump is left byte for byte" || { echo "FAIL: the dump changed"; fail=1; }
expect 1 "the output naming the template is refused" python3 "$BUILDER/oot3d-builder" build --rom "$B/aqee.cci" \
  --out "$B/out/tpl.apk" --template "$B/out/tpl.apk" --romtool "$ROMTOOL" --key-dir "$KEYS"
case "$LAST_OUT" in *"would overwrite the template"*) ;; *) echo "FAIL: no \"would overwrite the template\": $LAST_OUT"; fail=1 ;; esac
cmp -s "$B/template.apk" "$B/out/tpl.apk" && echo "ok:   the template is left byte for byte" || { echo "FAIL: the template changed"; fail=1; }
mkdir -p "$B/out/dir.apk"
expect 1 "an output that is a directory is refused before any work" bld "$B/out/dir.apk" "$B/aqee.cci"
case "$LAST_OUT" in *"is a directory"*"BUILD: FAIL"*) ;; *) echo "FAIL: no \"is a directory\": $LAST_OUT"; fail=1 ;; esac
expect 1 "a missing dump is a named failure, not a traceback" bld "$B/out/x.apk" "$B/no-such.cci"
case "$LAST_OUT" in *Traceback*) echo "FAIL: a missing dump gives a traceback"; fail=1 ;; *"BUILD: FAIL"*) ;; *) echo "FAIL: a missing dump: $LAST_OUT"; fail=1 ;; esac
left=$(find "$B/out" -name '*.tmp' | wc -l)
[ "$left" -eq 0 ] && echo "ok:   no temporary file is left in the output directory" ||
  { echo "FAIL: $left temporary files left in $B/out"; fail=1; }

# (4) A damaged key file stops the build; it is never made again (a new key loses the updates).
cp "$KEYS/signing-key.pem" "$B/key.bak"
echo "damaged" >"$KEYS/signing-key.pem"
refuse "a damaged key file is refused, not replaced" "cannot be read" "$B/aqee.cci"
[ "$(cat "$KEYS/signing-key.pem")" = damaged ] && echo "ok:   the damaged key file is left as it was" ||
  { echo "FAIL: the damaged key file was replaced"; fail=1; }
cp "$B/key.bak" "$KEYS/signing-key.pem"

# (4b) A build that fails after the zip is written (the signing raises) leaves no temporary file
# and the older file at the output as it was: the APK is renamed into place only when signed.
expect 1 "a build whose signing fails exits 1" python3 tests/builder/mutate.py sign-fails build \
  --rom "$B/aqee.cci" --out "$B/out/keep.apk" --template "$B/template.apk" --romtool "$ROMTOOL" --key-dir "$KEYS"
if [ "$(cat "$B/out/keep.apk")" = "older file" ] && [ -z "$(find "$B/out" -name '*.tmp')" ]; then
  echo "ok:   a failed signing keeps the older file and leaves no temporary file"
else
  echo "FAIL: a failed signing changed the output or left a temporary file"; fail=1
fi

# (4c) A key file system without hard links: the key is made by an exclusive create instead.
if python3 - "$BUILDER" "$B/nolink" <<'PY' >"$B/nolink.txt" 2>&1
import os, sys
sys.path.insert(0, sys.argv[1])
from oot3d_builder import keys
def no_link(*a, **k):
    raise PermissionError(1, "Operation not permitted")
os.link = no_link
k1 = keys.load_or_create(__import__("pathlib").Path(sys.argv[2]))
k2 = keys.load_or_create(__import__("pathlib").Path(sys.argv[2]))
assert k1[3] and not k2[3] and k1[1] == k2[1], (k1[3], k2[3])
assert oct(os.stat(k1[2]).st_mode & 0o777) == "0o600", oct(os.stat(k1[2]).st_mode)
print("PASS")
PY
then echo "ok:   without hard links the key is made once (exclusive create, mode 600) and reused"
else echo "FAIL: the key without hard links:"; sed 's/^/      /' "$B/nolink.txt"; fail=1; fi

# (5) The signer on its own (tests/builder/sign_check.py): the key's reuse, its refusals, and with
# the SDK apksigner over the unchanged signer and five mutations of the spec's rules (chunk size
# twice, section order, chunk order, section 4's offset field), each of which must fail.
AS=""
[ "$have_sdk" -eq 1 ] && AS=$BT/apksigner
if python3 tests/builder/sign_check.py "$B/sign" $AS >"$B/sign.txt" 2>&1 && grep -qx 'SIGN CHECK: PASS' "$B/sign.txt"; then
  sed -n 's/^ok:   /ok:   signer: /p' "$B/sign.txt"
else
  echo "FAIL: the signer's check:"; sed 's/^/      /' "$B/sign.txt"; fail=1
fi
# (6) Round 221's falsification (tests/builder/sign_falsify.py): the key's first run raced by
# several processes, a certificate of another key, bytes before the end record, and with the SDK
# section 1 of whole MiBs, a central directory over 2 MiB, alignment kept.
AZ=""
[ "$have_sdk" -eq 1 ] && AZ="$BT/apksigner $BT/zipalign"
# shellcheck disable=SC2086 # AZ is two paths without spaces or none
if python3 tests/builder/sign_falsify.py "$B/falsify" $AZ >"$B/falsify.txt" 2>&1 && grep -qx 'SIGN FALSIFY: PASS' "$B/falsify.txt"; then
  sed -n 's/^ok:   /ok:   signer: /p' "$B/falsify.txt"
else
  echo "FAIL: the signer's falsification:"; sed 's/^/      /' "$B/falsify.txt"; fail=1
fi

# (6b) The release shell (ROADMAP item 144 slice 5): `oot3d-builder shell` signs the template as
# it is with the existing key; the builder takes the signed shell as its template and drops the
# shell's signing block, so a build from it is the build from the unsigned template, byte for byte.
shell() { python3 "$BUILDER/oot3d-builder" shell "$@"; }
expect 0 "the shell from the template passes" shell --template "$B/template.apk" --out "$B/out/shell.apk" --key-dir "$KEYS"
case "$LAST_OUT" in *"SHELL: PASS"*) ;; *) echo "FAIL: the shell did not print its verdict: $LAST_OUT"; fail=1 ;; esac
if [ "$have_sdk" -eq 1 ]; then
  if "$BT/apksigner" verify -v --min-sdk-version 26 --print-certs "$B/out/shell.apk" >"$B/vs.txt" 2>&1 &&
     grep -q 'Verified using v2 scheme (APK Signature Scheme v2): true' "$B/vs.txt" &&
     "$BT/apksigner" verify --min-sdk-version 26 --print-certs "$B/out/a.apk" >"$B/va.txt" 2>&1 &&
     [ "$(grep 'certificate SHA-256 digest' "$B/vs.txt")" = "$(grep 'certificate SHA-256 digest' "$B/va.txt")" ] &&
     [ -n "$(grep 'certificate SHA-256 digest' "$B/vs.txt")" ]; then
    echo "ok:   the shell: apksigner verify (v2) passes, its signer is the builds' key"
  else
    echo "FAIL: the shell's signature:"; sed 's/^/      /' "$B/vs.txt"; fail=1
  fi
fi
if python3 - "$B/template.apk" "$B/out/shell.apk" <<'PY' >"$B/shell-entries.txt" 2>&1
import sys, zipfile
t, s = zipfile.ZipFile(sys.argv[1]), zipfile.ZipFile(sys.argv[2])
tb = open(sys.argv[1], "rb").read()
sb = open(sys.argv[2], "rb").read()
assert [i.filename for i in t.infolist()] == [i.filename for i in s.infolist()]
for i in t.infolist():
    assert t.read(i.filename) == s.read(i.filename), i.filename
# The entries' bytes are the template's from the first byte to its central directory.
end = int.from_bytes(tb[-22 + 16:-22 + 20], "little")
assert sb[:end] == tb[:end], "the entries moved"
assert sb[end:end + 8] != b"" and b"APK Sig Block 42" in sb[end:], "no signing block after the entries"
print("PASS")
PY
then echo "ok:   the shell holds the template's entries byte for byte, then the signing block"
else echo "FAIL: the shell's entries:"; sed 's/^/      /' "$B/shell-entries.txt"; fail=1; fi
expect 0 "a build from the shell as its template passes" python3 "$BUILDER/oot3d-builder" build \
  --rom "$B/aqee.cci" --out "$B/out/from-shell.apk" --template "$B/out/shell.apk" --romtool "$ROMTOOL" --key-dir "$KEYS"
cmp -s "$B/out/a.apk" "$B/out/from-shell.apk" &&
  echo "ok:   a build from the shell equals the build from the unsigned template, byte for byte (the shell's signature is not copied)" ||
  { echo "FAIL: a build from the shell differs from the build from the template"; fail=1; }
verify "build from the shell" "$B/out/from-shell.apk"
shell_refuse() { # shell_refuse <label> <text> [args...]: exit 1, names it, the older file kept
  label=$1; text=$2; shift 2
  expect 1 "$label" shell --out "$B/out/keep.apk" "$@"
  case "$LAST_OUT" in
    *"$text"*"SHELL: FAIL"*) echo "ok:   $label: names it ($text)" ;;
    *) echo "FAIL: $label: no \"$text\" in: $LAST_OUT"; fail=1 ;;
  esac
  [ "$(cat "$B/out/keep.apk")" = "older file" ] || { echo "FAIL: $label: the older file at the output changed"; fail=1; }
}
shell_refuse "a shell without a key is refused, no key made" "no signing key" --template "$B/template.apk" --key-dir "$B/nokeys"
[ ! -e "$B/nokeys/signing-key.pem" ] && echo "ok:   the refused shell made no key" || { echo "FAIL: the shell made a key"; fail=1; }
shell_refuse "a shell of a signed shell is refused" "already signed" --template "$B/out/shell.apk" --key-dir "$KEYS"
shell_refuse "a shell of the old template format is refused" "template format 2" --template "$B/template-v2.apk" --key-dir "$KEYS"
shell_refuse "a shell of a template with game data is refused" "already holds assets/game/romfs.bin" --template "$B/template-game.apk" --key-dir "$KEYS"
left=$(find "$B/out" -name '*.tmp' | wc -l)
[ "$left" -eq 0 ] || { echo "FAIL: the shell left $left temporary files"; fail=1; }

# (6c) Only the command line is offered (the window frozen, owner 2026-12-05): no command prints
# the usage and exits 2, `gui` is no command.
expect 2 "no command prints the usage" python3 "$BUILDER/oot3d-builder"
case "$LAST_OUT" in *"{build,shell}"*) echo "ok:   no command: the usage names build and shell only" ;;
  *) echo "FAIL: no command: $LAST_OUT"; fail=1 ;; esac
expect 2 "gui is no command" python3 "$BUILDER/oot3d-builder" gui

# (7) The core as the window uses it (tests/builder/core_check.py): each refusal's kind, the
# build's progress from 0 to 1, a cancel at any point keeps the older output.
if python3 tests/builder/core_check.py "$BUILDER" "$B" "$ROMTOOL" "$B/core" >"$B/core.txt" 2>&1 && grep -qx 'CORE CHECK: PASS' "$B/core.txt"; then
  sed -n 's/^ok:   /ok:   core: /p' "$B/core.txt"
else
  echo "FAIL: the core check:"; sed 's/^/      /' "$B/core.txt"; fail=1
fi
# (8) The window (tests/builder/gui_check.py, offscreen): every state, the refusals' words, the
# locked inputs and the settings snapshot, the key panel until a backup, a failure after the key,
# cancel and close during a build, Install over USB through a fake adb. Without PySide6 the
# window cannot be judged: the area fails rather than pass on less.
if ! python3 -c "import PySide6" 2>/dev/null; then
  echo "FAIL: no PySide6 for python3: the window cannot be judged (pip install PySide6)"; fail=1
elif python3 tests/builder/gui_check.py "$BUILDER" "$B" "$ROMTOOL" "$B/gui" >"$B/gui.txt" 2>&1 && grep -qx 'GUI CHECK: PASS' "$B/gui.txt"; then
  sed -n 's/^ok:   /ok:   window: /p' "$B/gui.txt"
else
  echo "FAIL: the window's check:"; sed 's/^/      /' "$B/gui.txt"; fail=1
fi
area_done builder
