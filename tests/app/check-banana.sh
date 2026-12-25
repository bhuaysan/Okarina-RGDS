#!/bin/sh
# BananaOS launch: okarina-import (host build),
# pick.sh, run.sh, install.sh's merge, package.sh's Okarina.sh and its starts on a card, on synthetic
# dumps and systems.conf files only.
# Run by tests/app/run.sh: sh tests/app/check-banana.sh <okarina-import> <scratch dir>
. "$(dirname "$0")/../lib.sh"
set +e
IMP=$(cd "$(dirname "$1")" && pwd)/$(basename "$1"); T=$2
rm -rf "$T"; mkdir -p "$T"; T=$(cd "$T" && pwd)
# The card's folder: install.sh refuses a path with a space (the repository's has one).
K=$(mktemp -d)
trap 'rc=$?; rm -rf "$K"; if [ "$rc" -ne 0 ] && [ "$verdict" -eq 0 ]; then echo "FAIL: $0 stopped with exit $rc before its verdict"; fi' EXIT
fail=0
ok() { echo "ok:   $1"; }
no() { echo "FAIL: $1"; fail=1; }
genfix "$T/good.cci" python3 tests/fixtures/make_fixture.py "$T/good.cci" >/dev/null
python3 - "$T/good.cci" "$T" <<'PYEOF'
import struct, sys
d = bytearray(open(sys.argv[1], 'rb').read())
ncch = struct.unpack_from('<I', d, 0x120)[0] * 0x200
def put(name, product):
    e = bytearray(d)
    e[ncch + 0x150:ncch + 0x160] = product.ljust(0x10, b'\0')
    open(sys.argv[2] + '/' + name, 'wb').write(e)
put("Zelda (USA) (En,Fr) O'k.cci", b'CTR-P-AQEE')
put('other.3ds', b'CTR-P-XXXE')
PYEOF
fixture_builds "$T/Zelda (USA) (En,Fr) O'k.cci"
ROM="$T/Zelda (USA) (En,Fr) O'k.cci"
# id: the build by the headers; a foreign dump one line on stderr and nothing on stdout.
out=$("$IMP" id "$ROM" 2>"$T/err"); rc=$?
case "$rc $out" in "0 "[0-9a-f]*" USA") [ ${#out} -eq 68 ] && ok "okarina-import id names a 64-digit build and USA" || no "id printed '$out'" ;; *) no "id: rc $rc '$out'" ;; esac
out=$("$IMP" id "$T/other.3ds" 2>"$T/err"); rc=$?
[ "$rc" = 1 ] && [ -z "$out" ] && [ "$(wc -l <"$T/err")" = 1 ] && grep -q "^okarina: .*other.3ds: not Ocarina of Time 3D" "$T/err" \
  && ok "id refuses a foreign dump in one line, exit 1" || no "id on a foreign dump: rc $rc '$out' $(cat "$T/err")"
# prepare: imported, then reused; a new mtime or a missing stamp imports again; a refusal leaves no stamp.
mkdir -p "$T/root"
"$IMP" prepare "$ROM" "$T/root" >"$T/p1" 2>"$T/e1"; r1=$?
dir=$(sed -n 's/^dir=//p' "$T/p1"); romfs=$(sed -n 's/^romfs=//p' "$T/p1")
range=$(build/romtool romfs-range "$ROM" 2>/dev/null)
want=$(python3 -c 'import sys; f, o, s = sys.argv[1].rsplit(":", 2); print("%s:%d:%d" % (f, int(o, 16), int(s, 16)))' "$range")
[ "$r1" = 0 ] && grep -q "^import: imported USA" "$T/e1" && [ -f "$dir/code.elf" ] && [ -f "$dir/rom.txt" ] && [ "$romfs" = "$want" ] &&
  cmp -s "$dir/code.elf" "$(build/romtool elf "$ROM" --out "$T/elf" >/dev/null 2>&1; echo "$T/elf/code.elf")" \
  && ok "prepare imports: code.elf as romtool elf writes it, the stamp, the dump's own RomFS range in decimal" || no "prepare: rc $r1 romfs '$romfs' want '$want' $(cat "$T/e1")"
"$IMP" prepare "$ROM" "$T/root" >"$T/p2" 2>"$T/e2"
grep -q "^import: reused" "$T/e2" && cmp -s "$T/p1" "$T/p2" && ok "a second prepare reuses the import" || no "second prepare: $(cat "$T/e2")"
# Damage only the cached output. Each repair must restore romtool's exact bytes once.
case "$dir" in "$T/root/"?*) ;; *) no "unexpected import directory"; exit 1 ;; esac
mkdir -p "$dir/save"
echo keep >"$dir/save/system.dat"
repair() {
  "$IMP" prepare "$ROM" "$T/root" >"$T/result" 2>"$T/log" &&
    grep -q '^import: imported' "$T/log" && cmp -s "$T/p1" "$T/result" &&
    cmp -s "$dir/code.elf" "$T/elf/code.elf" &&
    "$IMP" prepare "$ROM" "$T/root" >/dev/null 2>"$T/log" &&
    grep -q '^import: reused' "$T/log" && echo keep | cmp -s - "$dir/save/system.dat" &&
    ok "$1 repaired once, save kept" || no "$1 repair: $(cat "$T/log")"
}
truncate -s 17 "$dir/code.elf"
repair "short code.elf"
: >"$dir/code.elf"
repair "empty code.elf"
printf X | dd of="$dir/code.elf" conv=notrunc status=none
repair "same-size corruption"
sed -i '1cokarina-import 1
/^elf /d' "$dir/rom.txt"
repair "version 1 stamp"
sed -i '/^elf /s/.$//' "$dir/rom.txt"
repair "incomplete ELF digest"
mv "$dir/rom.txt" "$dir/rom.txt.part"
mkdir "$dir/import.part"
echo partial >"$dir/import.part/code.elf"
repair "interrupted import"
# A file blocking the staging directory forces a write error even as root.
: >"$dir/code.elf"
echo obstacle >"$dir/import.part"
timeout 10 "$IMP" prepare "$ROM" "$T/root" >"$T/result" 2>"$T/log"; rc=$?
[ "$rc" = 1 ] && [ ! -s "$T/result" ] && [ ! -e "$dir/rom.txt" ] &&
  grep -q '^okarina: .*the import could not be written (.*import[.]part:' "$T/log" &&
  echo keep | cmp -s - "$dir/save/system.dat" &&
  ok "blocked repair fails once, names import.part and keeps the save" || no "blocked repair: rc $rc $(cat "$T/log")"
