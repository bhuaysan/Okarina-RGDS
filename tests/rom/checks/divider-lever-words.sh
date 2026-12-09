# ROADMAP item 111, runtime/guest/main.cpp divider_patch: --lever 4 changes two words of USA Rev 1's
# code.elf and checks both first; an image in which either word differs is refused by name before
# the guest runs (exit 2), even when the word lies in the image's executable segment (smoke.elf,
# tests/guest/run.sh, has no segment there and so never reaches the word comparison). Two copies of
# code.elf under $OUT, each with one of the two words changed in its immediate's low bit, are
# refused; the unchanged copy runs with "guest: lever divider 1". Counts only, never bytes
# (AGENTS.md section 1); the copies stay under $OUT and are removed. A changed copy's hash is in no
# title row (runtime/guest/title.h), so it runs as the USA row by name (--title, naming its region): the words
# stay the second check behind the hash.
# expect: divider-lever-words: --lever 4 refused on code.elf with either divider word changed (2 of 2) before the guest runs; the unchanged copy runs
. tests/rom/lib.sh; title_facts
[ -f "$ELF" ] || { echo "skip no code.elf at $ELF"; exit 0; }
[ -f "${ROM%:*:*}" ] || { echo "skip no ROM at ${ROM%:*:*}"; exit 0; }
python3 - "$ELF" "$OUT" "$DIV_FRAME" "$DIV_PRESENT" <<'PY' || exit 1
import struct, sys
src, out = sys.argv[1], sys.argv[2]
words = (int(sys.argv[3], 16), int(sys.argv[4], 16))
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
for k, vaddr in enumerate(words):   # divider_patch's kDividerWords
    o = offset(vaddr)
    w, = struct.unpack_from("<I", d, o)
    b = bytearray(d)
    struct.pack_into("<I", b, o, w ^ 1)   # the immediate's low bit: another add, not the lever's
    open(f"{out}/word{k}.elf", "wb").write(b)
PY
refused=0
for k in 0 1; do
  rc=0
  sh tools/run-guest.sh "$OUT/word$k.elf" 60 "$GUEST" --title "$TITLE_OPT" --romfs "$ROM" --save-dir "$OUT" --frames 2 --lever 4 >"$OUT/word$k.log" 2>&1 || rc=$?
  if [ "$rc" -eq 2 ] && ! grep -q '^guest: enter' "$OUT/word$k.log" && ! grep -q '^guest: lever divider 1$' "$OUT/word$k.log" &&
     [ "$(grep -a '^guest: FAIL' "$OUT/word$k.log")" = "guest: FAIL lever: divider 1: the divider's words are not this image's ($TITLE_NAME's code.elf only)" ]; then
    refused=$((refused + 1))
  else
    echo "word $k changed: exit $rc, not refused"; grep -a -e '^guest: FAIL' -e '^guest: lever' "$OUT/word$k.log" | head -n 2
  fi
done
mkdir -p "$OUT/save"
rc=0
sh tools/run-guest.sh "$OUT/same.elf" 60 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save" --frames 2 --lever 4 >"$OUT/same.log" 2>&1 || rc=$?
rm -f "$OUT/same.elf" "$OUT/word0.elf" "$OUT/word1.elf"
[ "$rc" -eq 4 ] && grep -q '^guest: lever divider 1$' "$OUT/same.log" || { echo "the unchanged copy: exit $rc"; tail -n 2 "$OUT/same.log"; exit 1; }
[ "$refused" -eq 2 ] || exit 1
echo "divider-lever-words: --lever 4 refused on code.elf with either divider word changed (2 of 2) before the guest runs; the unchanged copy runs"
