#!/bin/sh
# BananaOS launch (ROADMAP item 147 slices 5-6, D64): okarina-import (host build), pick.sh,
# install.sh's merge and package.sh's folder, on synthetic dumps and systems.conf files only.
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
for f in "$T/other.3ds" "$T/x.sh" "$T/good.zip"; do
  : >>"$f"; out=$(sh "$B/pick.sh" "$f"); rc=$?
  [ "$rc" = 0 ] && [ -z "$out" ] || { no "pick on $f printed '$out' rc $rc"; continue; }
done
[ "$fail" = 0 ] && ok "pick prints nothing for a foreign .3ds, a .sh and a .zip"
# install.sh: idempotent, other sections and keys kept, ext the union with sh cci 3ds.
C="$K/banana"; mkdir -p "$C"
printf '[3ds]\nname = Nintendo 3DS\next = sh\nrun = x %%ROM%%\n\n[gba]\next = gba\n' >"$C/systems.conf.default"
printf '# mine\n[gba]\nperf = balanced\n\n[3ds]\next = sh zip\npick = /old %%ROM%%\nperf = steady\n[nds]\nname = X\n' >"$C/systems.conf"
cp "$C/systems.conf" "$T/before"
sh "$B/install.sh" "$C/systems.conf" >/dev/null && cp "$C/systems.conf" "$T/once" && sh "$B/install.sh" "$C/systems.conf" >/dev/null
printf '# mine\n[gba]\nperf = balanced\n\n[3ds]\nperf = steady\npick = %s/pick.sh %%ROM%%\next = sh zip cci 3ds\n[nds]\nname = X\n' "$B" >"$T/want"
cmp -s "$T/once" "$T/want" && cmp -s "$C/systems.conf" "$T/once" && cmp -s "$C/systems.conf.before-okarina" "$T/before" \
  && ok "install merges pick and ext into [3ds], keeps the rest and a backup, and a second run changes nothing" || no "install: $(diff "$T/want" "$C/systems.conf" | head -5)"
rm "$C/systems.conf"
sh "$B/install.sh" "$C/systems.conf" >/dev/null
printf '[3ds]\npick = %s/pick.sh %%ROM%%\next = sh cci 3ds\n' "$B" >"$T/want2"
cmp -s "$C/systems.conf" "$T/want2" && ok "install makes the card's systems.conf when it has none" || no "install new: $(cat "$C/systems.conf")"
# package.sh: exactly the seven files, whatever else lies beside the programs.
P="$T/bin"; mkdir -p "$P"
python3 -c '
import sys
def elf(path, cls, mach): open(path, "wb").write(b"\x7fELF" + bytes([cls]) + bytes(13) + mach.to_bytes(2, "little") + bytes(44))
elf(sys.argv[1] + "/okarina-linux", 2, 183); elf(sys.argv[1] + "/okarina-import", 2, 183); elf(sys.argv[1] + "/guest", 1, 40); open(sys.argv[1] + "/guest", "ab").write(b"Android")' "$P"
cp "$ROM" "$P/game.cci"; cp "$dir/code.elf" "$P/code.elf"; : >"$P/romfs.bin"
sh tools/linux/package.sh --bin "$P" --guest "$P/guest" "$T/pkg/okarina" >/dev/null 2>"$T/pe"
names=$(cd "$T/pkg/okarina" 2>/dev/null && LC_ALL=C ls | tr '\n' ' ')
[ "$names" = "README.txt install.sh libguest.so okarina-import okarina-linux pick.sh run.sh " ] && [ -z "$(find "$T/pkg" -mindepth 2 -type d)" ] \
  && ok "package holds exactly the two programs, the guest, the three scripts and README.txt (no .cci, code.elf or RomFS beside them)" || no "package: '$names' $(cat "$T/pe")"
if sh tools/linux/package.sh --bin "$P" --guest "$P/code.elf" "$T/pkg2" >/dev/null 2>&1; then no "package took code.elf as the guest"; else ok "package refuses a guest that is not a 32-bit ARM ELF"; fi
verdict=1
exit $fail