rm "$dir/import.part"
repair "previously blocked import"
touch -d '2020-01-02 03:04:05' "$ROM"
"$IMP" prepare "$ROM" "$T/root" >/dev/null 2>"$T/e3"
grep -q "^import: imported" "$T/e3" && ok "a dump with a new mtime is imported again" || no "changed mtime: $(cat "$T/e3")"
rm "$dir/rom.txt"
"$IMP" prepare "$ROM" "$T/root" >/dev/null 2>"$T/e4"
grep -q "^import: imported" "$T/e4" && ok "a cache without its stamp (an unfinished import) is imported again" || no "no stamp: $(cat "$T/e4")"
cp "$T/other.3ds" "$T/bad.3ds"
out=$("$IMP" prepare "$T/bad.3ds" "$T/root" 2>"$T/e5"); rc=$?
[ "$rc" = 1 ] && [ -z "$out" ] && [ "$(wc -l <"$T/e5")" = 1 ] && ok "prepare refuses a foreign dump in one line, exit 1" || no "prepare foreign: rc $rc"
# pick.sh: our run line for the dump (each path single-quoted, the ' kept), nothing for others.
B="$K/okarina"; mkdir -p "$B"
cp tools/linux/banana/run.sh tools/linux/banana/pick.sh tools/linux/banana/install.sh "$IMP" "$B/"
line=$(sh "$B/pick.sh" "$ROM"); rc=$?
eval "set -- $line"
[ "$rc" = 0 ] && [ "$1" = "$B/run.sh" ] && [ "$2" = "$ROM" ] && [ $# = 2 ] && ok "pick prints run.sh's line with the dump's path intact (spaces, commas, a quote)" || no "pick printed '$line'"
for f in "$T/x.sh" "$T/good.zip"; do
  : >>"$f"; out=$(sh "$B/pick.sh" "$f"); rc=$?
  [ "$rc" = 0 ] && [ -z "$out" ] || { no "pick on $f printed '$out' rc $rc"; continue; }
done
[ "$fail" = 0 ] && ok "pick prints nothing for a .sh and a .zip"
# Every .cci/.3ds/.cia/.cxi goes to run.sh, which says on the panels why one cannot be played.
pk=0
for f in "$T/other.3ds" "$T/a.CIA" "$T/b.cxi" "$T/c.3DS"; do
  : >>"$f"; out=$(sh "$B/pick.sh" "$f"); rc=$?
  set -- "" ""; [ -n "$out" ] && eval "set -- $out"
  [ "$rc" = 0 ] && [ "$1" = "$B/run.sh" ] && [ "$2" = "$f" ] || { no "pick on $f printed '$out' rc $rc"; pk=1; }
done
[ "$pk" = 0 ] && ok "pick prints run.sh's line for a foreign .3ds, a .CIA, a .cxi and a .3DS (run.sh refuses them on the panels)"
# install.sh: idempotent, other sections and keys kept, ext the union with sh cci 3ds cia cxi.
C="$K/banana"; mkdir -p "$C"
printf '[3ds]\nname = Nintendo 3DS\next = sh\nrun = x %%ROM%%\n\n[gba]\next = gba\n' >"$C/systems.conf.default"
printf '# mine\n[gba]\nperf = balanced\n\n[3ds]\next = sh zip\npick = /old %%ROM%%\nperf = steady\n[nds]\nname = X\n' >"$C/systems.conf"
cp "$C/systems.conf" "$T/before"
sh "$B/install.sh" "$C/systems.conf" >/dev/null && cp "$C/systems.conf" "$T/once" && sh "$B/install.sh" "$C/systems.conf" >/dev/null
printf '# mine\n[gba]\nperf = balanced\n\n[3ds]\nperf = steady\npick = %s/pick.sh %%ROM%%\next = sh zip cci 3ds cia cxi\n[nds]\nname = X\n' "$B" >"$T/want"
cmp -s "$T/once" "$T/want" && cmp -s "$C/systems.conf" "$T/once" && cmp -s "$C/systems.conf.before-okarina" "$T/before" \
  && ok "install merges pick and ext into [3ds], keeps the rest and a backup, and a second run changes nothing" || no "install: $(diff "$T/want" "$C/systems.conf" | head -5)"
rm "$C/systems.conf"
sh "$B/install.sh" "$C/systems.conf" >/dev/null
printf '[3ds]\npick = %s/pick.sh %%ROM%%\next = sh cci 3ds cia cxi\n' "$B" >"$T/want2"
cmp -s "$C/systems.conf" "$T/want2" && ok "install makes the card's systems.conf when it has none" || no "install new: $(cat "$C/systems.conf")"
# install.sh --uninstall: [3ds]'s pick and ext back to the card's before the first install, the
# player's later words and anyone else's pick kept, other sections untouched, a second run a no-op.
U="$K/u1"; mkdir -p "$U"; cp "$C/systems.conf.default" "$U/"
cp "$T/before" "$U/systems.conf"
sh "$B/install.sh" "$U/systems.conf" >/dev/null && sh "$B/install.sh" --uninstall "$U/systems.conf" >"$T/u1o" && cp "$U/systems.conf" "$T/u1" &&
  sh "$B/install.sh" --uninstall "$U/systems.conf" >"$T/u1o2"
printf '# mine\n[gba]\nperf = balanced\n\n[3ds]\nperf = steady\npick = /old %%ROM%%\next = sh zip\n[nds]\nname = X\n' >"$T/uwant"
cmp -s "$T/u1" "$T/uwant" && cmp -s "$U/systems.conf" "$T/u1" && cmp -s "$U/systems.conf.before-okarina" "$T/before" && grep -q "taken out" "$T/u1o" && grep -q "nothing to take out" "$T/u1o2" && [ ! -e "$U/systems.conf.okarina-state" ] \
  && ok "uninstall gives [3ds] back the card's own pick and ext, keeps the rest, and a second run changes nothing" || no "uninstall: $(diff "$T/uwant" "$U/systems.conf" | head -5) $(cat "$T/u1o" "$T/u1o2")"
U="$K/u2"; mkdir -p "$U"; cp "$C/systems.conf.default" "$U/"
sh "$B/install.sh" "$U/systems.conf" >/dev/null && sh "$B/install.sh" --uninstall "$U/systems.conf" >/dev/null
printf '[3ds]\n' >"$T/u2want"
cmp -s "$U/systems.conf" "$T/u2want" && ok "uninstall after an install that made the file leaves [3ds] without keys (no empty ext)" || no "uninstall of a made file: $(cat "$U/systems.conf")"
U="$K/u3"; mkdir -p "$U"; cp "$C/systems.conf.default" "$U/"
printf '[3dsx]\npick = %s/pick.sh %%ROM%%\next = cci\n[3ds]\npick = /other/pick %%ROM%%\next = sh cci 3ds zip\nrun = y\n' "$B" >"$U/systems.conf"; cp "$U/systems.conf" "$T/u3want"
sh "$B/install.sh" --uninstall "$U/systems.conf" >"$T/u3o"
cmp -s "$U/systems.conf" "$T/u3want" && grep -q "nothing to take out" "$T/u3o" \
  && ok "uninstall with no state file changes nothing (another pick, cci and 3ds of the card's own stay)" || no "uninstall without state: $(diff "$T/u3want" "$U/systems.conf" | head -5)"
U="$K/u3b"; mkdir -p "$U"; cp "$C/systems.conf.default" "$U/"
printf '[3dsx]\npick = /x %%ROM%%\next = cci\n[3ds]\npick = /old %%ROM%%\next = sh\n' >"$U/systems.conf"
sh "$B/install.sh" "$U/systems.conf" >/dev/null && sed -i 's|^pick = .*pick.sh %ROM%|pick = /other/pick %ROM%|' "$U/systems.conf" && sh "$B/install.sh" --uninstall "$U/systems.conf" >/dev/null
printf '[3dsx]\npick = /x %%ROM%%\next = cci\n[3ds]\npick = /other/pick %%ROM%%\next = sh\n' >"$T/u3bwant"
cmp -s "$U/systems.conf" "$T/u3bwant" && ok "uninstall leaves a pick the player set after the install, takes out only the recorded words, and leaves [3dsx]" || no "uninstall after the player's pick: $(diff "$T/u3bwant" "$U/systems.conf" | head -5)"
U="$K/u4"; mkdir -p "$U"; cp "$C/systems.conf.default" "$U/"
printf '[3ds]\nname = Mine\n' >"$U/systems.conf"; cp "$U/systems.conf" "$T/u4b"
sh "$B/install.sh" "$U/systems.conf" >/dev/null && sed -i 's/^ext = .*/ext = sh cci 3ds cia cxi gba/' "$U/systems.conf" && sh "$B/install.sh" --uninstall "$U/systems.conf" >/dev/null
printf '[3ds]\nname = Mine\next = sh gba\n' >"$T/u4want"
cmp -s "$U/systems.conf" "$T/u4want" && ok "uninstall keeps a word the player added to ext after the install" || no "uninstall later word: $(cat "$U/systems.conf")"
U="$K/u5"; mkdir -p "$U"
sh "$B/install.sh" "$U/systems.conf" "$U/no.default" >/dev/null && sh "$B/install.sh" --uninstall "$U/systems.conf" "$U/no.default" >/dev/null
cmp -s "$U/systems.conf" "$T/u2want" && ok "uninstall with no default file writes no empty ext (which would take [3ds]'s extensions away)" || no "uninstall without a default: $(cat "$U/systems.conf")"
for b in 'ext =' 'ext = zip' 'ext = sh cci'; do
  U="$K/u6"; rm -rf "$U"; mkdir -p "$U"; cp "$C/systems.conf.default" "$U/"
  printf '[3ds]\n%s\n' "$b" >"$U/systems.conf"; cp "$U/systems.conf" "$T/u6b"
  sh "$B/install.sh" "$U/systems.conf" >/dev/null && sh "$B/install.sh" --uninstall "$U/systems.conf" >/dev/null
  cmp -s "$U/systems.conf" "$T/u6b" || { no "uninstall of a card with '$b': $(cat "$U/systems.conf" | tr '\n' '|')"; u6=1; }
done
[ -z "${u6:-}" ] && ok "uninstall gives back a card's own ext exactly: none at all, one without the default's sh, one with cci"
U="$K/u7"; mkdir -p "$U"; cp "$C/systems.conf.default" "$U/"
printf '%s\n' '[3ds]' 'pick = /my\tools\pick %ROM%' >"$U/systems.conf"; cp "$U/systems.conf" "$T/u7b"
sh "$B/install.sh" "$U/systems.conf" >/dev/null && sh "$B/install.sh" --uninstall "$U/systems.conf" >/dev/null
cmp -s "$U/systems.conf" "$T/u7b" && ok "uninstall gives back a pick with backslashes as it was" || no "uninstall backslash pick: $(cat "$U/systems.conf")"
sh "$B/install.sh" --uninstall "$K/none/systems.conf" >/dev/null 2>&1; rc=$?
[ "$rc" = 0 ] && [ ! -e "$K/none" ] && ok "uninstall with no systems.conf changes nothing" || no "uninstall without a file: rc $rc"
# package.sh: Okarina.sh and README.txt only; the payload exactly the nine files and VERSION,
# whatever else lies beside the programs; the same files give the same Okarina.sh.
# Keep this synthetic packaging check runnable on hosts without the NDK.
sdk=${ANDROID_SDK:-$HOME/Tools/android-sdk}
if [ ! -d "${ANDROID_NDK:-$sdk/ndk/27.2.12479018}" ]; then
  export ANDROID_NDK="$T/ndk"
  llvm=$ANDROID_NDK/toolchains/llvm/prebuilt/linux-x86_64
  mkdir -p "$llvm/sysroot"
  echo toolchain >"$llvm/NOTICE"
  echo sysroot >"$llvm/sysroot/NOTICE"
fi
P="$T/bin"; mkdir -p "$P"
python3 -c '
import sys
def elf(path, cls, mach): open(path, "wb").write(b"\x7fELF" + bytes([cls]) + bytes(13) + mach.to_bytes(2, "little") + bytes(44))
elf(sys.argv[1] + "/okarina-ui", 2, 183); elf(sys.argv[1] + "/okarina-linux", 2, 183); elf(sys.argv[1] + "/okarina-import", 2, 183); elf(sys.argv[1] + "/guest", 1, 40); open(sys.argv[1] + "/guest", "ab").write(b"Android")' "$P"
cp "$ROM" "$P/game.cci"; cp "$dir/code.elf" "$P/code.elf"; : >"$P/romfs.bin"
sh tools/linux/package.sh --bin "$P" --guest "$P/guest" "$T/pkg" >/dev/null 2>"$T/pe"
names=$(cd "$T/pkg" 2>/dev/null && LC_ALL=C ls -A | tr '\n' '|')
skip() { sed -n 's/^SKIP=\([0-9]*\) *$/\1/p' "$1" | head -n 1; }
vers() { sed -n "s/^VERSION='\\(.*\\)'\$/\\1/p" "$1" | head -n 1; }
list=$(tail -c +$(($(skip "$T/pkg/Okarina.sh") + 1)) "$T/pkg/Okarina.sh" | tar -tzf - | tr '\n' '|')
[ "$names" = "Okarina.sh|README.txt|" ] && [ "$list" = "okarina-linux|okarina-import|libguest.so|run.sh|pick.sh|install.sh|README.txt|LICENSE|THIRD-PARTY.txt|VERSION|" ] &&
  cmp -s "$T/pkg/README.txt" tools/linux/banana/README.txt \
  && ok "package makes Okarina.sh and README.txt; the payload is the two programs, the guest, three scripts, README.txt, licenses and VERSION (no .cci, code.elf or RomFS)" || no "package: '$names' '$list' $(cat "$T/pe")"
cp "$T/pkg/Okarina.sh" "$T/A.sh"; mkdir -p "$T/relA"; cp "$P/okarina-linux" "$P/okarina-import" "$T/relA/"; cp "$P/guest" "$T/relA/libguest.so"
sh tools/linux/package.sh --bin "$P" --guest "$P/guest" "$T/pkg" >/dev/null 2>&1
cmp -s "$T/A.sh" "$T/pkg/Okarina.sh" && ok "the same files packed twice give the same Okarina.sh" || no "package is not repeatable"
if sh tools/linux/package.sh --bin "$P" --guest "$P/code.elf" "$T/pkg2" >/dev/null 2>&1; then no "package took code.elf as the guest"; else ok "package refuses a guest that is not a 32-bit ARM ELF"; fi
# Release B: another okarina-linux, so another version.
printf 'b' >>"$P/okarina-linux"
sh tools/linux/package.sh --bin "$P" --guest "$P/guest" "$T/pkg" >/dev/null 2>&1; cp "$T/pkg/Okarina.sh" "$T/B.sh"
mkdir -p "$T/relB"; cp "$P/okarina-linux" "$P/okarina-import" "$T/relB/"; cp "$P/guest" "$T/relB/libguest.so"
VA=$(vers "$T/A.sh"); VB=$(vers "$T/B.sh")
[ -n "$VA" ] && [ -n "$VB" ] && [ "$VA" != "$VB" ] && ok "another program gives another version ($VA / $VB)" || no "versions '$VA' '$VB'"
(cd / && bash "$OLDPWD/tools/linux/banana/Okarina.sh" >"$T/tpl" 2>&1); rc=$?
[ "$rc" = 2 ] && grep -q "this is the template" "$T/tpl" && ok "the head alone (not packaged) refuses to run" || no "template: rc $rc $(cat "$T/tpl")"
# Use the host importer and a recording player inside the same archive
# layout. Keep the synthetic ARM packages for byte-for-byte install tests.
W="$K/card"; O="$W/okarina"; WC="$W/banana/systems.conf"
mkdir -p "$W/banana" "$W/bin" "$O/0123abcd/save" "$O/0123abcd/mesa-cache" "$O/logs"
printf '[gba]\nperf = balanced\n' >"$WC"; cp "$WC" "$T/conf0"
echo save >"$O/0123abcd/save/system.dat"; echo m >"$O/0123abcd/mesa-cache/x"
echo old >"$O/Install Okarina.sh"
mkdir -p "$O/.okarina-part"; echo junk >"$O/.okarina-part/okarina-linux"
keep() { (cd "$O" && find 0123abcd -type f | LC_ALL=C sort | xargs md5sum); }
keep >"$T/keep0"
cat >"$W/ui" <<'UI'
#!/bin/sh
echo "$*" >>"$W/said"
if [ "$1" = progress ]; then cat >>"$W/said"; exit 0; fi
key=$(head -n 1 "$W/keys")
sed -i '1d' "$W/keys"
echo "${key:-b}"
UI
chmod +x "$W/ui"
start() {
  cp "$1" "$W/Okarina.sh"
  : >"$W/said"
  printf '%s\n' "${STUB_KEY:-b}" | tr ' ' '\n' >"$W/keys"
  (cd / && W="$W" OKARINA_DIR="$O" OKARINA_CONF="$WC" OKARINA_UI="$W/ui" PATH="$W/bin:$PATH" bash "$W/Okarina.sh" ${2:+"$2"} >"$W/out" 2>&1)
}
is() {
  for f in okarina-linux okarina-import libguest.so; do cmp -s "$T/$1/$f" "$O/$f" || return 1; done
  for f in run.sh pick.sh install.sh README.txt; do cmp -s "tools/linux/banana/$f" "$O/$f" || return 1; done
  python3 -I tests/app/check-licenses.py "$O" || return 1
  [ "$(cat "$O/VERSION")" = "$2" ]
}
python3 - "$T/A.sh" "$IMP" "$T/host.sh" <<'PY'
import io, hashlib, re, sys, tarfile
from pathlib import Path
src, imp, dest = map(Path, sys.argv[1:])
data = src.read_bytes()
skip = int(re.search(rb'\nSKIP=(\d+)', data)[1])
out = io.BytesIO()
with tarfile.open(fileobj=io.BytesIO(data[skip:]), mode='r:gz') as old, tarfile.open(fileobj=out, mode='w:gz') as new:
    for m in old:
        content = old.extractfile(m).read()
        if m.name == 'okarina-import':
            content = imp.read_bytes()
        if m.name == 'okarina-linux':
            content = b'#!/bin/sh\nprintf "%s\\n" "$@" >"$W/played"\n'
        m.size = len(content)
        new.addfile(m, io.BytesIO(content))
payload = out.getvalue()
dest.write_bytes(re.sub(rb'\nSUM=[a-f0-9]+', b'\nSUM='+hashlib.sha256(payload).hexdigest().encode(), data[:skip])+payload)
PY
head -c -100 "$T/B.sh" >"$T/Bcut.sh"
start "$T/Bcut.sh"; rc=$?
[ "$rc" = 1 ] && [ ! -e "$O/VERSION" ] && grep -q "Copy Okarina.sh" "$W/said" &&
  ok "a truncated first download can report the error before installation" || no "cut short: $(cat "$W/out")"
printf '#!/bin/sh\necho "disk 1000 999 1 99%% /"\n' >"$W/bin/df"; chmod +x "$W/bin/df"
start "$T/host.sh"; rc=$?; rm "$W/bin/df"
[ "$rc" = 1 ] && grep -q "Available  0 MiB" "$W/said" && [ ! -e "$O/VERSION" ] &&
  ok "space check precedes staging" || no "low space: $(cat "$W/out")"
start "$T/host.sh" && grep -q 'No compatible game' "$W/said" && [ ! -e "$O/VERSION" ] &&
  ok "missing game explains the required format" || no "missing dump"
cp "$T/other.3ds" "$W/other.3ds"
start "$T/host.sh" && grep -q 'not Ocarina' "$W/said" && [ ! -e "$O/VERSION" ] &&
  ok "a foreign game cannot complete the install" || no "foreign game: $(cat "$W/out")"
cp "$ROM" "$T/exefs.cci"
python3 -c '
import struct, sys
d = bytearray(open(sys.argv[1], "rb").read())
n = struct.unpack_from("<I", d, 0x120)[0] * 0x200
e = n + struct.unpack_from("<I", d, n + 0x1A0)[0] * 0x200
d[e + 0xB0] ^= 0x5a
open(sys.argv[1], "wb").write(d)' "$T/exefs.cci"
cp "$T/exefs.cci" "$W/damaged.cci"
STUB_KEY=a start "$T/host.sh"; rc=$?
[ "$rc" = 1 ] && grep -q 'Damaged or incomplete' "$W/said" && [ ! -e "$O/VERSION" ] && [ ! -e "$W/played" ] &&
  ok "header alone cannot publish an installation after full verification fails" || no "full verification: $(cat "$W/said")"
rm "$W/damaged.cci"
cp "$ROM" "$W/Zelda.3DS"
STUB_KEY='x b' start "$T/host.sh" && grep -q 'Installieren' "$W/said" && [ ! -e "$O/VERSION" ] &&
  ok "X changes language and B cancels" || no "language/cancel: $(cat "$W/said")"
cp "$ROM" "$W/another.cci"
STUB_KEY='r a' start "$T/host.sh" && grep -q 'Pruefe Spiel' "$W/said" && grep -q '100 %' "$W/said" &&
  grep -q 'Zelda.3DS:' "$W/played" && [ -f "$O/VERSION" ] && [ ! -e "$O/.okarina-part" ] &&
  [ ! -e "$O/Install Okarina.sh" ] && cmp -s "$WC" "$T/conf0" && keep | cmp -s - "$T/keep0" &&
  ok "pick a game, check it and play without a shelf change" || no "direct launch: $(cat "$W/out" "$W/said")"
rm -f "$W/played"
STUB_KEY=none start "$T/host.sh" && grep -q 'Zelda.3DS:' "$W/played" && grep -q 'reused' "$W/said" &&
  ok "warm launch remembers the selection and starts on timeout" || no "warm launch: $(cat "$W/out" "$W/said")"
rm -f "$W/played"
STUB_KEY='select none' start "$T/host.sh" && [ ! -e "$W/played" ] && grep -q 'SELECT' "$W/said" &&
  ok "SELECT stops automatic launch" || no "pause automatic launch"
printf '%s\n' "$W/another.cci" >"$O/launch-once"
start "$T/host.sh" && grep -q 'another.cci:' "$W/played" && [ ! -s "$W/said" ] && [ ! -e "$O/launch-once" ] &&
  ok "play.sh launches its selected file once without prompting" || no "developer launch"
mv "$W/Zelda.3DS" "$W/renamed.3DS"
STUB_KEY='r a' start "$T/host.sh" && grep -q 'renamed.3DS:' "$W/played" &&
  ok "a moved game can be selected again" || no "renamed dump"
for key in b home none; do
  STUB_KEY="y $key" start "$T/host.sh" && [ -f "$O/VERSION" ] || no "uninstall cancelled by $key"
done
sh "$O/install.sh" "$WC" >/dev/null
if [ "$(id -u)" != 0 ]; then
  chmod 555 "$W/banana"
  STUB_KEY='y a' start "$T/host.sh"; rc=$?
  chmod 755 "$W/banana"
  [ "$rc" = 1 ] && [ -f "$O/pick.sh" ] && [ -f "$O/VERSION" ] &&
    ok "failed legacy cleanup preserves installed programs" || no "legacy cleanup failure"
fi
STUB_KEY='y a' start "$T/host.sh" && [ ! -e "$O/VERSION" ] && ! grep -q pick "$WC" &&
  keep | cmp -s - "$T/keep0" && ok "only Y then A uninstalls, saves and caches stay" || no "confirm uninstall"
cp "$T/conf0" "$WC"
start "$T/A.sh" --install-only && is relA "$VA" && cmp -s "$WC" "$T/conf0" && [ ! -s "$W/said" ] &&
  ok "headless deployment uses no panels or shelf edits" || no "first deployment"
touch -d '2001-02-03 04:05:06' "$O"/okarina-linux "$O"/VERSION "$O"/pick.sh
start "$T/A.sh" --install-only && [ -z "$(find "$O/okarina-linux" "$O/VERSION" "$O/pick.sh" -newer "$T/conf0")" ] &&
  ok "same version unpacks nothing" || no "second deployment"
start "$T/B.sh" --install-only && is relB "$VB" && keep | cmp -s - "$T/keep0" &&
  ok "update preserves saves and caches" || no "update"
start "$T/A.sh" --install-only && is relA "$VA" && keep | cmp -s - "$T/keep0" &&
  ok "older release can replace a newer release" || no "older after newer"
rm -f "$O/VERSION" "$O/pick.sh"; mkdir -p "$O/.okarina-part"
start "$T/A.sh" --install-only && is relA "$VA" && [ ! -e "$O/.okarina-part" ] &&
  ok "interrupted install is repaired" || no "interrupted"
printf '#!/bin/sh\ncase "$*" in *libguest.so*) exit 1 ;; esac\nexec %s "$@"\n' "$(command -v mv)" >"$W/bin/mv"; chmod +x "$W/bin/mv"
start "$T/B.sh" --install-only; rc=$?; rm "$W/bin/mv"
[ "$rc" = 1 ] && [ ! -e "$O/VERSION" ] && [ ! -e "$O/pick.sh" ] && cmp -s "$T/relB/okarina-linux" "$O/okarina-linux" &&
  start "$T/A.sh" --install-only && is relA "$VA" && keep | cmp -s - "$T/keep0" &&
  ok "failed swap blocks the old shelf until repaired" || no "half swap"
start "$T/Bcut.sh"; rc=$?
[ "$rc" = 1 ] && is relA "$VA" && grep -q "Copy Okarina.sh" "$W/said" &&
  ok "damaged update preserves the installation" || no "bad update"
for f in THIRD-PARTY.txt libguest.so; do
  rm -f "$O/$f"
  start "$T/A.sh" --install-only && is relA "$VA" && ok "missing $f repaired" || no "repair $f"
done
python3 -c '
import sys
d = open(sys.argv[1], "rb").read()
i = d.index(b"\nVERSION=\x27") + 10
j = d.index(b"\x27", i) - 1
d = d[:j] + (b"0" if d[j:j + 1] != b"0" else b"1") + d[j + 1:]
open(sys.argv[2], "wb").write(d)' "$T/B.sh" "$T/Bver.sh"
start "$T/Bver.sh"; rc=$?
[ "$rc" = 1 ] && is relA "$VA" && [ ! -e "$O/.okarina-part" ] && grep -q "version does not match" "$O/logs/install.log" \
  && ok "a head whose VERSION is not its payload's changes nothing" || no "version mismatch: rc $rc $(cat "$W/out")"
# Check the cache's other keys, pick's extension filter, install's section bounds,
# and no hash read from the dump in a refusal.
"$IMP" prepare "$ROM" "$T/root" >"$T/f1" 2>"$T/fe1"; dir=$(sed -n 's/^dir=//p' "$T/f1")
rm -f "$dir/code.elf"
"$IMP" prepare "$ROM" "$T/root" >/dev/null 2>"$T/fe2"
grep -q "^import: imported" "$T/fe2" && [ -f "$dir/code.elf" ] && ok "a stamp without code.elf is imported again" || no "stamp without code.elf: $(cat "$T/fe2")"
cp "$ROM" "$T/zip.cci"; cp "$ROM" "$T/game.zip"
sh "$B/pick.sh" "$T/zip.cci" >"$T/fz1"; sh "$B/pick.sh" "$T/game.zip" >"$T/fz2"
[ -s "$T/fz1" ] && [ ! -s "$T/fz2" ] && ok "pick prints nothing for an accepted dump named .zip" || no "pick on game.zip printed '$(cat "$T/fz2")'"
cp "$ROM" "$T/grow.cci"
"$IMP" prepare "$T/grow.cci" "$T/root" >/dev/null 2>&1
touch -r "$T/grow.cci" "$T/ref"; printf x >>"$T/grow.cci"; touch -r "$T/ref" "$T/grow.cci"
"$IMP" prepare "$T/grow.cci" "$T/root" >/dev/null 2>"$T/fe3"
! grep -q "^import: reused" "$T/fe3" && ok "a dump of another size with the same mtime is not reused" || no "size change reused: $(cat "$T/fe3")"
printf '[gba]\npick = /x %%ROM%%\next = gba\n[3dsx]\next = a\npick = /y\n[3ds]\next = sh\n' >"$C/f.conf"
sh "$B/install.sh" "$C/f.conf" "$C/none" >/dev/null
printf '[gba]\npick = /x %%ROM%%\next = gba\n[3dsx]\next = a\npick = /y\n[3ds]\npick = %s/pick.sh %%ROM%%\next = sh cci 3ds cia cxi\n' "$B" >"$T/fwant"
cmp -s "$C/f.conf" "$T/fwant" && ok "install leaves pick and ext of [gba] and [3dsx] alone" || no "install other sections: $(diff "$T/fwant" "$C/f.conf" | head -5)"
"$IMP" prepare "$T/exefs.cci" "$T/root" >/dev/null 2>"$T/fe4"; rc=$?
[ "$rc" = 1 ] && grep -q "^okarina: .*the dump is damaged" "$T/fe4" && ! grep -Eq "[0-9a-f]{64}|expected" "$T/fe4" \
  && ok "a damaged ExeFS is refused without the hashes read from the dump" || no "damaged ExeFS: rc $rc $(cat "$T/fe4")"
# run.sh with a stand-in okarina-linux that records its arguments: the dump's own RomFS range and
# the build's folder reach it intact, its exit code is run.sh's, and a refused dump starts nothing.
cat >"$B/okarina-linux" <<'EOF'
#!/bin/sh
printf '%s\n' "$@" >"$(dirname "$0")/args"
exit 7
EOF
chmod +x "$B/okarina-linux"
mkdir -p "$T/ro ms"; cp "$ROM" "$T/ro ms/-a \$b O'k.cci"
eval "$(sh "$B/pick.sh" "$T/ro ms/-a \$b O'k.cci")"; rc=$?
"$IMP" prepare "$T/ro ms/-a \$b O'k.cci" "$B" >"$T/fr" 2>/dev/null
printf -- '--files\n%s\n--libs\n%s\n--image\ncode.elf\n--romfs\n%s\n--save\nsave\n' "$(sed -n 's/^dir=//p' "$T/fr")" "$B" "$(sed -n 's/^romfs=//p' "$T/fr")" >"$T/fargs"
[ "$rc" = 7 ] && cmp -s "$B/args" "$T/fargs" && [ -f "$(sed -n 's/^dir=//p' "$T/fr")/code.elf" ] && ls "$B"/logs/okarina-*.log >/dev/null 2>&1 \
  && ok "run.sh starts okarina-linux on the dump's import (a path with a space, \$, ' and a leading -) and returns its exit" || no "run.sh: rc $rc $(diff "$T/fargs" "$B/args" | head -4)"
rm -f "$B/args"
sh "$B/run.sh" "$T/exefs.cci"; rc=$?
# The refusal on the panels: okarina-linux --message with the file's name and import's reason.
[ "$rc" = 1 ] && [ "$(sed -n 1p "$B/args")" = --message ] && sed -n 2p "$B/args" | grep -q "^Okarina cannot start this file:$" &&
  sed -n 3p "$B/args" | grep -qx "exefs.cci" && sed -n 5p "$B/args" | grep -q "^the dump is damaged" && [ "$(sed -n 6,7p "$B/args" | tr '\n' ' ')" = "--message-keys any " ] &&
  ! grep -q -- --files "$B/args" && grep -q "okarina: not started: the dump is damaged" "$(ls -1t "$B"/logs/okarina-*.log | head -n 1)" \
  && ok "run.sh on a refused dump shows import's reason with the file's name on the panels, logs it, starts no game and exits 1" || no "run.sh refused dump: rc $rc, args $(cat "$B/args" 2>/dev/null | tr '\n' '|')"
rm -f "$B/args"
sh "$B/run.sh" "$T/other.3ds"; rc=$?
[ "$rc" = 1 ] && sed -n 5p "$B/args" | grep -q "^not Ocarina of Time 3D" && ! grep -q -- --files "$B/args" \
  && ok "run.sh on another game's dump says so on the panels" || no "run.sh other game: rc $rc, args $(cat "$B/args" 2>/dev/null | tr '\n' '|')"
cp "$ROM" "$T/real.cia"; rm -f "$B/args"
sh "$B/run.sh" "$T/real.cia"; rc=$?
[ "$rc" = 1 ] && sed -n 5p "$B/args" | grep -q "^A .cia file is an install package" && ! grep -q -- --files "$B/args" \
  && ok "run.sh on a .cia (even one holding a good dump) says a .cia is not a card dump and starts nothing" || no "run.sh .cia: rc $rc, args $(cat "$B/args" 2>/dev/null | tr '\n' '|')"
# Check install.sh --uninstall's section bounds, an ext equal to the default's, a word
# the player took out, and no temporary file left beside the card's file.
U="$K/f1"; mkdir -p "$U"; cp "$C/systems.conf.default" "$U/"
printf '[3ds]\next = sh\n' >"$U/systems.conf"; cp "$U/systems.conf" "$T/f1b"
sh "$B/install.sh" "$U/systems.conf" >/dev/null && sh "$B/install.sh" --uninstall "$U/systems.conf" >/dev/null; t1=$(ls "$U" | grep -c okarina-tmp)
sh "$B/install.sh" --uninstall "$U/systems.conf" >/dev/null; t2=$(ls "$U" | grep -c okarina-tmp)
cmp -s "$U/systems.conf" "$T/f1b" && [ "$t1$t2" = 00 ] \
  && ok "uninstall gives back a card's own ext equal to the default's and leaves no temporary file" || no "uninstall own default ext: $(tr '\n' '|' <"$U/systems.conf") $(ls "$U")"
U="$K/f2"; mkdir -p "$U"; cp "$C/systems.conf.default" "$U/"
printf '[gba]\next = gba\npick = /g %%ROM%%\n[3ds]\nname = A\npick = /mine %%ROM%%\n[nds]\npick = /n %%ROM%%\n' >"$U/systems.conf"; cp "$U/systems.conf" "$T/f2b"
sh "$B/install.sh" "$U/systems.conf" >/dev/null && sh "$B/install.sh" --uninstall "$U/systems.conf" >/dev/null
cmp -s "$U/systems.conf" "$T/f2b" \
  && ok "uninstall reads the backup's pick and ext from its [3ds] only (another section's pick and ext do not count)" || no "uninstall backup bounds: $(diff "$T/f2b" "$U/systems.conf" | head -5)"
U="$K/f3"; mkdir -p "$U"
printf '[3ds]\next = sh gba\n' >"$U/systems.conf.default"; printf '[3ds]\nname = A\n' >"$U/systems.conf"
sh "$B/install.sh" "$U/systems.conf" >/dev/null && sed -i 's/^ext = .*/ext = sh cci 3ds cia cxi/' "$U/systems.conf" && sh "$B/install.sh" --uninstall "$U/systems.conf" >/dev/null
printf '[3ds]\nname = A\next = sh\n' >"$T/f3want"
cmp -s "$U/systems.conf" "$T/f3want" && ok "uninstall keeps an ext from which the player took one of the default's words" || no "uninstall player's removal: $(tr '\n' '|' <"$U/systems.conf")"
# Two install/uninstall cycles with the player's edits between them give back the card of the
# second install; a backup left from a card file that is
# gone is not used for a new one.
Y="$K/cycle"; mkdir -p "$Y"; printf '[3ds]\next = sh\n' >"$Y/systems.conf.default"
printf '[3ds]\npick = /old %%ROM%%\next = sh zip\n' >"$Y/systems.conf"
sh "$B/install.sh" "$Y/systems.conf" >/dev/null && sh "$B/install.sh" --uninstall "$Y/systems.conf" >/dev/null
printf '[3ds]\npick = /new %%ROM%%\next = sh zip cci\n' >"$Y/systems.conf"; cp "$Y/systems.conf" "$T/ymine"
sh "$B/install.sh" "$Y/systems.conf" >/dev/null && sh "$B/install.sh" "$Y/systems.conf" >/dev/null &&
  sh "$B/install.sh" --uninstall "$Y/systems.conf" >/dev/null && cp "$Y/systems.conf" "$T/y1" && sh "$B/install.sh" --uninstall "$Y/systems.conf" >/dev/null
cmp -s "$T/y1" "$T/ymine" && cmp -s "$Y/systems.conf" "$T/ymine" \
  && ok "a second install/uninstall cycle gives back the card as it was before that install (a repeated install or uninstall changes nothing)" || no "second cycle: want '$(tr '\n' '|' <"$T/ymine")', got '$(tr '\n' '|' <"$Y/systems.conf")'"
printf '[3ds]\npick = /mine %%ROM%%\next = sh zip\n' >"$Y/systems.conf"; cp "$Y/systems.conf" "$T/ymine2"
sh "$B/install.sh" "$Y/systems.conf" >/dev/null && sed -i 's/^ext = .*/ext = sh zip cci/' "$Y/systems.conf" &&
  sh "$B/install.sh" "$Y/systems.conf" >/dev/null && sh "$B/install.sh" --uninstall "$Y/systems.conf" >/dev/null
cmp -s "$Y/systems.conf" "$T/ymine2" && ok "an install that rewrites a card already holding Okarina's pick keeps the backup of the card before it" || no "repeated install rewrote the backup: $(tr '\n' '|' <"$Y/systems.conf")"
rm "$Y/systems.conf" "$Y/systems.conf.okarina-state" 2>/dev/null
sh "$B/install.sh" "$Y/systems.conf" >/dev/null && sh "$B/install.sh" --uninstall "$Y/systems.conf" >/dev/null
[ ! -e "$Y/systems.conf.okarina-state" ] && printf '[3ds]\n' | cmp -s - "$Y/systems.conf" \
  && ok "an install that makes the card file uninstalls to [3ds] without keys, and the state file goes" || no "made card: $(tr '\n' '|' <"$Y/systems.conf")"
# Install from two folders (Okarina moved), a second uninstall after
# the player's edit, a repeated install onto a made card; and a card installed before the state
# file existed (old install.sh: Okarina's pick, no state).
B2="$K/moved/okarina"; mkdir -p "$B2"; cp "$B/install.sh" "$B2/"
Z="$K/rr"; zcard() { rm -rf "$Z"; mkdir -p "$Z"; printf '[3ds]\next = sh\n' >"$Z/systems.conf.default"; }
zcard; printf '[3ds]\npick = /old %%ROM%%\next = sh zip\n' >"$Z/systems.conf"; cp "$Z/systems.conf" "$T/zw"
sh "$B/install.sh" "$Z/systems.conf" >/dev/null; sh "$B2/install.sh" "$Z/systems.conf" >/dev/null; sh "$B2/install.sh" --uninstall "$Z/systems.conf" >/dev/null
cmp -s "$Z/systems.conf" "$T/zw" && ok "install from two folders, then uninstall, gives back the player's card" || no "two folders: $(tr '\n' '|' <"$Z/systems.conf")"
zcard; printf '[3ds]\npick = /old %%ROM%%\next = sh zip\n' >"$Z/systems.conf"
sh "$B/install.sh" "$Z/systems.conf" >/dev/null; sh "$B/install.sh" --uninstall "$Z/systems.conf" >/dev/null
sed -i 's/^ext = .*/ext = sh zip cci/' "$Z/systems.conf"; cp "$Z/systems.conf" "$T/zw"
sh "$B/install.sh" --uninstall "$Z/systems.conf" >/dev/null
cmp -s "$Z/systems.conf" "$T/zw" && ok "a second uninstall after the player added cci leaves the card alone" || no "second uninstall: $(tr '\n' '|' <"$Z/systems.conf")"
zcard
sh "$B/install.sh" "$Z/systems.conf" >/dev/null; sed -i 's/^ext = .*/ext = sh cci/' "$Z/systems.conf"
sh "$B/install.sh" "$Z/systems.conf" >/dev/null; sh "$B/install.sh" --uninstall "$Z/systems.conf" >/dev/null
! grep -q "pick.sh" "$Z/systems.conf" && ok "uninstall after a repeated install onto a made card takes Okarina's pick out" || no "repeated install on a made card: $(tr '\n' '|' <"$Z/systems.conf")"
zcard; printf '[3ds]\npick = %s/pick.sh %%ROM%%\next = sh cci 3ds\n' "$B" >"$Z/systems.conf"
sh "$B/install.sh" "$Z/systems.conf" >"$T/zo" && cp "$Z/systems.conf" "$T/zi" && sh "$B/install.sh" --uninstall "$Z/systems.conf" >/dev/null
printf '[3ds]\npick = %s/pick.sh %%ROM%%\next = sh cci 3ds cia cxi\n' "$B" | cmp -s - "$T/zi" && printf '[3ds]\n' | cmp -s - "$Z/systems.conf" \
  && ok "a card installed before the state file (Okarina's pick, sh cci 3ds, no state): install adds cia cxi and records them, uninstall then takes all of Okarina's out" || no "pre-state card: $(tr '\n' '|' <"$Z/systems.conf") $(cat "$T/zo")"
# The Plus payload includes only the named libraries, launcher, shaders
# and binaries. Run it with a synthetic import and shell player stand-ins.
. tools/linux/vulkan/libraries.sh
mkdir "$P/vulkan"
touch "$P/vulkan.enabled"
cp "$P/guest" "$P/vulkan/libguest.so"
for f in okarina-linux $vulkan_libs; do cp "$P/okarina-linux" "$P/vulkan/$f"; done
for f in 0.vert.spv 0.frag.spv; do printf '\003\002\043\007' >"$P/vulkan/$f"; done
for f in pan.json NOTICES.txt game.cci recipes.inc; do echo fixture >"$P/vulkan/$f"; done
sh tools/linux/package.sh --bin "$P" --guest "$P/guest" "$T/plus" >/dev/null &&
  start "$T/plus/Okarina.sh" --install-only && [ -f "$O/vulkan/libvulkan_panfrost.so" ] &&
  python3 -I tests/app/check-licenses.py "$O" && cmp -s "$P/vulkan/NOTICES.txt" "$O/vulkan/NOTICES.txt" &&
  [ ! -e "$O/vulkan/game.cci" ] && [ ! -e "$O/vulkan/recipes.inc" ] &&
  keep | cmp -s - "$T/keep0" && ok "Plus update adds the private driver and excludes game files" || no "Plus install"
cp "$IMP" "$O/okarina-import"
printf '#!/bin/sh\necho gles\n' >"$O/okarina-linux"
printf '#!/bin/sh\necho "$VK_DRIVER_FILES $XDG_CACHE_HOME $DUAL_SCREEN"\n' >"$O/vulkan/okarina-linux"
chmod +x "$O/okarina-linux" "$O/vulkan/okarina-linux"
echo "--files $dir --input play.input" >"$O/next-run.txt"
[ "$(sh "$O/run.sh" "$ROM")" = "$O/vulkan/pan.json $dir 1" ] &&
  ok "USA replay uses Vulkan with a private driver and the replay cache" || no "Plus launch"
echo gles >"$O/renderer.txt"
[ "$(sh "$O/run.sh" "$ROM")" = gles ] && ok "GLES override" || no "GLES override"
# Starts in different seconds rotate out the original log. Check that the
# uninstall preserves the saves, caches and logs present after both launches.
keep >"$T/before-plus-uninstall"
sh "$O/install.sh" "$WC" >/dev/null
STUB_KEY='y a' start "$T/plus/Okarina.sh"
[ ! -e "$O/vulkan" ] && [ ! -e "$WC.okarina-state" ] && ! grep -q pick "$WC" && keep | cmp -s - "$T/before-plus-uninstall" &&
  ok "uninstall removes Vulkan and keeps saves" || no "Plus uninstall"
verdict=1
exit $fail
