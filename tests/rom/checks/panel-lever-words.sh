# ROADMAP item 111 (b), runtime/guest/main.cpp panel_patch: --lever 8 changes three words of USA
# Rev 1's code.elf (the camera's `vstr s0, [r5, #20]` at 0x00478F30, 0x00478FD8, 0x0047905C) and
# checks all three first; an image in which any of them differs is refused by name before the
# guest runs (exit 2). Three copies of code.elf under $OUT, each with one word's offset field
# changed in its low bit, are refused; the unchanged copy runs with "guest: lever panel". Counts
# only, never bytes (AGENTS.md section 1); the copies stay under $OUT and are removed. A changed
# copy's hash is in no title row (runtime/guest/title.h), so it runs as the USA row by name
# (--title, naming its region): the words stay the second check behind the hash.
# expect: panel-lever-words: --lever 8 refused on code.elf with any camera word changed (3 of 3) before the guest runs; the unchanged copy runs
. tests/rom/lib.sh; title_facts
[ -f "$ELF" ] || { echo "skip no code.elf at $ELF"; exit 0; }
[ -f "${ROM%:*:*}" ] || { echo "skip no ROM at ${ROM%:*:*}"; exit 0; }
python3 - "$ELF" "$OUT" "$PANEL_1" "$PANEL_2" "$PANEL_3" <<'PY' || exit 1
import struct, sys
src, out = sys.argv[1], sys.argv[2]
sites = [int(a, 16) for a in sys.argv[3:6]]
d = open(src, "rb").read()
phoff, = struct.unpack_from("<I", d, 28)
phentsize, phnum = struct.unpack_from("<HH", d, 42)
def offset(vaddr):
    for i in range(phnum):
        p_type, off, va, _, filesz, _, flags, _ = struct.unpack_from("<8I", d, phoff + i * phentsize)
        if p_type == 1 and flags & 1 and va <= vaddr and vaddr + 4 <= va + filesz:
            return off + vaddr - va
    sys.exit(f"0x{vaddr:08x} is in no executable segment of code.elf")
open(f"{out}/same.elf", "wb").write(d)
for k, vaddr in enumerate(sites):   # panel_patch's kPanelSites
    o = offset(vaddr)
    w, = struct.unpack_from("<I", d, o)
    b = bytearray(d)
    struct.pack_into("<I", b, o, w ^ 1)   # the offset field's low bit: another store, not the lever's
    open(f"{out}/word{k}.elf", "wb").write(b)
PY
refused=0
for k in 0 1 2; do
  rc=0
  sh tools/run-guest.sh "$OUT/word$k.elf" 60 "$GUEST" --title "$TITLE_OPT" --romfs "$ROM" --save-dir "$OUT" --frames 2 --lever 8 >"$OUT/word$k.log" 2>&1 || rc=$?
  if [ "$rc" -eq 2 ] && ! grep -q '^guest: enter' "$OUT/word$k.log" && ! grep -q '^guest: lever panel$' "$OUT/word$k.log" &&
     [ "$(grep -a '^guest: FAIL' "$OUT/word$k.log")" = "guest: FAIL lever: panel: the camera's words are not this image's ($TITLE_NAME's code.elf only)" ]; then
    refused=$((refused + 1))
  else
    echo "word $k changed: exit $rc, not refused"; grep -a -e '^guest: FAIL' -e '^guest: lever' "$OUT/word$k.log" | head -n 2
  fi
done
mkdir -p "$OUT/save"
rc=0
sh tools/run-guest.sh "$OUT/same.elf" 60 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save" --frames 2 --lever 8 >"$OUT/same.log" 2>&1 || rc=$?
rm -f "$OUT/same.elf" "$OUT/word0.elf" "$OUT/word1.elf" "$OUT/word2.elf"
[ "$rc" -eq 4 ] && grep -q '^guest: lever panel$' "$OUT/same.log" || { echo "the unchanged copy: exit $rc"; tail -n 2 "$OUT/same.log"; exit 1; }
[ "$refused" -eq 3 ] || exit 1
echo "panel-lever-words: --lever 8 refused on code.elf with any camera word changed (3 of 3) before the guest runs; the unchanged copy runs"
