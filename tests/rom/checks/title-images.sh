# ROADMAP item 145, runtime/guest/title.h: the guest takes a title's row by the decoded image's
# hash, never by a guess. The region's own code.elf (REGION, ELF; USA Rev 1's by default) runs as its
# row without --title; naming another
# row for it is refused before the guest runs (exit 2); a copy with one bit of the movie thread's
# branch changed (its hash in no row) runs unpatched until its first cfg:u region request, which
# stops naming the copy's hash (exit 3). With ELF_EUR and ROM_EUR (the EUR image's code.elf and
# its RomFS as `romtool romfs-range` prints it), and ELF_JPN and ROM_JPN, each of those runs 60
# frames with --lever 12 (both patching levers, so every address of its row is checked) to END,
# and refuses --title usa by name; without them they are named as not run. Counts only, never
# bytes (AGENTS.md section 1); the copy stays under $OUT and is removed. In another region the
# image of the run is that region's: it takes the first three runs and the --lever 12 run, and
# ELF_EUR / ELF_JPN are not read.
# expect: title-images: USA Rev 1 runs as its row, another row refused, a changed copy stopped at its region request by its hash
# expect-eur: title-images: EUR runs as its row, another row refused, a changed copy stopped at its region request by its hash
# expect-jpn: title-images: JPN runs as its row, another row refused, a changed copy stopped at its region request by its hash
. tests/rom/lib.sh; title_facts
[ -f "$ELF" ] || { echo "skip no code.elf at $ELF"; exit 0; }
[ -f "${ROM%:*:*}" ] || { echo "skip no ROM at ${ROM%:*:*}"; exit 0; }
python3 - "$ELF" "$OUT" "$POLL_SITE" <<'PY' || exit 1
import struct, sys
src, out = sys.argv[1], sys.argv[2]
site = int(sys.argv[3], 16)
d = open(src, "rb").read()
phoff, = struct.unpack_from("<I", d, 28)
phentsize, phnum = struct.unpack_from("<HH", d, 42)
def offset(vaddr):
    for i in range(phnum):
        p_type, off, va, _, filesz, _, flags, _ = struct.unpack_from("<8I", d, phoff + i * phentsize)
        if p_type == 1 and flags & 1 and va <= vaddr and vaddr + 4 <= va + filesz:
            return off + vaddr - va
    sys.exit(f"0x{vaddr:08x} is in no executable segment of code.elf")
o = offset(site)   # title.cpp's poll_site of the row
w, = struct.unpack_from("<I", d, o)
b = bytearray(d)
struct.pack_into("<I", b, o, w ^ 1)
open(f"{out}/copy.elf", "wb").write(b)
PY
fail=0
run() {  # <name> <elf> <romfs> [options]: the guest's exit code in rc, its log in $OUT/<name>.log
  n=$1 e=$2 r=$3; shift 3
  mkdir -p "$OUT/$n.save"
  rc=0
  sh tools/run-guest.sh "$e" 120 "$GUEST" --romfs "$r" --save-dir "$OUT/$n.save" "$@" >"$OUT/$n.log" 2>&1 || rc=$?
}
fails() { grep -a '^guest: FAIL' "$OUT/$1.log" | head -n 1; }
if [ "$REGION" = usa ]; then OTHER_OPT=eur OTHER_NAME=EUR; else OTHER_OPT=usa OTHER_NAME="USA Rev 1"; fi
run us "$ELF" "$ROM" --frames 2
[ "$rc" -eq 4 ] || { echo "$TITLE_NAME without --title: exit $rc"; tail -n 1 "$OUT/us.log"; fail=1; }
# The line the app copies to logcat: the region and the language byte cfg:u answers (no --language: English, JPN 0).
case $REGION in usa) want_title="guest: title US language 1" ;; eur) want_title="guest: title EUR language 1" ;; *) want_title="guest: title JPN language 0" ;; esac
[ "$(grep -a '^guest: title ' "$OUT/us.log")" = "$want_title" ] || { echo "$TITLE_NAME: the title line is not '$want_title'"; fail=1; }
run us-eur "$ELF" "$ROM" --frames 2 --title "$OTHER_OPT"
[ "$rc" -eq 2 ] && ! grep -q '^guest: enter' "$OUT/us-eur.log" &&
  [ "$(fails us-eur)" = "guest: FAIL title: this image is $TITLE_NAME's code.elf, not $OTHER_NAME's" ] ||
  { echo "$TITLE_NAME as $OTHER_OPT: exit $rc"; fails us-eur; fail=1; }
run copy "$OUT/copy.elf" "$ROM" --frames 2
rm -f "$OUT/copy.elf"
[ "$rc" -eq 3 ] && grep -a '^guest: STOP' "$OUT/copy.log" | head -n 1 |
  grep -Eqx 'guest: STOP cfg:u SecureInfoGetRegion: image 0x[0-9a-f]{16} is not a known title \(runtime/guest/title.cpp\)' ||
  { echo "the changed copy: exit $rc"; grep -a '^guest: STOP' "$OUT/copy.log" | head -n 1; fail=1; }
others="EUR:eur JPN:jpn"
[ "$REGION" = usa ] || others="$TITLE_NAME:$TITLE_OPT"
for t in $others; do
  T=${t%%:*} name=${t#*:}
  if [ "$REGION" = usa ]; then eval "e=\${ELF_$T:-} r=\${ROM_$T:-}"; else e=$ELF r=$ROM; fi
  if [ -z "$e" ] || [ -z "$r" ]; then
    echo "not run: $T (ELF_$T and ROM_$T not given)"; continue
  fi
  run "$name" "$e" "$r" --frames 60 --lever 12
  [ "$rc" -eq 4 ] && grep -qx 'guest: END after 60 frames' "$OUT/$name.log" &&
    grep -qx 'guest: lever panel' "$OUT/$name.log" ||
    { echo "$T with --lever 12: exit $rc"; tail -n 1 "$OUT/$name.log"; fail=1; }
  run "$name-usa" "$e" "$r" --frames 2 --title usa
  [ "$rc" -eq 2 ] && [ "$(fails "$name-usa")" = "guest: FAIL title: this image is $T's code.elf, not USA Rev 1's" ] ||
    { echo "$T as usa: exit $rc"; fails "$name-usa"; fail=1; }
  echo "ran: $T, 60 frames with --lever 12, --title usa refused"
done
[ "$fail" -eq 0 ] || exit 1
echo "title-images: $TITLE_NAME runs as its row, another row refused, a changed copy stopped at its region request by its hash"
