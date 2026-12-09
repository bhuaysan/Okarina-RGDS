# Round 200 (ROADMAP D30 as amended), runtime/guest/main.cpp poll_patch: the guest rewrites the
# movie thread's poll-loop back-edge (`bhi 0x004946D8` at 0x00494BE4 of USA Rev 1's code.elf) into
# a branch to its poll-yield stub, and checks the word first: a copy of code.elf with that word's
# offset field changed in its low bit is refused by name before the guest runs (exit 2); the
# unchanged copy runs. Counts only, never bytes (AGENTS.md section 1); the copies stay under $OUT
# and are removed. The changed copy's hash is in no title row (runtime/guest/title.h), so it runs
# as the USA row by name (--title, naming its region): the word stays the second check behind the hash.
# expect: poll-yield-words: code.elf with the poll loop's branch changed is refused before the guest runs; the unchanged copy runs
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
open(f"{out}/same.elf", "wb").write(d)
o = offset(site)   # poll_patch's kPollSite
w, = struct.unpack_from("<I", d, o)
b = bytearray(d)
struct.pack_into("<I", b, o, w ^ 1)   # the branch's offset field's low bit: another target
open(f"{out}/word.elf", "wb").write(b)
PY
rc=0
sh tools/run-guest.sh "$OUT/word.elf" 60 "$GUEST" --title "$TITLE_OPT" --romfs "$ROM" --save-dir "$OUT" --frames 2 >"$OUT/word.log" 2>&1 || rc=$?
refused=0
if [ "$rc" -eq 2 ] && ! grep -q '^guest: enter' "$OUT/word.log" &&
   [ "$(grep -a '^guest: FAIL' "$OUT/word.log")" = "guest: FAIL patch: poll yield: the movie thread's branch is not this image's ($TITLE_NAME's code.elf only)" ]; then
  refused=1
else
  echo "the changed word: exit $rc, not refused"; grep -a -e '^guest: FAIL' "$OUT/word.log" | head -n 2
fi
mkdir -p "$OUT/save"
rc=0
sh tools/run-guest.sh "$OUT/same.elf" 60 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save" --frames 2 >"$OUT/same.log" 2>&1 || rc=$?
rm -f "$OUT/same.elf" "$OUT/word.elf"
[ "$rc" -eq 4 ] || { echo "the unchanged copy: exit $rc"; tail -n 2 "$OUT/same.log"; exit 1; }
[ "$refused" -eq 1 ] || exit 1
echo "poll-yield-words: code.elf with the poll loop's branch changed is refused before the guest runs; the unchanged copy runs"
