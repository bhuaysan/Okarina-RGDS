#!/bin/sh
# romtool test gate: runs against synthetic fixtures only (no game data).
set -eu
cd "$(dirname "$0")/.."

BUILD=${BUILD:-build}
ROMTOOL="$BUILD/romtool"
FIX=build/fixtures
mkdir -p "$FIX"

[ -x "$ROMTOOL" ] || { echo "FAIL: build romtool first (cmake --build $BUILD)"; exit 1; }

# A fixture generator that fails (disk full, unwritable build/, a python error) must say which
# file it was writing: under `set -e` the script used to stop with nothing on stdout (review 133).
# genfix <output path> <generator command...>: the path is the generator's own first argument.
genfix() {
  out=$1
  shift
  "$@" || { echo "FAIL: fixture write failed, exit $?: $out ($*)" >&2; exit 1; }
  [ -e "$out" ] || { echo "FAIL: fixture generator exited 0 but wrote nothing: $out" >&2; exit 1; }
}
# Whatever else ends the script early under `set -e`, it still names itself: a gate that stops
# without a verdict is a failure that says so.
verdict=0
trap 'rc=$?; if [ "$rc" -ne 0 ] && [ "$verdict" -eq 0 ]; then echo "FAIL: tests/run.sh stopped with exit $rc before its verdict (a command failed under set -e; see the lines above)"; fi' EXIT

genfix "$FIX/good.cci" python3 tests/fixtures/make_fixture.py "$FIX/good.cci" >/dev/null
genfix "$FIX/bad-exheader.cci" python3 tests/fixtures/make_fixture.py "$FIX/bad-exheader.cci" --tamper-exheader >/dev/null
genfix "$FIX/bad-exefs.cci" python3 tests/fixtures/make_fixture.py "$FIX/bad-exefs.cci" --tamper-exefs >/dev/null
genfix "$FIX/bad-superblock.cci" python3 tests/fixtures/make_fixture.py "$FIX/bad-superblock.cci" --tamper-superblock >/dev/null
genfix "$FIX/bad-payload.cci" python3 tests/fixtures/make_fixture.py "$FIX/bad-payload.cci" --code-noise >/dev/null
genfix "$FIX/bad-codehash.cci" python3 tests/fixtures/make_fixture.py "$FIX/bad-codehash.cci" --tamper-code-hash >/dev/null
genfix "$FIX/bad-romfs-extent.cci" python3 tests/fixtures/make_fixture.py "$FIX/bad-romfs-extent.cci" --tamper-romfs-extent >/dev/null
genfix "$FIX/bad-romfs-cycle.cci" python3 tests/fixtures/make_fixture.py "$FIX/bad-romfs-cycle.cci" --tamper-romfs-cycle >/dev/null
genfix "$FIX/bad-merkle.cci" python3 tests/fixtures/make_fixture.py "$FIX/bad-merkle.cci" --tamper-merkle >/dev/null
genfix "$FIX/unused-hash.cci" python3 tests/fixtures/make_fixture.py "$FIX/unused-hash.cci" --tamper-unused-hash >/dev/null
python3 tests/fixtures/make_fixture.py --raw-blob "$FIX/blob.bin" >/dev/null
python3 tests/fixtures/make_fixture.py --raw-nocode-blob "$FIX/nocode.bin" >/dev/null
genfix "$FIX/compressed.cci" python3 tests/fixtures/make_fixture.py "$FIX/compressed.cci" --code-compressed >/dev/null
genfix "$FIX/lie.cci" python3 tests/fixtures/make_fixture.py "$FIX/lie.cci" --compressed-lie >/dev/null
: > "$FIX/empty.bin"

fail=0
expect() { # expect <exit-code> <label> <cmd...>
  want=$1; label=$2; shift 2
  set +e
  out=$("$@" 2>&1); code=$?
  set -e
  if [ "$code" -ne "$want" ]; then
    echo "FAIL: $label (exit $code, want $want)"
    echo "$out" | sed 's/^/      /'
    fail=1
  else
    echo "ok:   $label"
  fi
  LAST_OUT=$out
}

expect 0 "verif accepts a well-formed dump"      "$ROMTOOL" verif "$FIX/good.cci"
case "$LAST_OUT" in
  *"exheader sha256"*"decrypted + intact"*) echo "ok:   verif reports the decryption check" ;;
  *) echo "FAIL: verif did not report the exheader check"; fail=1 ;;
esac

# The superblock hashes authenticate the region headers, i.e. the entry table
# .code is read through. Without them "the payload is not code" could always be
# an offset of our own making rather than Nintendo's file.
case "$LAST_OUT" in
  *"ExeFS superblock sha256"*"matches"*"RomFS superblock sha256"*"matches"*)
    echo "ok:   verif authenticates both superblocks" ;;
  *) echo "FAIL: verif did not verify the ExeFS/RomFS superblocks"; fail=1 ;;
esac

# The RomFS IVFC hash tree: the whole 451 MiB payload is only "the user's dump" if
# Nintendo's own chain verifies, so verif must report it, not a NOT-verified note.
case "$LAST_OUT" in
  *"RomFS merkle chain"*"all match"*) echo "ok:   verif verifies the RomFS hash tree" ;;
  *) echo "FAIL: verif did not verify the RomFS merkle chain"; fail=1 ;;
esac
expect 1 "verif rejects a broken merkle chain"   "$ROMTOOL" verif "$FIX/bad-merkle.cci"

# Per-file hashes are what make "these are Nintendo's bytes" checkable: without
# them every surprising payload could still be blamed on our extraction.
case "$LAST_OUT" in
  *"ExeFS per-file sha256"*"match"*) echo "ok:   verif checks the per-file hashes" ;;
  *) echo "FAIL: verif did not check the ExeFS per-file hashes"; fail=1 ;;
esac

expect 1 "verif rejects a bad exheader hash"     "$ROMTOOL" verif "$FIX/bad-exheader.cci"
expect 1 "verif rejects an exefs outside range"  "$ROMTOOL" verif "$FIX/bad-exefs.cci"
expect 1 "verif rejects a bad superblock hash"   "$ROMTOOL" verif "$FIX/bad-superblock.cci"
expect 1 "verif rejects a per-file hash mismatch" "$ROMTOOL" verif "$FIX/bad-codehash.cci"

# Unused ExeFS hash slots hold arbitrary bytes in shipped containers: the owner's
# .3ds and .cia of the same build differ only there and both verify (A27). A tool
# that hashed the whole ExeFS region would call that corruption.
expect 0 "verif accepts arbitrary unused hash slots" "$ROMTOOL" verif "$FIX/unused-hash.cci"
n_unused=$("$ROMTOOL" payload "$FIX/unused-hash.cci" 2>/dev/null | sed -n 's/.*sha256 \([0-9a-f]\{64\}\).*/\1/p')
n_good=$("$ROMTOOL" payload "$FIX/good.cci" 2>/dev/null | sed -n 's/.*sha256 \([0-9a-f]\{64\}\).*/\1/p')
if [ -n "$n_unused" ] && [ "$n_unused" = "$n_good" ]; then
  echo "ok:   unused hash slots do not disturb the .code hash"
else
  echo "FAIL: a tampered unused hash slot changed the .code hash"; fail=1
fi
# `romtool raw` is how a decoded image would be found inside a memory dump, so it is
# graded against a blob whose code region we placed ourselves: the offset must come
# back, and a dump with no code must report none rather than the best-looking window.
expect 0 "raw measures a containerless blob"    "$ROMTOOL" raw "$FIX/blob.bin"
expect 0 "raw --scan finds the code region"     "$ROMTOOL" raw "$FIX/blob.bin" --scan
case "$LAST_OUT" in
  *"longest contiguous code-like run: 2 window"*"run starts at  0x00004000"*)
    echo "ok:   raw locates the known code region" ;;
  *) echo "FAIL: raw did not locate the planted code region at 0x4000"; fail=1 ;;
esac
expect 0 "raw states a zero finding"            "$ROMTOOL" raw "$FIX/empty.bin" --scan
case "$LAST_OUT" in
  *"no code found anywhere"*) echo "ok:   raw states the zero instead of omitting it" ;;
  *) echo "FAIL: raw reported zero by silence"; fail=1 ;;
esac
expect 1 "raw refuses a directory"              "$ROMTOOL" raw "$FIX" --scan
expect 0 "raw --scan runs"                      "$ROMTOOL" raw "$FIX/nocode.bin" --scan
case "$LAST_OUT" in
  *"0 window(s) with AL >= 60 %"*) echo "ok:   raw reports no code in a noise-only blob" ;;
  *) echo "FAIL: raw claims code where there is none"; fail=1 ;;
esac
# The payload is not code when the exheader says it is compressed: it is LZrev. Every
# conclusion this project drew for a day came from measuring the stored bytes, so the
# decoder and its refusals are gated rather than trusted.
expect 0 "payload decodes a compressed .code"   "$ROMTOOL" payload "$FIX/compressed.cci"
case "$LAST_OUT" in
  *"LZrev decoded"*) echo "ok:   payload names the codec it applied" ;;
  *) echo "FAIL: payload decoded without saying so"; fail=1 ;;
esac
case "$LAST_OUT" in
  *"page-aligned span 8192 B: exact match"*)
    echo "ok:   decoded size matches the exheader" ;;
  *) echo "FAIL: decoded size did not match the exheader span"; fail=1 ;;
esac
expect 0 "decode writes the image"              "$ROMTOOL" decode "$FIX/compressed.cci" --out "$FIX/dec"
if [ "$(wc -c < "$FIX/dec/code.image" 2>/dev/null || echo 0)" = "8192" ]; then
  echo "ok:   decoded image is the declared size on disk"
else
  echo "FAIL: decode wrote the wrong number of bytes"; fail=1
fi
# A flag that lies must be refused: reporting garbage as code is worse than failing.
expect 1 "payload refuses a lying compressed flag" "$ROMTOOL" payload "$FIX/lie.cci"
# Hashing is over the stored bytes, so compression must not disturb verification.
expect 0 "verif accepts a compressed .code"     "$ROMTOOL" verif "$FIX/compressed.cci"
expect 0 "list works"                            "$ROMTOOL" list "$FIX/good.cci"
expect 0 "list --json works"                     "$ROMTOOL" list "$FIX/good.cci" --json

# platform gcc links libstdc++ without the static runtime flag on some hosts
expect 0 "extract writes files"                  "$ROMTOOL" extract "$FIX/good.cci" --out "$FIX/out1"
expect 0 "extract is repeatable"                 "$ROMTOOL" extract "$FIX/good.cci" --out "$FIX/out2"

if diff -q "$FIX/out1/manifest.json" "$FIX/out2/manifest.json" >/dev/null 2>&1; then
  echo "ok:   manifest is deterministic"
else
  echo "FAIL: manifest differs between runs"; fail=1
fi

for f in exefs/code.bin exefs/banner exefs/logo; do
  [ -s "$FIX/out1/$f" ] || { echo "FAIL: missing $f"; fail=1; }
done
grep -q '"code.bin"' "$FIX/out1/manifest.json" || { echo "FAIL: manifest lacks code.bin"; fail=1; }

expect 0 "elf emits an analysable image"          "$ROMTOOL" elf "$FIX/good.cci" --out "$FIX/elf"
python3 - "$FIX/elf/code.elf" <<'PYEOF'
import struct, sys
d = open(sys.argv[1], 'rb').read()
assert d[:4] == b'\x7fELF', "magic"
assert d[4] == 1 and d[5] == 1, "ELFCLASS32 + little endian"
etype, machine = struct.unpack_from('<HH', d, 16)
entry, phoff = struct.unpack_from('<II', d, 24)
phnum = struct.unpack_from('<H', d, 44)[0]
assert (etype, machine) == (2, 40), f"ET_EXEC/EM_ARM, got {etype}/{machine}"
assert entry == 0x100000, "entry/base"
assert phnum >= 1, "at least one PT_LOAD"
PF_X, PF_W, PF_R = 1, 2, 4
execs = 0
stacks = []
for i in range(phnum):
    ptype, off, vaddr, _, filesz, memsz, flags, align = struct.unpack_from(
        '<IIIIIIII', d, phoff + i * 32)
    if ptype == 0x6474e551:   # PT_GNU_STACK: carries the main-thread stack size, maps nothing
        assert (off, vaddr, filesz) == (0, 0, 0), "PT_GNU_STACK maps nothing"
        assert flags == (PF_R | PF_W), "a stack is never executable"
        stacks.append(memsz)
        continue
    assert ptype == 1, "PT_LOAD"
    assert align == 0x1000, "page aligned"
    assert vaddr % 0x1000 == off % 0x1000, f"PT_LOAD {i} congruence"
    assert flags & PF_R, f"PT_LOAD {i} must be readable"
    assert filesz <= memsz, f"PT_LOAD {i} filesz <= memsz"
    assert off + filesz <= len(d), f"PT_LOAD {i} inside the file"
    if flags & PF_X:
        execs += 1
        assert not (flags & PF_W), "no writable+executable segment"
# Exactly one executable segment, and it is the lowest-addressed one: that is the
# property that stops rodata being disassembled as code.
assert execs == 1, f"exactly one executable segment, got {execs}"
# The stack size is the fixture's planted exheader value (make_fixture.py STACK_SIZE): a
# header that is missing, doubled or carries another number is a loader given a wrong stack.
assert stacks == [0x4000], f"exactly one PT_GNU_STACK of 0x4000 bytes, got {stacks}"
first = struct.unpack_from('<I', d, phoff + 8)[0]
for i in range(phnum):
    vaddr, flags = struct.unpack_from('<I', d, phoff + i * 32 + 8)[0], \
                   struct.unpack_from('<I', d, phoff + i * 32 + 24)[0]
    if flags & PF_X:
        assert vaddr == first, "the executable segment is the lowest"
print("ok:   elf header/segment validated, stack size carried")
PYEOF

# Function seeding (PLAN.md 11, M1's entry gate: the analyser saw one procedure
# because we handed it no symbols). A seed is a decodable prologue word, so the
# fixture plants a known set in .text AND decoys in .rodata: the scan must find the
# first and ignore the second. Empty is checked first - an always-empty table passes
# a loosely written positive case.
planted=$(grep -c '^text ' "$FIX/good.cci.prologues")
case "$LAST_OUT" in  # the elf run above
  *"symtab         $planted STT_FUNC seeds"*)
    echo "ok:   the printed seed count is the fixture's planted $planted" ;;
  *) echo "FAIL: the seed count is not the planted $planted"; fail=1 ;;
esac
genfix "$FIX/noprologues.cci" python3 tests/fixtures/make_fixture.py "$FIX/noprologues.cci" --code-noprologues >/dev/null
expect 0 "elf seeds nothing from a .text with no prologue" \
  "$ROMTOOL" elf "$FIX/noprologues.cci" --out "$FIX/elf0"
case "$LAST_OUT" in
  *"symtab         0 STT_FUNC seeds"*"nothing to seed"*)
    echo "ok:   an empty seed set is stated, not left silent" ;;
  *) echo "FAIL: elf did not report zero seeds"; fail=1 ;;
esac
if python3 tests/elf-symtab.py "$FIX/elf0/code.elf" "$FIX/noprologues.cci.prologues" \
     --expect-empty &&
   python3 tests/elf-symtab.py "$FIX/elf/code.elf" "$FIX/good.cci.prologues"; then
  echo "ok:   the symtab is exactly the planted prologues, decoys excluded"
else
  echo "FAIL: the symtab does not match the planted prologues"; fail=1
fi

# The flat fallback (docs/rom-layout.md): when the exheader's split cannot be applied
# there is no byte range known to be code, so seeding is refused instead of run over
# the whole image - which is how a "seed from prologues" pass turns .rodata constants
# into functions. The fixture plants prologues in .text AND decoys in .rodata, so
# "0 symbols" cannot come from an image that merely has no prologues; the sidecar
# proves the words are there. The three-segment run above is the other direction.
expect 0 "elf refuses to seed a flat image" \
  "$ROMTOOL" elf "$FIX/bad-exheader.cci" --out "$FIX/elfflat"
case "$LAST_OUT" in
  *"one flat RX segment"*"0 seeds: exheader split not applied, so no byte range is known to be code"*)
    echo "ok:   the flat image prints why it seeded nothing" ;;
  *) echo "FAIL: the flat elf did not state that no code range is known"; fail=1 ;;
esac
if python3 tests/elf-symtab.py "$FIX/elfflat/code.elf" "$FIX/bad-exheader.cci.prologues" \
     --expect-refused; then
  echo "ok:   the flat symtab is empty although the image holds prologues"
else
  echo "FAIL: the flat symtab is not the refused empty table"; fail=1
fi

# CFG recovery: the graph is the product, so it is graded against the fixture's own
# layout constants - node set, edge set, unresolved list - and never against the tool.
TIMEOUT=$(command -v timeout || true)   # absent: CI's own limit is the backstop
genfix "$FIX/cfg.cci" python3 tests/fixtures/make_fixture.py "$FIX/cfg.cci" --cfg planted >/dev/null
genfix "$FIX/selfloop.cci" python3 tests/fixtures/make_fixture.py "$FIX/selfloop.cci" --cfg selfloop >/dev/null
expect 0 "cfg recovers the planted graph"       "$ROMTOOL" cfg "$FIX/cfg.cci" --out "$FIX/cfg"
case "$LAST_OUT" in
  *"seeds prologues+image-base (1 prologue"*"unresolved 9"*)
    echo "ok:   cfg states its seed set and its nine unresolved block ends" ;;
  *) echo "FAIL: cfg did not state its seed set or its unresolved count"; fail=1 ;;
esac
# The planted tail is one block per ending form: two LDR-pc bases (even and odd, which the
# old bit-16 test told apart), a prefetch hint that must not become an edge, and a BLX
# <immediate> that must. Behind it is the fall-through chain: an indirect call and every
# conditional block end, each of which must lead on to the next word, while the five
# unconditional ends must not. cfg-check.py names each of them; this line proves it ran.
python3 tests/cfg-check.py "$FIX/cfg/code.cfg.json" "$FIX/cfg.cci.cfg" ||
  { echo "FAIL: the CFG is not the planted graph"; fail=1; }
# Only edge is a branch to itself: without a visited set the pass never returns. It also
# carries no prologue, so the base is its only seed - and none of the planted ending forms,
# so it is the negative direction: a graph with no such word must acquire no such entry.
expect 0 "cfg terminates on a self-loop" $TIMEOUT 20 "$ROMTOOL" cfg "$FIX/selfloop.cci" \
  --out "$FIX/sl"
case "$LAST_OUT" in
  *"unresolved 0"*) echo "ok:   a graph without an indirect jump reports none" ;;
  *) echo "FAIL: the self-loop graph acquired an unresolved entry"; fail=1 ;;
esac
python3 tests/cfg-check.py "$FIX/sl/code.cfg.json" "$FIX/selfloop.cci.cfg" ||
  { echo "FAIL: the self-loop graph is not the planted one"; fail=1; }

# The ISA decoder, graded on hand-encoded words (recomp/decode_test.cpp). What this adds
# is what such a table cannot say about itself: that it covered anything, and that both
# refusal directions ran - decoding nothing, or refusing nothing, also exits 0.
DECODE="$BUILD/decode_test"
[ -x "$DECODE" ] || { echo "FAIL: build decode_test first (cmake --build $BUILD)"; exit 1; }
expect 0 "decoder accepts its fixture table" "$DECODE"
case "$LAST_OUT" in
  *"DECODE TESTS: PASS"*) echo "ok:   decoder states its verdict" ;;
  *) echo "FAIL: decoder printed no verdict"; fail=1 ;;
esac
# "ISA: N of M fixture words decoded" needs 0 < N < M: refusing everything and
# accepting everything are both wrong, and both satisfy a one-sided check.
counts=$(printf '%s\n' "$LAST_OUT" |
  sed -n 's/^ISA: \([0-9]*\) of \([0-9]*\) fixture words decoded.*/\1 \2/p')
set -- $counts
if [ "${1:-0}" -gt 0 ] && [ "${1:-0}" -lt "${2:-0}" ]; then
  echo "ok:   ISA coverage is $1 of $2 words, refusals counted"
else
  echo "FAIL: ISA coverage line reads '${counts:-none}' - need 0 < decoded < total"
  fail=1
fi
# Unallocated and unsupported must be told apart, each with a stated reason.
case "$LAST_OUT" in
  *"unallocated"*"UNDEFINED"*) echo "ok:   an unallocated encoding is refused as unallocated" ;;
  *) echo "FAIL: no unallocated refusal carrying its reason"; fail=1 ;;
esac
case "$LAST_OUT" in
  *"unsupported"*"block data transfer"*)
    echo "ok:   an unimplemented form is refused by name" ;;
  *) echo "FAIL: no unsupported refusal naming the form"; fail=1 ;;
esac
# A5.2.10 Table A5-12: bit 22 is the byte flag, so SWPB is `op` 0100 - a real instruction -
# and `op` 0010 is UNDEFINED. Round 003 read bit 21 as the byte flag and got both answers
# backwards: SWPB refused as undefined, and 0010 reported as a swap. A substring check cannot
# see that, so each word is matched on its own row.
printf '%s\n' "$LAST_OUT" | grep -qE '^unsupported e1420091 .*SWPB' &&
  echo "ok:   SWPB (op 0100) is refused as an unimplemented instruction" ||
  { echo "FAIL: SWPB was not refused as unsupported with its name"; fail=1; }
printf '%s\n' "$LAST_OUT" | grep -qE '^unallocated e1200090 .*UNDEFINED' &&
  echo "ok:   sync op 0010 is refused as unallocated, not as a swap" ||
  { echo "FAIL: sync op 0010 did not come back unallocated"; fail=1; }
# A5.2.4: the modified constant is the imm8 byte rotated right by twice `rotate_imm`, so a
# decoder that returns the raw byte is wrong on this row and right on every other immediate.
printf '%s\n' "$LAST_OUT" | grep -qE '^ok +e3a004ff .*imm=0xff000000' &&
  echo "ok:   a rotated immediate decodes to its rotated value" ||
  { echo "FAIL: the rotated immediate was not expanded past its imm8 field"; fail=1; }

# The Thumb-1 decoder (recomp/thumb_decode_test.cpp): same two-sided rule, plus the one this
# slice exists for - both 32-bit prefix classes refused as Thumb-2, never read as two
# instructions. Emptiness is asserted too: a table with no rows would also exit 0.
THUMB="$BUILD/thumb_decode_test"
[ -x "$THUMB" ] || { echo "FAIL: build thumb_decode_test first"; exit 1; }
expect 0 "thumb decoder accepts its fixture table" "$THUMB"
case "$LAST_OUT" in
  *"THUMB DECODE TESTS: PASS"*) echo "ok:   thumb decoder states its verdict" ;;
  *) echo "FAIL: thumb decoder printed no verdict"; fail=1 ;;
esac
counts=$(printf '%s\n' "$LAST_OUT" | sed -n 's/^THUMB: \([0-9]*\) of \([0-9]*\) fixture.*/\1 \2/p')
set -- $counts
[ "${1:-0}" -gt 0 ] && [ "${1:-0}" -lt "${2:-0}" ] &&
  echo "ok:   Thumb coverage is $1 of $2 halfwords, refusals counted" ||
  { echo "FAIL: Thumb coverage reads '${counts:-none}' - need 0 < decoded < total"; fail=1; }
for prefix in e800 f000; do
  printf '%s\n' "$LAST_OUT" | grep -q "^unsupported $prefix .*Thumb-2" &&
    echo "ok:   0x$prefix is refused as Thumb-2" ||
    { echo "FAIL: 0x$prefix was not refused as unsupported Thumb-2"; fail=1; }
done
# Every implemented form must have a row; the count comes from the decode table, so a form added
# with no fixture shows up short rather than passing on a hand-kept mask.
forms=$(printf '%s\n' "$LAST_OUT" | sed -n 's/.* \([0-9]*\) of \([0-9]*\) forms covered with rows.*/\1 \2/p')
set -- $forms
[ "${1:-0}" -gt 0 ] && [ "${1:-0}" = "${2:-0}" ] &&
  echo "ok:   all $2 implemented Thumb forms have a fixture row" ||
  { echo "FAIL: Thumb form coverage reads '${forms:-none}' - some form has no row"; fail=1; }
# The four forms whose every opcode writes NZCV have no S bit, so a decoder that reports none is
# wrong. The count in this line is built from decoded rows (status ok, form matched, set_flags
# yes), so deleting one of those forms from the decoder drops it to 3 and this fails: it printed
# "4 ... each asserted" from the fixture table before round 011, in the one state where those rows
# all refused. The section labels come from the policy table, one per form, because their numbering
# is unsettled (docs/spikes/S6) and a range label would assert the settlement.
printf '%s\n' "$LAST_OUT" | grep -q "^FLAGS: 4 always-flag forms confirmed on a decoded row:" &&
  echo "ok:   the four always-flag forms are each confirmed by a decoded row" ||
  { echo "FAIL: the Thumb flag-write policy no longer covers the four always-flag forms"; fail=1; }

# Completeness has to be able to fail, which round 004's reviewer disproved: a form added with no
# fixture row left the gate green. The self-check feeds that mutation in, per form, and the
# reverse one - a row naming a form the table does not have.
expect 0 "thumb completeness check can fail" "$THUMB" --self-check
case "$LAST_OUT" in
  *"COMPLETENESS SELF-CHECK: PASS"*) echo "ok:   self-check states its verdict" ;;
  *) echo "FAIL: thumb completeness self-check printed no verdict"; fail=1 ;;
esac
dropped=$(printf '%s\n' "$LAST_OUT" | sed -n 's/^self-check: \([0-9]*\) of \([0-9]*\) forms caught with no row.*/\1 \2/p')
set -- $dropped
[ "${1:-0}" -ge 11 ] && [ "${1:-0}" = "${2:-0}" ] &&
  echo "ok:   each of the $2 forms fails coverage when its rows are dropped" ||
  { echo "FAIL: self-check caught '${dropped:-none}' forms - the coverage check is vacuous"; fail=1; }
printf '%s\n' "$LAST_OUT" | grep -q "^self-check: a row naming form 0x7f is caught" &&
  echo "ok:   a row naming a form outside the table fails coverage" ||
  { echo "FAIL: an unknown form in a row did not fail coverage"; fail=1; }

# The VFPv2 decoder (recomp/vfp_decode_test.cpp): same two-sided rule, plus the two refusals
# this slice is accountable for - double precision refused as unsupported, NEON by name - and
# the decoded-count floor, because a decoder that decodes nothing exits 0.
VFP="$BUILD/vfp_decode_test"
[ -x "$VFP" ] || { echo "FAIL: build vfp_decode_test first"; exit 1; }
expect 0 "vfp decoder accepts its fixture table" "$VFP"
case "$LAST_OUT" in
  *"VFP DECODE TESTS: PASS"*) echo "ok:   vfp decoder states its verdict" ;;
  *) echo "FAIL: vfp decoder printed no verdict"; fail=1 ;;
esac
counts=$(printf '%s\n' "$LAST_OUT" | sed -n 's/^VFP: \([0-9]*\) of \([0-9]*\) fixture words decoded.*/\1 \2/p')
set -- $counts
[ "${1:-0}" -gt 0 ] && [ "${1:-0}" -lt "${2:-0}" ] &&
  echo "ok:   VFP coverage is $1 of $2 words, refusals counted" ||
  { echo "FAIL: VFP coverage reads '${counts:-none}' - need 0 < decoded < total"; fail=1; }
# One grep per row: a substring check cannot see a row decoded as the wrong form.
for row in "ee388a89 data_proc VADD" "ee732a63 data_proc VSUB" "ee6ffa2e data_proc VMUL" \
           "eec54a25 data_proc VDIV" "eeb70a00 move_imm VMOV" "eef02a43 move_reg VMOV" \
           "eeb40a60 compare VCMP" "eeb50a40 compare VCMP" "eeb50ac0 compare VCMP" \
           "edd21a02 load_store VLDR" "ed420a01 load_store VSTR" \
           "eef10a10 core_transfer VMRS" "eee13a10 core_transfer VMSR" \
           "eef80a10 core_transfer VMRS"; do
  set -- $row
  printf '%s\n' "$LAST_OUT" | grep -qE "^ok +$1 .* $2 +$3 " && echo "ok:   $1 decodes as $3 ($2)" ||
    { echo "FAIL: $1 did not decode as $3 in form $2"; fail=1; }
done
printf '%s\n' "$LAST_OUT" | grep -qE '^unsupported ee310b02 .*double-precision' &&
  echo "ok:   a double-precision word is refused as unsupported" || { echo "FAIL: double precision not refused"; fail=1; }
printf '%s\n' "$LAST_OUT" | grep -qE '^unsupported f2220844 .*NEON' &&
  echo "ok:   a NEON word is refused by name" || { echo "FAIL: NEON not refused by name"; fail=1; }

# The fields this decoder exists to get right, each a word that used to pass as the instruction
# it is not. A7.6 Table A7-19 keys bits[24:20], so bit 24 = 0 is a register list (VLDM/VSTM),
# not a VLDR/VSTR with pre = 0: a prologue push read as one load has neither the right count nor
# the right base update. Refused by name rather than decoded.
printf '%s\n' "$LAST_OUT" | grep -qE '^unsupported ec921a02 .*register list' &&
  echo "ok:   a vldmia word is refused by name, not read as VLDR" || { echo "FAIL: a P = 0 load word decoded as VLDR"; fail=1; }
printf '%s\n' "$LAST_OUT" | grep -qE '^unsupported ec821a02 .*register list' &&
  echo "ok:   a vstmia word is refused by name, not read as VSTR" || { echo "FAIL: a P = 0 store word decoded as VSTR"; fail=1; }
printf '%s\n' "$LAST_OUT" | grep -qE '^unsupported ed2d8a04 .*multiple load/store' &&
  echo "ok:   a vpush word is refused by name" || { echo "FAIL: vpush not refused by name"; fail=1; }
printf '%s\n' "$LAST_OUT" | grep -qE '^unsupported ec510b10 .*doubleword' &&
  echo "ok:   a 64-bit core transfer is refused as itself, not as a register list" || { echo "FAIL: vmov r0, r1, d0 was decoded"; fail=1; }
printf '%s\n' "$LAST_OUT" | grep -qE '^unallocated ec000a00 .*no row' &&
  echo "ok:   a word in the register-list space with no A7.6 row is refused as UNDEFINED" || { echo "FAIL: an UNDEFINED word from the A7.6 space was accepted"; fail=1; }
# A8.8.304: bit 7 (E) is a free field - 0 is VCMP, 1 is VCMPE - so a quiet compare with zero is
# a real instruction and must still decode; the row's fixed bit is bit 5.
printf '%s\n' "$LAST_OUT" | grep -qE '^ok +eeb50a40 .*compare +VCMP' &&
  echo "ok:   a compare with zero and E = 0 is VCMP, and decodes" || { echo "FAIL: the quiet compare with zero was refused"; fail=1; }
# A bit the encoding diagram marks (0) is UNPREDICTABLE when set, not UNDEFINED (A5.1.2). The two
# are different categories and the whole point of naming a refusal is which one it is, so each of
# the three instruction pages with a (0) bit is asserted on the word it refuses *and* on the word
# its message must not use. One row per page: A8.8.340 VMOV (immediate) bits[7:5], A8.8.304 VCMP
# against #0.0, A8.8.349 VMRS/VMSR bits[3:0].
for row in eeb00a20 eeb50a60 eef10a11; do
  line=$(printf '%s\n' "$LAST_OUT" | grep -E "^unallocated $row ")
  case "$line" in
    *UNPREDICTABLE*) echo "ok:   $row is refused as UNPREDICTABLE, with A5.1.2 named" ;;
    *) echo "FAIL: $row is refused without naming the category a (0) bit gives"; fail=1 ;;
  esac
  case "$line" in
    *UNDEFINED*) echo "FAIL: $row calls a set (0) bit UNDEFINED - that is a different category"; fail=1 ;;
  esac
done
# Bit 7 of the A7.8 transfer space is not a fixed bit: A8.8.344 makes it N, the last bit of the
# single register number, and only A8.8.349 fixes it. Both directions, or one reading silently
# replaces the other - a global bit-7 check would pass the first word and refuse the second.
printf '%s\n' "$LAST_OUT" | grep -qE '^unallocated eef10a90 .*bit 7 is [(]0[)].*UNPREDICTABLE' &&
  echo "ok:   a system-register transfer with bit 7 set is refused for that bit" || { echo "FAIL: bit 7 set on the VMRS row was accepted"; fail=1; }
printf '%s\n' "$LAST_OUT" | grep -qE '^unsupported ee000a90 .*ARM core and single' &&
  echo "ok:   a core-to-single move with bit 7 set is refused as its own form, not for the bit" || { echo "FAIL: bit 7 was read as fixed on the core-to-single row"; fail=1; }
# Bit 8 in this space is C, not sz: Table A7-22 gives its C = 1 rows to the scalar transfers, and
# A8.8.342 (core -> scalar) and A8.8.343 (scalar -> core) are separate rows. A refusal that names
# one mnemonic for the whole space is a claim about an instruction that does not exist, so both
# rows are asserted, the message must name both sections, and neither may claim VMRS/VMSR or a
# 64-bit form. Both directions: the rows next door still come back as themselves.
printf '%s\n' "$LAST_OUT" | grep -qE '^unsupported ee000b10 .*A8[.]8[.]342.*A8[.]8[.]343' &&
  echo "ok:   a core-to-scalar word is refused as the scalar-transfer row, naming both rows" || { echo "FAIL: the C = 1 space is refused without naming its scalar-transfer rows"; fail=1; }
printf '%s\n' "$LAST_OUT" | grep -qE '^unsupported ee100b10 .*scalar transfer' &&
  echo "ok:   a scalar-to-core word is refused as the same pair of rows" || { echo "FAIL: the from-scalar row was not refused as a scalar transfer"; fail=1; }
for row in ee000b10 ee100b10; do
  line=$(printf '%s\n' "$LAST_OUT" | grep -E "^unsupported $row ")
  case "$line" in
    *VMRS*|*64-bit*) echo "FAIL: $row is refused as a mnemonic Table A7-22 does not give this space"; fail=1 ;;
  esac
done
printf '%s\n' "$LAST_OUT" | grep -qE '^ok +eef10a10 .*core_transfer +VMRS' &&
  echo "ok:   the neighbouring C = 0 row still decodes as VMRS" || { echo "FAIL: the scalar-transfer naming swallowed the system-register row"; fail=1; }

# The differential harness (recomp/diff_test.cpp) against `qemu-arm -cpu arm11mpcore`. Exit 0
# alone proves neither that it compared anything nor that it could report a mismatch.
DIFF="$BUILD/diff_test"
[ -x "$DIFF" ] || { echo "FAIL: build diff_test first"; exit 1; }
expect 0 "the interpreter matches the qemu oracle" "$DIFF"
case "$LAST_OUT" in
  *"DIFFERENTIAL: ok ("*"0 mismatches)"*) echo "ok:   the differential states 0 mismatches" ;;
  *) echo "FAIL: the differential printed no clean verdict"; fail=1 ;;
esac
# A verdict of "0 of 0 compared" is the failure mode this whole loop exists to catch.
n=$(printf '%s\n' "$LAST_OUT" | sed -n 's/^DIFFERENTIAL: ok (\([0-9]*\) compared.*/\1/p')
[ "${n:-0}" -gt 0 ] && echo "ok:   the differential compared $n sequences" ||
  { echo "FAIL: the differential compared ${n:-no} sequences"; fail=1; }
printf '%s\n' "$LAST_OUT" | grep -q "refused by name: block data transfer" &&
  echo "ok:   a form the decoder calls unsupported is refused, not executed" ||
  { echo "FAIL: no refused sequence - the harness may be running regardless"; fail=1; }
# The CPU must stay pinned: an unpinned oracle accepts ARMv7 words the ARM11 traps on.
strings "$DIFF" | grep -q -- "-cpu arm11mpcore" &&
  echo "ok:   the oracle invocation is pinned to -cpu arm11mpcore" ||
  { echo "FAIL: the oracle invocation is not pinned in build/diff_test"; fail=1; }
# Falsification: one bit of one expected value must surface as one mismatch.
expect 1 "a corrupted expectation is reported" "$DIFF" --corrupt
case "$LAST_OUT" in
  *"corrupt: "*"DIFFERENTIAL: FAILED ("*"1 mismatch)"*)
    echo "ok:   one wrong bit becomes one reported mismatch" ;;
  *) echo "FAIL: --corrupt produced no mismatch; the comparison cannot fail"; fail=1 ;;
esac
# This harness proves the harness. Saying otherwise is the one thing the round forbids.
case "$LAST_OUT" in
  *"P1"*|*gate*) echo "FAIL: the differential claims a milestone it does not meet"; fail=1 ;;
esac

# runtime/pica (ROADMAP D13, D16) on command lists we wrote by hand (tests/pica/pica_test.h):
# each tests/pica/t_<name>.cpp is built as $BUILD/pica/t_<name>; it must exit 0 with the last
# line "PASS <name>" and no FAIL. No program at all is a failure too. tests/pica/g_<name>.cpp
# (card 067-a) is the same with a headless GL context, on Mesa's software renderer.
npica=0
for src in tests/pica/t_*.cpp tests/pica/g_*.cpp; do
  [ -e "$src" ] || continue
  tname=$(basename "$src" .cpp); short=${tname#?_}; npica=$((npica + 1))
  set +e
  out=$(LIBGL_ALWAYS_SOFTWARE=1 "$BUILD/pica/$tname" 2>&1); prc=$?
  set -e
  if [ "$prc" -eq 0 ] && [ "$(printf '%s\n' "$out" | tail -n 1)" = "PASS $short" ] &&
     ! printf '%s\n' "$out" | grep -q 'FAIL'; then
    echo "ok:   pica test $short"
  else
    echo "FAIL: pica test $short (exit $prc):"; printf '%s\n' "$out" | tail -5 | sed 's/^/      /'; fail=1
  fi
done
[ "$npica" -gt 0 ] || { echo "FAIL: no pica test ran (tests/pica/t_*.cpp)"; fail=1; }

# pica-replay's image path (card 060-a, ROADMAP D14, D15): the headless GLES context clears a 4x4
# image, its top row in a second colour, on Mesa's software renderer llvmpipe, and the PNG equals
# the committed synthetic golden at tolerance 0 (an exact 8-bit clear colour reads back exactly,
# ledger A107). The compare fails one pixel past its tolerance and passes at it, and the reader
# refuses a PNG it was not made to read. The golden and the test PNGs come from
# tests/pica/make-png.py (Python's zlib), not from the code under test.
PR="$BUILD/pica-replay"
rm -f "$FIX/replay-clear.png"
set +e
LIBGL_ALWAYS_SOFTWARE=1 "$PR" clear "$FIX/replay-clear.png" 4 4 336699FF CC9966FF >"$FIX/replay-clear.txt" 2>&1; prc=$?
"$PR" compare "$FIX/replay-clear.png" tests/pica/golden/clear-4x4.png 0 >"$FIX/replay-golden.txt" 2>&1; pgc=$?
set -e
if [ "$prc" -eq 0 ] && [ "$pgc" -eq 0 ] && grep -q '^pica-replay: GL_RENDERER llvmpipe' "$FIX/replay-clear.txt" &&
   grep -qx 'pica-replay: SAME max difference 0 (tolerance 0)' "$FIX/replay-golden.txt"; then
  echo "ok:   pica-replay clears an image on llvmpipe and it equals the synthetic golden"
else
  echo "FAIL: pica-replay clear (exit $prc) or its compare with the golden (exit $pgc):"
  cat "$FIX/replay-clear.txt" "$FIX/replay-golden.txt" | sed 's/^/      /'; fail=1
fi
genfix "$FIX/replay-off3.png" python3 tests/pica/make-png.py "$FIX/replay-off3.png" 4 4 336699FF CC9966FF --pixel 2 1 366699FF
genfix "$FIX/replay-off2.png" python3 tests/pica/make-png.py "$FIX/replay-off2.png" 4 4 336699FF CC9966FF --pixel 2 1 356699FF
genfix "$FIX/replay-zip.png" python3 tests/pica/make-png.py "$FIX/replay-zip.png" 4 4 336699FF CC9966FF --compressed
set +e
"$PR" compare tests/pica/golden/clear-4x4.png "$FIX/replay-off3.png" 2 >"$FIX/replay-off3.txt" 2>&1; p3=$?
"$PR" compare tests/pica/golden/clear-4x4.png "$FIX/replay-off2.png" 2 >"$FIX/replay-off2.txt" 2>&1; p2=$?
"$PR" compare tests/pica/golden/clear-4x4.png "$FIX/replay-zip.png" 0 >"$FIX/replay-zip.txt" 2>&1; pz=$?
set -e
if [ "$p3" -eq 1 ] && grep -qx 'pica-replay: DIFFER at x=2 y=1 R 51 vs 54 (tolerance 2)' "$FIX/replay-off3.txt" &&
   grep -qx 'pica-replay: DIFFER pixels 1 max difference 3 (tolerance 2)' "$FIX/replay-off3.txt" &&
   [ "$p2" -eq 0 ] && grep -qx 'pica-replay: SAME max difference 2 (tolerance 2)' "$FIX/replay-off2.txt"; then
  echo "ok:   pica-replay compare fails one pixel past the tolerance and passes at it"
else
  echo "FAIL: pica-replay compare (exit $p3 past, $p2 at the tolerance):"
  cat "$FIX/replay-off3.txt" "$FIX/replay-off2.txt" | sed 's/^/      /'; fail=1
fi
if [ "$pz" -eq 2 ] && grep -qx "pica-replay: FAIL $FIX/replay-zip.png: a compressed deflate block: only stored blocks are read" "$FIX/replay-zip.txt"; then
  echo "ok:   pica-replay refuses a PNG with compressed data by name"
else
  echo "FAIL: pica-replay read a compressed PNG (exit $pz):"; sed 's/^/      /' "$FIX/replay-zip.txt"; fail=1
fi

# pica-replay replay (card 060-b, ROADMAP D13, D16) on synthetic recordings that
# tests/pica/make-capture.py writes, which also prints what the replay must print: the memory
# line from its own image of VRAM and the linear heap, and the last line. Each recording's last
# line is pinned here as well, with its exit: END 0, STOP 3, a malformed recording 2 (a named
# FAIL, never a crash).
nrep=0; brep=""
for case in "end|0|pica: END after 4 frames" \
            "draw|3|pica: STOP COLOR_OPERATION (0x100) frame 2" \
            "transfer|3|pica: STOP GX DisplayTransfer 64x16 to 64x16 flags 0x00001001 frame 1" \
            "fbinfo|3|pica: STOP FBINFO top format 0x00000122 frame 1" \
            "outside|3|pica: STOP MEMORY 0x08000000+0x8 outside VRAM and the linear heap frame 1" \
            "after-invalidate|3|pica: STOP FRAMEBUFFER_INVALIDATE (0x110) after draws that follow a FLUSH frame 2" \
            "after-read|3|pica: STOP GX DisplayTransfer read of 0x18100000+0x4B000 in render targets drawn into after a FLUSH frame 3" \
            "bad-header|2|pica-replay: FAIL capture.bin: the header is not \"PICACAP\", version 1, first frame at 16" \
            "bad-offset|2|pica-replay: FAIL frame 3: index offset 0x434, the frame before ends at 0x430" \
            "bad-type|2|pica-replay: FAIL frame 2 record 0: unknown type 9" \
            "cut|2|pica-replay: FAIL frame 1 record 0: size 140" \
            "bad-list|2|pica-replay: FAIL frame 2 record 4: LIST 0x14000208+0x20, but GX ProcessCommandList names LIST 0x14000200+0x20" \
            "missing|2|pica-replay: FAIL frame 2 record 2: GX FlushCacheRegions is not followed by the records it causes"; do
  kind=${case%%|*}; rest=${case#*|}; want=${rest%%|*}; last=${rest#*|}
  rm -rf "$FIX/rec-$kind"
  genfix "$FIX/rec-$kind" python3 tests/pica/make-capture.py "$FIX/rec-$kind" "$kind" >"$FIX/rec-$kind.want"
  set +e
  "$PR" replay "$FIX/rec-$kind" >"$FIX/rec-$kind.got" 2>&1; rc=$?
  set -e
  if [ "$rc" -eq "$want" ] && cmp -s "$FIX/rec-$kind.want" "$FIX/rec-$kind.got" &&
     [ "$(tail -n 1 "$FIX/rec-$kind.got")" = "$last" ]; then
    nrep=$((nrep + 1))
  else
    brep="$brep $kind"; echo "      $kind: exit $rc, want $want:"; sed 's/^/        /' "$FIX/rec-$kind.got"
  fi
done
if [ "$nrep" -eq 13 ]; then
  echo "ok:   pica-replay replays 13 synthetic recordings: END, six named STOPs, six named FAILs"
else
  echo "FAIL: pica-replay replay:$brep"; fail=1
fi
# Round 090 (ROADMAP item 69, review 179 m13): a GL failure in a draw's bind() is a whole FAIL
# line naming the call and GL's error (exit 2), not "STOP FRAMEBUFFER_FLUSH (0x111)". The failure
# comes from tests/pica/glfail-shim.c, an LD_PRELOAD that leaves GL_INVALID_ENUM pending after
# the first glBindFramebuffer, so the code under test has no hook. And a line longer than the old
# 200 bytes is not cut: a capture directory whose path is 600 bytes long.
SHIMDIR=$(mktemp -d /tmp/glfail.XXXXXX)  # LD_PRELOAD cannot take a path with a space
if cc -shared -fPIC -o "$SHIMDIR/glfail-shim.so" tests/pica/glfail-shim.c -ldl; then
  rm -rf "$FIX/rec-glfail"
  genfix "$FIX/rec-glfail" python3 tests/pica/make-capture.py "$FIX/rec-glfail" triangle >/dev/null
  set +e
  GLFAIL_NTH=1 LD_PRELOAD="$SHIMDIR/glfail-shim.so" "$PR" replay "$FIX/rec-glfail" >"$FIX/rec-glfail.got" 2>&1; grc=$?
  set -e
  longdir="$SHIMDIR"; seg=$(printf 'd%.0s' $(seq 1 100))
  for i in 1 2 3 4 5 6; do longdir="$longdir/$seg"; done
  set +e
  "$PR" replay "$longdir" >"$FIX/rec-long.got" 2>&1; lrc=$?
  set -e
  if [ "$grc" -eq 2 ] && [ "$(tail -n 1 "$FIX/rec-glfail.got")" = "pica-replay: FAIL GL: bind 0x0500 frame 2: loading or binding the buffers failed in GL" ] &&
     [ "$lrc" -eq 2 ] && [ "$(tail -n 1 "$FIX/rec-long.got")" = "pica-replay: FAIL $longdir: cannot open capture.bin and index.bin" ]; then
    echo "ok:   pica-replay prints a GL failure in bind() as a whole FAIL GL line, and a 600-byte line uncut"
  else
    echo "FAIL: pica-replay GL failure line (exit $grc) or long line (exit $lrc):"
    tail -n 2 "$FIX/rec-glfail.got" "$FIX/rec-long.got" | sed 's/^/      /'; fail=1
  fi
else
  echo "FAIL: cannot build tests/pica/glfail-shim.c"; fail=1
fi
rm -rf "$SHIMDIR"
# The screens (card 067-b): the game's three kinds of DisplayTransfer from tiled buffers we
# filled, and the two screens' images at the end of frame 1 equal, at tolerance 0, the ones
# tests/pica/make-capture.py computes on its own (D14: a synthetic golden, written at test time).
rm -rf "$FIX/rec-screens"
genfix "$FIX/rec-screens" python3 tests/pica/make-capture.py "$FIX/rec-screens" screens >"$FIX/rec-screens.want"
set +e
"$PR" replay "$FIX/rec-screens" 1 "$FIX/rec-screens/top.png" "$FIX/rec-screens/bottom.png" \
  >"$FIX/rec-screens.got" 2>&1; rc=$?
"$PR" compare "$FIX/rec-screens/top.png" "$FIX/rec-screens/want-top.png" 0 >"$FIX/rec-top.txt" 2>&1; ct=$?
"$PR" compare "$FIX/rec-screens/bottom.png" "$FIX/rec-screens/want-bottom.png" 0 >"$FIX/rec-bottom.txt" 2>&1; cb=$?
set -e
if [ "$rc" -eq 0 ] && cmp -s "$FIX/rec-screens.want" "$FIX/rec-screens.got" && [ "$ct" -eq 0 ] &&
   [ "$cb" -eq 0 ] && [ "$(tail -n 1 "$FIX/rec-screens.got")" = "pica: END after 4 frames" ]; then
  echo "ok:   pica-replay transfers and presents both screens of a synthetic recording exactly"
else
  echo "FAIL: pica-replay screens (exit $rc, compares $ct $cb):"
  cat "$FIX/rec-screens.got" "$FIX/rec-top.txt" "$FIX/rec-bottom.txt" | sed 's/^/      /'; fail=1
fi
# The triangles (card 072-b, D14): two draws into the bottom screen's buffer, one in its vertices'
# colours and one in a combiner constant, transferred and presented; the bottom screen at the end
# of frame 3 equals, within 2 per channel, the one tests/pica/make-capture.py computes on its own
# (pixel centres inside or outside, colours interpolated; llvmpipe measured 0), the top screen
# (nothing drawn) exactly. The memory line is not compared: it holds GL's interpolated bytes.
rm -rf "$FIX/rec-triangle"
genfix "$FIX/rec-triangle" python3 tests/pica/make-capture.py "$FIX/rec-triangle" triangle >"$FIX/rec-triangle.want"
set +e
"$PR" replay "$FIX/rec-triangle" 3 "$FIX/rec-triangle/top.png" "$FIX/rec-triangle/bottom.png" \
  >"$FIX/rec-triangle.got" 2>&1; rc=$?
"$PR" compare "$FIX/rec-triangle/bottom.png" "$FIX/rec-triangle/want-bottom.png" 2 >"$FIX/rec-tri-b.txt" 2>&1; cb=$?
"$PR" compare "$FIX/rec-triangle/top.png" "$FIX/rec-triangle/want-top.png" 0 >"$FIX/rec-tri-t.txt" 2>&1; ct=$?
set -e
if [ "$rc" -eq 0 ] && grep -v '^pica-replay: memory ' "$FIX/rec-triangle.got" | cmp -s "$FIX/rec-triangle.want" - &&
   [ "$cb" -eq 0 ] && [ "$ct" -eq 0 ] && [ "$(tail -n 1 "$FIX/rec-triangle.got")" = "pica: END after 4 frames" ]; then
  echo "ok:   pica-replay draws a vertex-colour and a constant-colour triangle like the synthetic golden"
else
  echo "FAIL: pica-replay triangle (exit $rc, compares $cb $ct):"
  cat "$FIX/rec-triangle.got" "$FIX/rec-tri-b.txt" "$FIX/rec-tri-t.txt" | sed 's/^/      /'; fail=1
fi
# The textured quads (card 074-b, D14): six texture formats in VRAM and the linear heap through
# units 0 and 2, three wraps and a mipmap level, then a texture overwritten by a MEMORY record and
# one by a DisplayTransfer and both drawn again (the texture cache dropping them, A153); the bottom
# screen at the end of frame 3 equals, within 1 per channel, the one tests/pica/make-capture.py
# computes with its own decoders (nearest filters at texel centres; llvmpipe measured 0).
rm -rf "$FIX/rec-textured"
genfix "$FIX/rec-textured" python3 tests/pica/make-capture.py "$FIX/rec-textured" textured >"$FIX/rec-textured.want"
set +e
"$PR" replay "$FIX/rec-textured" 3 "$FIX/rec-textured/top.png" "$FIX/rec-textured/bottom.png" \
  >"$FIX/rec-textured.got" 2>&1; rc=$?
"$PR" compare "$FIX/rec-textured/bottom.png" "$FIX/rec-textured/want-bottom.png" 1 >"$FIX/rec-tex-b.txt" 2>&1; cb=$?
set -e
if [ "$rc" -eq 0 ] && grep -v '^pica-replay: memory ' "$FIX/rec-textured.got" | cmp -s "$FIX/rec-textured.want" - &&
   [ "$cb" -eq 0 ] && [ "$(tail -n 1 "$FIX/rec-textured.got")" = "pica: END after 4 frames" ]; then
  echo "ok:   pica-replay draws textured quads like the synthetic golden, also after their memory changes"
else
  echo "FAIL: pica-replay textured (exit $rc, compare $cb):"
  cat "$FIX/rec-textured.got" "$FIX/rec-tex-b.txt" | sed 's/^/      /'; fail=1
fi
# The fragment operations (card 075, D14): seven overlapping triangles with the depth test and
# write, four kinds of blend with BLEND_COLOR, the alpha test keeping one triangle and discarding
# another (whose depth would hide a later one), and the colour write mask; the bottom screen at
# the end of frame 3 equals, within 2 per channel, the one tests/pica/make-capture.py computes on
# its own (llvmpipe measured 0).
rm -rf "$FIX/rec-fragment"
genfix "$FIX/rec-fragment" python3 tests/pica/make-capture.py "$FIX/rec-fragment" fragment >"$FIX/rec-fragment.want"
# On llvmpipe, like the hosted runner (round 092, ROADMAP item 73): on this host's radeonsi the golden
# lost one 4x4 block of triangle 2 in 4 of 504 runs under load (16 busy loops, 8 parallel lanes; 0 of
# 504 on llvmpipe, review 173's failure had the same block missing): a depth-tested draw on the GPU
# driver, not our inputs, which are deterministic.
set +e
LIBGL_ALWAYS_SOFTWARE=1 "$PR" replay "$FIX/rec-fragment" 3 "$FIX/rec-fragment/top.png" "$FIX/rec-fragment/bottom.png" \
  >"$FIX/rec-fragment.got" 2>&1; rc=$?
"$PR" compare "$FIX/rec-fragment/bottom.png" "$FIX/rec-fragment/want-bottom.png" 2 >"$FIX/rec-frag-b.txt" 2>&1; cb=$?
set -e
if [ "$rc" -eq 0 ] && grep -v '^pica-replay: memory ' "$FIX/rec-fragment.got" | cmp -s "$FIX/rec-fragment.want" - &&
   [ "$cb" -eq 0 ] && [ "$(tail -n 1 "$FIX/rec-fragment.got")" = "pica: END after 4 frames" ]; then
  echo "ok:   pica-replay draws blended, alpha-tested and depth-tested triangles like the synthetic golden"
else
  echo "FAIL: pica-replay fragment (exit $rc, compare $cb):"
  cat "$FIX/rec-fragment.got" "$FIX/rec-frag-b.txt" | sed 's/^/      /'; fail=1
fi
# The fog (card 076, D14): two quads in a combiner constant through fog mode 5, one with Z flip,
# their depth running 0 to 1 across the buffer, with a fog table of our own sent through
# FOG_LUT_INDEX and two of the DATA ids; the bottom screen at the end of frame 3 equals, within 2
# per channel, the one tests/pica/make-capture.py computes on its own (the table read at each
# pixel centre's depth, ledger A158, A159; llvmpipe measured 1), the top screen exactly.
rm -rf "$FIX/rec-fog"
genfix "$FIX/rec-fog" python3 tests/pica/make-capture.py "$FIX/rec-fog" fog >"$FIX/rec-fog.want"
set +e
"$PR" replay "$FIX/rec-fog" 3 "$FIX/rec-fog/top.png" "$FIX/rec-fog/bottom.png" \
  >"$FIX/rec-fog.got" 2>&1; rc=$?
"$PR" compare "$FIX/rec-fog/bottom.png" "$FIX/rec-fog/want-bottom.png" 2 >"$FIX/rec-fog-b.txt" 2>&1; cb=$?
"$PR" compare "$FIX/rec-fog/top.png" "$FIX/rec-fog/want-top.png" 0 >"$FIX/rec-fog-t.txt" 2>&1; ct=$?
set -e
if [ "$rc" -eq 0 ] && grep -v '^pica-replay: memory ' "$FIX/rec-fog.got" | cmp -s "$FIX/rec-fog.want" - &&
   [ "$cb" -eq 0 ] && [ "$ct" -eq 0 ] && [ "$(tail -n 1 "$FIX/rec-fog.got")" = "pica: END after 4 frames" ]; then
  echo "ok:   pica-replay draws two depth-graded quads through a fog table like the synthetic golden"
else
  echo "FAIL: pica-replay fog (exit $rc, compares $cb $ct):"
  cat "$FIX/rec-fog.got" "$FIX/rec-fog-b.txt" "$FIX/rec-fog-t.txt" | sed 's/^/      /'; fail=1
fi
# The orientation (card 077, A162-A164): an "L" and a 16x16 texture whose texels all differ, drawn
# into the bottom screen's buffer, transferred and presented. The bottom screen at the end of
# frame 3 equals, exactly, the image tests/pica/make-capture.py paints in the screen's own axes
# (the L upright, the texture upright and unmirrored, memory row 0 at the top), and the memory
# line equals the one its own rasterizer gives (window row y in memory row 319 - y): a mirror,
# turn or transposition anywhere from the vertices to the PNG changes one or the other.
rm -rf "$FIX/rec-orient"
genfix "$FIX/rec-orient" python3 tests/pica/make-capture.py "$FIX/rec-orient" orient >"$FIX/rec-orient.want"
set +e
"$PR" replay "$FIX/rec-orient" 3 "$FIX/rec-orient/top.png" "$FIX/rec-orient/bottom.png" \
  >"$FIX/rec-orient.got" 2>&1; rc=$?
"$PR" compare "$FIX/rec-orient/bottom.png" "$FIX/rec-orient/want-bottom.png" 0 >"$FIX/rec-ori-b.txt" 2>&1; cb=$?
"$PR" compare "$FIX/rec-orient/top.png" "$FIX/rec-orient/want-top.png" 0 >"$FIX/rec-ori-t.txt" 2>&1; ct=$?
set -e
if [ "$rc" -eq 0 ] && cmp -s "$FIX/rec-orient.want" "$FIX/rec-orient.got" && [ "$cb" -eq 0 ] &&
   [ "$ct" -eq 0 ] && [ "$(tail -n 1 "$FIX/rec-orient.got")" = "pica: END after 4 frames" ]; then
  echo "ok:   pica-replay shows an L and a texture upright and unmirrored on the bottom screen"
else
  echo "FAIL: pica-replay orient (exit $rc, compares $cb $ct):"
  cat "$FIX/rec-orient.got" "$FIX/rec-ori-b.txt" "$FIX/rec-ori-t.txt" | sed 's/^/      /'; fail=1
fi
if python3 tests/capture-check.py "$FIX/rec-end" | grep -qx 'CAPTURE CHECK: PASS 4 frames, 19 records'; then
  echo "ok:   the synthetic recording passes the capture's first reader"
else
  echo "FAIL: tests/capture-check.py refuses tests/pica/make-capture.py's recording"; fail=1
fi

# --- round 065 host checks (review 136) ---------------------------------------------------------
# (1) Review 126: runtime/pica/pica_names.inc is exactly what the generator makes from the saved
# page (a hand edit of one of the ~740 ids no test pins would otherwise pass). The control: the
# same table with one name changed must differ, so that the comparison can fail.
if python3 tools/gen-pica-names.py | cmp -s - runtime/pica/pica_names.inc; then
  echo "ok:   pica_names.inc equals tools/gen-pica-names.py's output"
else
  echo "FAIL: runtime/pica/pica_names.inc differs from python3 tools/gen-pica-names.py (hand edit, or a page change)"; fail=1
fi
if python3 tools/gen-pica-names.py | sed 's/"TEXUNIT0_ADDR2"/"TEXUNIT0_ADDR9"/' 2>/dev/null | cmp -s - runtime/pica/pica_names.inc; then
  echo "FAIL: the names-table comparison cannot fail (a renamed id compares equal)"; fail=1
else
  echo "ok:   the names-table comparison fails on a renamed id"
fi
# (2) Review 128, M8 and M9: the PNG reader refuses a wrong chunk CRC (each critical chunk) and a
# wrong Adler-32, by name. The damaged files come from tests/pica/corrupt-png.py.
genfix "$FIX/png-base.png" python3 tests/pica/make-png.py "$FIX/png-base.png" 4 4 336699FF CC9966FF
nbad=0; bbad=""
for kind in crc-ihdr crc-idat crc-iend adler; do
  python3 tests/pica/corrupt-png.py "$FIX/png-base.png" "$FIX/png-$kind.png" "$kind"
  case $kind in adler) wantmsg='the Adler-32 checksum is missing or does not match' ;; *) wantmsg="a chunk's CRC does not match" ;; esac
  set +e
  "$PR" compare tests/pica/golden/clear-4x4.png "$FIX/png-$kind.png" 0 >"$FIX/png-$kind.txt" 2>&1; pk=$?
  set -e
  if [ "$pk" -eq 2 ] && grep -qx "pica-replay: FAIL $FIX/png-$kind.png: $wantmsg" "$FIX/png-$kind.txt"; then
    nbad=$((nbad + 1))
  else
    bbad="$bbad $kind"
  fi
done
if [ "$nbad" -eq 4 ]; then
  echo "ok:   pica-replay refuses a wrong chunk CRC (three chunks) and a wrong Adler-32 by name"
else
  echo "FAIL: pica-replay read a PNG with a damaged checksum:$bbad"; fail=1
fi
# (3) Review 128, M2: a MEMORY record that starts before, crosses or lies past the end of VRAM or
# of the linear heap is a named STOP (a weakened bound would overflow the replay's image).
# tests/pica/make-capture-edge.py writes it and prints what the replay must print.
nedge=0; bedge=""
for kind in vram-over vram-past vram-below linear-over linear-past linear-below; do
  rm -rf "$FIX/edge-$kind"
  genfix "$FIX/edge-$kind" python3 tests/pica/make-capture-edge.py "$FIX/edge-$kind" "$kind" >"$FIX/edge-$kind.want"
  set +e
  "$PR" replay "$FIX/edge-$kind" >"$FIX/edge-$kind.got" 2>&1; er=$?
  set -e
  if [ "$er" -eq 3 ] && cmp -s "$FIX/edge-$kind.want" "$FIX/edge-$kind.got" &&
     tail -n 1 "$FIX/edge-$kind.got" | grep -q '^pica: STOP MEMORY 0x[0-9A-F]*+0x[0-9A-F]* outside VRAM and the linear heap frame 1$'; then
    nedge=$((nedge + 1))
  else
    bedge="$bedge $kind"
  fi
done
if [ "$nedge" -eq 6 ]; then
  echo "ok:   pica-replay stops on records that cross or lie past the ends of VRAM and the linear heap"
else
  echo "FAIL: pica-replay on edge recordings:$bedge"; fail=1
fi
# (4) The FAIL branches of this file print with `tail -n 2 a b`: the old form `tail -2 a b` is
# refused by this host's tail, and then `set -e` ended the suite at the first FAIL it reported.
if grep -nE 'tail -[0-9]+ +"[^"]*" +"' tests/run.sh >/dev/null; then
  echo "FAIL: tests/run.sh has a multi-file 'tail -N a b' (use tail -n N)"; fail=1
else
  echo "ok:   no FAIL branch of tests/run.sh uses a multi-file 'tail -N'"
fi
# (5) Review 121: runtime/pica's tests also run built with AddressSanitizer and UBSan, so that a
# read one word past a list (which a plain build only notices at a page boundary) is a failure.
# A host whose compiler has no sanitizer runtime says so; it does not pass silently.
if echo 'int main() { return 0; }' | c++ -x c++ -fsanitize=address,undefined - -o "$FIX/asan-probe" >/dev/null 2>&1; then
  mkdir -p "$FIX/asan"; nsan=0; bsan=""
  for src in tests/pica/t_*.cpp; do
    tname=$(basename "$src" .cpp); rm -f "$FIX/asan/$tname"
    set +e
    c++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-exceptions -fno-rtti \
      -I runtime/pica -I tests/pica runtime/pica/*.cpp "$src" -o "$FIX/asan/$tname" >"$FIX/asan/$tname.txt" 2>&1
    [ -x "$FIX/asan/$tname" ] && "$FIX/asan/$tname" >>"$FIX/asan/$tname.txt" 2>&1; sc=$?
    set -e
    if [ "$sc" -eq 0 ] && [ "$(tail -n 1 "$FIX/asan/$tname.txt")" = "PASS ${tname#t_}" ]; then
      nsan=$((nsan + 1))
    else
      bsan="$bsan $tname"; sed 's/^/      /' "$FIX/asan/$tname.txt" | tail -n 8
    fi
  done
  if [ -z "$bsan" ] && [ "$nsan" -gt 0 ]; then
    echo "ok:   the $nsan pica tests pass built with AddressSanitizer and UBSan"
  else
    echo "FAIL: pica tests under the sanitizers:$bsan"; fail=1
  fi
else
  echo "skip  pica sanitizer run: this compiler has no -fsanitize=address,undefined runtime"
fi
# --- end of round 065 host checks ---------------------------------------------------------------

# The payload gate: if .code is not ARM code the recompiler has nothing to
# recompile, and prose alone does not notice when that changes. Both directions
# are checked - a gate that can only fail proves nothing about a real dump, and
# one that can only pass is decoration.
expect 0 "payload accepts an ARM-like .code"      "$ROMTOOL" payload "$FIX/good.cci"
case "$LAST_OUT" in
  *"VERDICT"*"looks like an ARM program image"*) echo "ok:   payload states a usable verdict" ;;
  *) echo "FAIL: payload printed no usable verdict"; fail=1 ;;
esac
expect 1 "payload rejects a non-code .code"       "$ROMTOOL" payload "$FIX/bad-payload.cci"
expect 0 "payload --scan runs"                    "$ROMTOOL" payload "$FIX/good.cci" --scan
case "$LAST_OUT" in
  *"code-like layout present"*) echo "ok:   sweep locates ARM-like code" ;;
  *) echo "FAIL: sweep found no code in a fixture that is code"; fail=1 ;;
esac

# RomFS FST: the walk is the product here, so it is checked against the three
# acceptance tests ROADMAP queue item 2 names, plus both failure modes - a
# dangling data extent and a sibling cycle - which a heuristic scan cannot see.
expect 0 "tree walks the FST"                    "$ROMTOOL" tree "$FIX/good.cci"
case "$LAST_OUT" in
  *"all reachable"*"no cycles"*"all inside"*)
    echo "ok:   tree satisfies the FST acceptance tests" ;;
  *) echo "FAIL: tree did not report the FST acceptance tests"; fail=1 ;;
esac
case "$LAST_OUT" in
  *"/sound/Queen.bcsar"*"sound/stream.bcstm"*) echo "ok:   tree recovers real paths" ;;
  *) echo "FAIL: tree did not recover the fixture's paths"; fail=1 ;;
esac
expect 1 "tree rejects a file outside the data region" "$ROMTOOL" tree "$FIX/bad-romfs-extent.cci"
expect 1 "tree rejects a sibling cycle"          "$ROMTOOL" tree "$FIX/bad-romfs-cycle.cci"
expect 0 "get extracts one RomFS file"           "$ROMTOOL" get "$FIX/good.cci" "sound/Queen.bcsar" --out "$FIX/queen.bcsar"
if python3 - "$FIX/queen.bcsar" <<'PYEOF'
import sys
d = open(sys.argv[1], 'rb').read()
assert d[:5] == b'BCSAR', d[:8]
assert d[5:8] == b'\xcc' * 3, "expected the fixture's filler after the magic"
PYEOF
then echo "ok:   get returns the right bytes"; else echo "FAIL: get returned the wrong bytes"; fail=1; fi
# romfs-range: the guest's --romfs argument. Graded against what make_fixture.py wrote, not a
# second parse: the range must begin with the level-3 header length 0x28 and end with the last
# bytes of the last file (stream.bcstm's filler), and be the only line printed.
expect 0 "romfs-range names the level-3 image"   "$ROMTOOL" romfs-range "$FIX/good.cci"
if python3 - "$LAST_OUT" "$FIX/good.cci" <<'PYEOF'
import sys
line, cci = sys.argv[1], sys.argv[2]
path, off, size = line.rsplit(':', 2)
assert path == cci and off.startswith('0x') and size.startswith('0x'), line
off, size = int(off, 16), int(size, 16)
d = open(cci, 'rb').read()
assert d[off:off + 4] == b'\x28\0\0\0', d[off:off + 4]
assert d[off + size - 27:off + size] == b'\xdd' * 27, "range does not end at the last file"
PYEOF
then echo "ok:   romfs-range starts at the level-3 header and ends at the last file"
else echo "FAIL: romfs-range printed a wrong range: $LAST_OUT"; fail=1; fi
expect 1 "romfs-range refuses a broken hash chain" "$ROMTOOL" romfs-range "$FIX/bad-merkle.cci"

if [ -s "$FIX/out1/romfs-names.txt" ] && grep -qx "actor/dk_board.zar" "$FIX/out1/romfs-names.txt"; then
  echo "ok:   extract writes the RomFS path inventory"
else
  echo "FAIL: romfs path inventory missing a known nested file"; fail=1
fi

# CI wiring: the workflow must call the one preflight script and may only name
# scripts that exist. An earlier ci.yml named romtool/tests/run.sh and
# tests/isa/run.sh behind `if [ -f ... ]` guards; neither ever existed, so the
# job passed while testing nothing.
if python3 -c '
import pathlib, re
raw = pathlib.Path(".github/workflows/ci.yml").read_text(encoding="utf-8")
wf = "\n".join(l.split("#", 1)[0] for l in raw.splitlines())  # live YAML only
named = set(re.findall(r"[A-Za-z0-9_./-]*(?:tools|tests|romtool)/[A-Za-z0-9_./-]+\.(?:sh|py)", wf))
missing = sorted(p for p in named if not pathlib.Path(p).exists())
assert not missing, f"ci.yml names scripts that do not exist: {missing}"
assert "tools/preflight.sh" in named, "ci.yml does not call tools/preflight.sh"
assert "if [ -f" not in wf, "ci.yml still guards steps with `if [ -f`, which hides a missing script"
print(f"{len(named)} script(s) named, all present")
'; then
  echo "ok:   CI calls preflight and names only existing scripts"
else
  echo "FAIL: CI wiring (.github/workflows/ci.yml)"; fail=1
fi

if grep -q "tests/run.sh" tools/preflight.sh &&
   grep -q "guard-repo.sh" tools/preflight.sh &&
   grep -q "rea-vibe-config.py --check" tools/preflight.sh &&
   grep -q "cmake --build" tools/preflight.sh; then
  echo "ok:   preflight runs build plus all three gates"
else
  echo "FAIL: tools/preflight.sh lost one of the gates"; fail=1
fi

# # Assumption ledger: structural check so it cannot rot into decoration.
if python3 -c '
import re, sys
txt = open("docs/assumptions.md", encoding="utf-8").read()
rows = [l for l in txt.splitlines() if re.match(r"^\|\s*A\d+\s*\|", l)]
assert rows, "no A-rows"
allowed = {"verified", "open", "invalidated", "projection"}
bad = []
for r in rows:
    cells = [c.strip() for c in r.strip().strip("|").split("|")]
    if len(cells) != 6 or not all(cells):
        bad.append((cells[0] if cells else "?", "column count/empties"))
        continue
    status = re.sub(r"[*_`]", "", cells[2]).split()[0].lower()
    if status not in allowed:
        bad.append((cells[0], "status " + status))
assert not bad, bad
assert any("invalidated" in r for r in rows), "no invalidated row recorded"
print(f"ledger: {len(rows)} rows ok")
'; then
  echo "ok:   assumption ledger is well-formed"
else
  echo "FAIL: docs/assumptions.md malformed"; fail=1
fi

if grep -q "keep / kill / needs-more" docs/spikes/README.md; then
  echo "ok:   spike rules present"
else
  echo "FAIL: docs/spikes/README.md missing verdict rule"; fail=1
fi

# Review process: the artifact template must keep its required fields, and the
# reviewer profile must keep the falsification contract.
if python3 -c '
txt = open("docs/reviews/README.md", encoding="utf-8").read()
need = ["Round:", "Claims under review", "## Verified", "## Not verified",
        "## Verdict", "## Plan impact", "accept-with-fixes"]
missing = [n for n in need if n not in txt]
assert not missing, missing
'; then
  echo "ok:   review artifact template complete"
else
  echo "FAIL: docs/reviews/README.md lost required fields"; fail=1
fi

if python3 -c '
import tomllib
d = tomllib.load(open(".vibe/agents/perf-verifier.toml", "rb"))
assert d["agent_type"] == "subagent"
ins = d["instructions"]
assert "FALSIFICATION" in ins and "accept-with-fixes" in ins
'; then
  echo "ok:   perf-verifier carries the falsification contract"
else
  echo "FAIL: perf-verifier.toml missing the review contract"; fail=1
fi

# Milestone retro gate: every phase ROADMAP.md marks done must have a retro,
# the retro must keep its four headings and stay within 20 lines, and the
# always-injected learnings file must stay within 10 rules. The caps only hold
# because they fail here.
if python3 -c '
import glob, re, sys
rows, closed = [], []
for line in open("ROADMAP.md", encoding="utf-8").read().splitlines():
    if not line.startswith("| **P"):
        continue
    cells = [c.strip() for c in line.strip().strip("|").split("|")]
    pid = cells[0].replace("*", "").split()[0]
    rows.append(pid)
    if "done" in cells[-1].replace("*", "").lower():
        closed.append(pid)
assert rows, "no phase rows parsed from ROADMAP.md - parser out of date"
missing = [p for p in closed if not glob.glob(f"docs/retros/{p}-*.md")]
assert not missing, f"closed phases without a retro: {missing}"
heads = ["## What cost the most time",
         "## What a future implementer would get wrong",
         "## Rule change", "## Skip next time"]
for f in sorted(glob.glob("docs/retros/P*-*.md")):
    txt = open(f, encoding="utf-8").read()
    n = len(txt.splitlines())
    assert n <= 20, f"{f}: {n} lines, cap is 20"
    assert not [h for h in heads if h not in txt], f"{f}: lost headings"
print(f"{len(closed)} closed phase(s), {len(rows)} tracked")
'; then
  echo "ok:   closed phases carry a retro within the line cap"
else
  echo "FAIL: retro gate (docs/retros/README.md)"; fail=1
fi

# ROADMAP.md is the state file, not the history (ROADMAP D19). It had grown to 1094 lines,
# most of them closed queue items and review findings that every session then read. Closed
# items are in git log, non-blockers in docs/findings.md. The cap only holds because it
# fails here.
roadmap_lines=$(wc -l <ROADMAP.md)
if [ "$roadmap_lines" -le 320 ] && [ -f docs/findings.md ]; then
  echo "ok:   ROADMAP.md is a state file within its line cap"
else
  echo "FAIL: ROADMAP.md has $roadmap_lines lines (cap 320) or docs/findings.md is missing - history goes to docs/roadmap-archive.md, findings to docs/findings.md"; fail=1
fi

if python3 -c '
lines = [l for l in open("docs/learnings.md", encoding="utf-8").read().splitlines()
         if l.startswith("- ")]
assert 0 < len(lines) <= 10, f"{len(lines)} rules, cap is 10"
for l in lines:
    assert len(l) <= 160, f"rule too long ({len(l)} chars): {l[:40]}..."
print(f"{len(lines)} rules")
'; then
  echo "ok:   learnings capped at 10 one-line rules"
else
  echo "FAIL: docs/learnings.md over the cap - merge or delete a rule"; fail=1
fi

# Session-handover hook: must emit one parseable JSON object (anything else is
# a hook "failure" that silently drops the context).
if python3 tools/session-context.py | python3 -c '
import json, sys
d = json.load(sys.stdin)
ctx = d["hook_specific_output"]["additional_context"]
assert "Derived repository state" in ctx and len(ctx) > 100
'; then
  echo "ok:   session-context hook emits valid JSON"
else
  echo "FAIL: session-context hook output is not a usable payload"; fail=1
fi

# The learnings only help if a new session receives them without being told.
if python3 tools/session-context.py | python3 -c '
import json, sys
ctx = json.load(sys.stdin)["hook_specific_output"]["additional_context"]
head = "learnings (docs/learnings.md,"
assert head in ctx, ctx
body = ctx.split(head, 1)[1].splitlines()[1:]
rules = [l for l in body if l.startswith("- ")]
assert len(rules) >= 5, f"only {len(rules)} rules reached the session"
assert not [l for l in rules if l.startswith("- - ")], "bullets are double-prefixed"
'; then
  echo "ok:   session-context injects the learnings"
else
  echo "FAIL: session-context does not inject docs/learnings.md"; fail=1
fi

# The queue head a session is handed must be the first item still open. It used
# to be the literal item 1, which stayed "next" long after it was closed. Checked
# against ROADMAP.md itself: the reported item is not marked done, and every
# top-level item before it is.
if python3 tools/session-context.py | python3 -c '
import json, re, sys
ctx = json.load(sys.stdin)["hook_specific_output"]["additional_context"]
queue = open("ROADMAP.md", encoding="utf-8").read().split("## Immediate queue", 1)[1].split("\n## ", 1)[0]
items = [(int(m.group(1)), bool(re.search(r"\*\* \*Done", m.group(2))))
         for m in (re.match(r"(\d+)\. (.*)", l) for l in queue.splitlines()) if m]
assert items, "ROADMAP.md has no numbered queue items"
still_open = [n for n, done in items if not done]
head = re.search(r"^- queue item (\d+): (.*)$", ctx, re.M)
if still_open:
    assert head, "no queue head injected although items are open"
    assert int(head.group(1)) == still_open[0], f"hook names item {head.group(1)}, first open is {still_open[0]}"
    assert "*Done" not in head.group(2), "the injected queue head is a done item"
else:
    assert not head and "every item is marked done" in ctx, "drained queue not reported as drained"
'; then
  echo "ok:   session-context names the first open queue item"
else
  echo "FAIL: session-context hands a session a queue item that is already done"; fail=1
fi

if python3 -c '
import tomllib
h = tomllib.load(open(".vibe/hooks.toml", "rb"))["hooks"]
assert any(x["type"] == "session_start" for x in h)
'; then
  echo "ok:   .vibe/hooks.toml declares a session_start hook"
else
  echo "FAIL: .vibe/hooks.toml missing or unparseable"; fail=1
fi

# --- round 092 (ROADMAP item 73): the device path's host tests, no device and no NDK ------------
# The app's extras checks (cut out of app/jni/app.cpp) and app/push-game.sh against a fake adb.
if sh tests/app/check-extras.sh "$FIX/app-extras" 2>&1 | tee "$FIX/app-extras.txt" | grep -qx 'EXTRAS CHECK: PASS 30 cases'; then
  echo "ok:   the app's extras checks refuse each bad name and accept the good ones (30 cases, input script included)"
else
  echo "FAIL: the app's extras checks:"; sed 's/^/      /' "$FIX/app-extras.txt"; fail=1
fi
if sh tests/app/check-push-game.sh "$FIX/app-push" 2>&1 | tee "$FIX/app-push.txt" | grep -qx 'PUSH-GAME CHECK: PASS'; then
  echo "ok:   app/push-game.sh passes only on equal md5s (fake adb: fresh, repeat, stale, missing, damaged, no adb; input scripts, bad input names)"
else
  echo "FAIL: app/push-game.sh:"; sed 's/^/      /' "$FIX/app-push.txt"; fail=1
fi

# The guest loader (runtime/guest, runtime/hle): the 32-bit process that runs the game's
# code natively. It is built with the NDK and exercised under qemu-arm (tools/run-guest.sh).
# Three synthetic assembly programs, no ROM: one that uses every rewritten
# instruction kind and checks the result itself, one that reaches a call with no handler,
# and one whose image carries no stack size.
GUEST_NDK=${ANDROID_NDK:-/home/ben/Tools/android-sdk/ndk/27.2.12479018}
if [ -x "$GUEST_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang" ] &&
   command -v qemu-arm >/dev/null 2>&1 && unshare -Urpf true 2>/dev/null; then
  # tools/run-guest.sh is the one way to run the loader on a host: it owns the pid
  # namespace and the time limit, so a guest that hangs is killed (exit 137), not waited on.
  if sh tools/build-guest.sh "$FIX/guest" >"$FIX/guest-build.txt" 2>&1 &&
     sh tests/guest/build.sh "$FIX/guest" >>"$FIX/guest-build.txt" 2>&1; then
    echo "ok:   guest loader and its synthetic programs build"
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" >"$FIX/guest-smoke.txt" 2>&1; g1=$?
    sh tools/run-guest.sh "$FIX/guest/stop.elf" 30 "$FIX/guest/guest" >"$FIX/guest-stop.txt" 2>&1; g2=$?
    sh tools/run-guest.sh "$FIX/guest/smoke-nostack.elf" 30 "$FIX/guest/guest" >"$FIX/guest-nostack.txt" 2>&1; g3=$?
    set -e
    # Every rewritten kind is counted, and the 0.5f literal is counted as left alone.
    if [ "$g1" -eq 0 ] &&
       grep -q '^guest: patch svc=7 tls=3 barrier=2 cond_svc_like=1 ' "$FIX/guest-smoke.txt" &&
       [ "$(grep -c '^debug: smoke: cond$' "$FIX/guest-smoke.txt")" -eq 1 ] &&
       grep -q '^debug: smoke: ok$' "$FIX/guest-smoke.txt" &&
       grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-smoke.txt" &&
       ! grep -q 'FAIL' "$FIX/guest-smoke.txt"; then
      echo "ok:   guest runs the synthetic program: every rewritten kind behaves like the original"
    else
      echo "FAIL: guest smoke run (exit $g1):"; cat "$FIX/guest-smoke.txt"; fail=1
    fi
    if [ "$g2" -eq 3 ] &&
       grep -q '^guest: STOP unimplemented svc 0x02 QueryMemory at site 0x00100000$' "$FIX/guest-stop.txt" &&
       ! grep -q 'EXIT' "$FIX/guest-stop.txt"; then
      echo "ok:   guest stops at a service call with no handler and names it"
    else
      echo "FAIL: guest did not stop at the unimplemented call (exit $g2):"; cat "$FIX/guest-stop.txt"; fail=1
    fi
    if [ "$g3" -eq 2 ] && grep -q '^guest: FAIL load: no usable PT_GNU_STACK' "$FIX/guest-nostack.txt" &&
       ! grep -q 'enter' "$FIX/guest-nostack.txt"; then
      echo "ok:   guest refuses an image that does not state its stack size"
    else
      echo "FAIL: guest accepted an image with no stack size (exit $g3):"; cat "$FIX/guest-nostack.txt"; fail=1
    fi
    # --romfs (docs/overnight/028-romfs-open.md): every C program below gets the synthetic RomFS
    # file from tests/guest/build.sh. Without the option the game's RomFS open stops by name, and
    # a range that does not lie inside its file is refused before the program starts.
    ROMFS="$FIX/guest/romfs.bin:0x1000:0x1800"
    set +e
    sh tools/run-guest.sh "$FIX/guest/t_fs_open.elf" 30 "$FIX/guest/guest" >"$FIX/guest-noromfs.txt" 2>&1; g4=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x2001" >"$FIX/guest-badromfs.txt" 2>&1; g5=$?
    set -e
    if [ "$g4" -eq 3 ] && grep -q '^guest: STOP OpenFileDirectly RomFS: no --romfs was given$' "$FIX/guest-noromfs.txt" &&
       ! grep -q '^debug: PASS' "$FIX/guest-noromfs.txt"; then
      echo "ok:   guest stops at the RomFS open when no --romfs was given"
    else
      echo "FAIL: guest without --romfs did not stop at the RomFS open (exit $g4)"; tail -3 "$FIX/guest-noromfs.txt"; fail=1
    fi
    if [ "$g5" -eq 2 ] && grep -q '^guest: FAIL romfs: the range does not lie inside the file$' "$FIX/guest-badromfs.txt" &&
       ! grep -q '^guest: enter' "$FIX/guest-badromfs.txt"; then
      echo "ok:   guest refuses a --romfs range that is not inside its file"
    else
      echo "FAIL: guest accepted a --romfs range past the end of its file (exit $g5)"; tail -3 "$FIX/guest-badromfs.txt"; fail=1
    fi
    # --save-dir (docs/overnight/052-save-archive-read.md): every C program below gets a fresh,
    # not yet existing save directory under $FIX/save. A line "// save-file: <text>" in its
    # source puts <text> and a line break there as savedata/read.bin first.
    save_dir() {  # <program name> <source>: prints the directory
      mkdir -p "$FIX/save" && rm -rf "$FIX/save/$1"
      sf=$(sed -n 's|^// save-file: ||p' "$2" | head -n 1)
      if [ -n "$sf" ]; then mkdir -p "$FIX/save/$1/savedata" && printf '%s\n' "$sf" >"$FIX/save/$1/savedata/read.bin"; fi
      # "// save-link: <name>" plants a symlink savedata/<name> -> read.bin, "// save-fifo: <name>"
      # a FIFO: things only the host can make, which the guest must not follow or wait on.
      sl=$(sed -n 's|^// save-link: ||p' "$2" | head -n 1)
      if [ -n "$sl" ]; then mkdir -p "$FIX/save/$1/savedata" && ln -s read.bin "$FIX/save/$1/savedata/$sl"; fi
      sp=$(sed -n 's|^// save-fifo: ||p' "$2" | head -n 1)
      if [ -n "$sp" ]; then mkdir -p "$FIX/save/$1/savedata" && mkfifo "$FIX/save/$1/savedata/$sp"; fi
      echo "$FIX/save/$1"
    }
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --save-dir "" >"$FIX/guest-badsave.txt" 2>&1; g6=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --save-dir "$FIX/save/x" --save-dir "$FIX/save/y" >"$FIX/guest-twosave.txt" 2>&1; g7=$?
    set -e
    if [ "$g6" -eq 2 ] && grep -q '^guest: FAIL save-dir: the directory name is empty or too long$' "$FIX/guest-badsave.txt" &&
       [ "$g7" -eq 2 ] && grep -q '^usage: guest <code.elf> \[--romfs' "$FIX/guest-twosave.txt" &&
       ! grep -q '^guest: enter' "$FIX/guest-badsave.txt" "$FIX/guest-twosave.txt"; then
      echo "ok:   guest refuses an empty --save-dir and a second one"
    else
      echo "FAIL: guest accepted a bad --save-dir (exit $g6, $g7)"; tail -n 2 "$FIX/guest-badsave.txt" "$FIX/guest-twosave.txt"; fail=1
    fi
    # --frames <n> (docs/overnight/055-dsp-audio-frame.md): 1 to 999999999, decimal, once. A
    # program that never idles is not ended by it: smoke.elf still exits 0 by ExitProcess.
    fr_ok=1
    for bad in 0 12x "" 1000000000 -1; do
      set +e
      sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --frames "$bad" >"$FIX/guest-badframes.txt" 2>&1; g8=$?
      set -e
      if [ "$g8" -ne 2 ] || ! grep -q '^guest: FAIL frames: not a whole number from 1 to 999999999$' "$FIX/guest-badframes.txt" ||
         grep -q '^guest: enter' "$FIX/guest-badframes.txt"; then
        echo "FAIL: guest accepted --frames '$bad' (exit $g8)"; tail -2 "$FIX/guest-badframes.txt"; fr_ok=0; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --frames 1 --frames 2 >"$FIX/guest-twoframes.txt" 2>&1; g9=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --frames 999999999 >"$FIX/guest-frames-smoke.txt" 2>&1; g10=$?
    set -e
    if [ "$fr_ok" -eq 1 ] && [ "$g9" -eq 2 ] && grep -q '^usage: guest <code.elf> \[--romfs' "$FIX/guest-twoframes.txt" &&
       [ "$g10" -eq 0 ] && grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-frames-smoke.txt" &&
       ! grep -q '^guest: END' "$FIX/guest-frames-smoke.txt"; then
      echo "ok:   guest refuses a bad or second --frames, and a program that never idles still exits by itself"
    else
      echo "FAIL: guest --frames option (exit $g9, $g10)"; tail -n 2 "$FIX/guest-twoframes.txt" "$FIX/guest-frames-smoke.txt"; fail=1
    fi
    # --input-script (ledger A81): a file that cannot be read, a malformed line (frame 0, a
    # frame that does not rise, an unknown, repeated or missing button, no space) and a script
    # without a line are refused before the game starts; a second one prints the usage line.
    printf '2 A\n2 B\n' >"$FIX/in-norise.txt"; printf '0 A\n' >"$FIX/in-zero.txt"
    printf '3 Z\n' >"$FIX/in-button.txt"; printf '3 A+A\n' >"$FIX/in-twice.txt"
    printf '3 A+\n' >"$FIX/in-plus.txt"; printf '3A\n' >"$FIX/in-space.txt"
    printf '# nothing\n\n' >"$FIX/in-empty.txt"; printf '1 none\n' >"$FIX/in-ok.txt"
    # Round 085, the circle pad: a value past the page's 156, no y, a word other than CPAD, a
    # second space, a sign without digits.
    printf '3 none CPAD 157 0\n' >"$FIX/in-cpadbig.txt"; printf '3 A CPAD 10\n' >"$FIX/in-cpadone.txt"
    printf '3 A STICK 1 1\n' >"$FIX/in-cpadword.txt"; printf '3 A CPAD 1  1\n' >"$FIX/in-cpadspace.txt"
    printf '3 A CPAD - 1\n' >"$FIX/in-cpadsign.txt"
    in_ok=1
    for bad in missing norise zero button twice plus space empty cpadbig cpadone cpadword cpadspace cpadsign; do
      case $bad in
        missing) want='cannot read the file, or it is not smaller than 16384 bytes' ;;
        empty) want='the script has no line' ;;
        *) want='a line is not "<frame> <buttons>" with rising frames, or there are more than 256' ;;
      esac
      set +e
      sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$FIX/in-$bad.txt" >"$FIX/guest-badinput.txt" 2>&1; g11=$?
      set -e
      if [ "$g11" -ne 2 ] || [ "$(grep -a '^guest: FAIL' "$FIX/guest-badinput.txt")" != "guest: FAIL input-script: $want" ] ||
         grep -q '^guest: enter' "$FIX/guest-badinput.txt"; then
        echo "FAIL: guest accepted --input-script '$bad' (exit $g11)"; tail -2 "$FIX/guest-badinput.txt"; in_ok=0; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$FIX/in-ok.txt" --input-script "$FIX/in-ok.txt" >"$FIX/guest-twoinput.txt" 2>&1; g12=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$FIX/in-ok.txt" >"$FIX/guest-input-smoke.txt" 2>&1; g13=$?
    set -e
    if [ "$in_ok" -eq 1 ] && [ "$g12" -eq 2 ] && grep -q '^usage: guest <code.elf> \[--romfs' "$FIX/guest-twoinput.txt" &&
       [ "$g13" -eq 0 ] && grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-input-smoke.txt"; then
      echo "ok:   guest refuses a bad or second --input-script and runs with a good one"
    else
      echo "FAIL: guest --input-script option (exit $g12, $g13)"; tail -n 2 "$FIX/guest-twoinput.txt" "$FIX/guest-input-smoke.txt"; fail=1
    fi
    # The committed scripts (docs/input/*.input, e.g. new-game.input of round 084): the real
    # program needs the owner's ROM, so here the guest only has to accept each one and run.
    for script in docs/input/*.input; do
      set +e
      sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$script" >"$FIX/guest-docinput.txt" 2>&1; g14=$?
      set -e
      if [ "$g14" -eq 0 ] && grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-docinput.txt"; then
        echo "ok:   guest accepts the input script $script"
      else
        echo "FAIL: guest refused the input script $script (exit $g14)"; tail -n 2 "$FIX/guest-docinput.txt"; fail=1
      fi
    done
    # The C tests (tests/guest/guest_test.h). Adding tests/guest/t_<name>.c is all it takes:
    # it must end with PASS("<name>"), print no FAIL and reach no STOP.
    for src in tests/guest/t_*.c; do
      [ -e "$src" ] || continue
      tname=$(basename "$src" .c); short=${tname#t_}; save=$(save_dir "$tname" "$src")
      set +e
      sh tools/run-guest.sh "$FIX/guest/$tname.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$save" >"$FIX/guest-$tname.txt" 2>&1; grc=$?
      set -e
      if [ "$grc" -eq 0 ] && grep -q "^debug: PASS $short\$" "$FIX/guest-$tname.txt" &&
         ! grep -q 'FAIL\|STOP' "$FIX/guest-$tname.txt"; then
        echo "ok:   guest test $short"
      else
        echo "FAIL: guest test $short (exit $grc):"; grep -v '^svc ' "$FIX/guest-$tname.txt" | tail -8; fail=1
      fi
    done
    # Round 098: the DSP's mixer. The tones in tests/guest/dsp_mix_tones.h are what
    # tests/guest/dsp_mix.py makes (our own encoder); each t_dsp_mix_* program runs again with
    # --audio-out, its file must be what dsp_mix.py's model of the same frames makes, and its log
    # must be the one of the run without the option. A file that cannot be made is refused.
    if python3 tests/guest/dsp_mix.py header - | cmp -s - tests/guest/dsp_mix_tones.h; then
      echo "ok:   tests/guest/dsp_mix_tones.h is what tests/guest/dsp_mix.py makes"
    else
      echo "FAIL: tests/guest/dsp_mix_tones.h differs from 'python3 tests/guest/dsp_mix.py header -'"; fail=1
    fi
    for tname in t_dsp_mix_pcm t_dsp_mix_adpcm; do
      rm -f "$FIX/$tname.wav"
      set +e
      sh tools/run-guest.sh "$FIX/guest/$tname.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir "$tname" "tests/guest/$tname.c")" --audio-out "$FIX/$tname.wav" >"$FIX/guest-$tname-wav.txt" 2>&1; arc=$?
      python3 tests/guest/dsp_mix.py check "$tname" "$FIX/$tname.wav" >"$FIX/dsp-mix-$tname.txt" 2>&1; mrc=$?
      set -e
      if [ "$arc" -eq 0 ] && [ "$mrc" -eq 0 ] && cmp -s "$FIX/guest-$tname-wav.txt" "$FIX/guest-$tname.txt"; then
        echo "ok:   --audio-out of $tname is the model's mix, and the log is unchanged ($(cat "$FIX/dsp-mix-$tname.txt"))"
      else
        echo "FAIL: --audio-out of $tname (exit $arc, model $mrc):"; cat "$FIX/dsp-mix-$tname.txt"
        cmp "$FIX/guest-$tname-wav.txt" "$FIX/guest-$tname.txt" | head -2; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --audio-out "$FIX/no-such-dir/a.wav" >"$FIX/guest-badwav.txt" 2>&1; g15=$?
    set -e
    if [ "$g15" -eq 2 ] && grep -q '^guest: FAIL audio-out: cannot create the file$' "$FIX/guest-badwav.txt" &&
       ! grep -q '^guest: enter' "$FIX/guest-badwav.txt"; then
      echo "ok:   guest refuses an --audio-out file it cannot create"
    else
      echo "FAIL: guest accepted an --audio-out file it cannot create (exit $g15)"; tail -2 "$FIX/guest-badwav.txt"; fail=1
    fi
    # The first OpenArchive made the archive's directory, and nothing in it (ledger A73).
    if [ -d "$FIX/save/t_fs_save_archive/savedata" ] && [ -z "$(ls -A "$FIX/save/t_fs_save_archive/savedata")" ]; then
      echo "ok:   guest made the empty save archive directory under --save-dir"
    else
      echo "FAIL: guest did not make the save archive directory under --save-dir"; fail=1
    fi
    # t_fs_save_write wrote savedata/new.bin through Write: 0x14DC bytes, byte i (i * 7 + 3) & 0xFF,
    # bytes 0x14D8-0x14DB those of 1-4 (ledger A82).
    if python3 -c '
import sys
d = open(sys.argv[1], "rb").read()
want = bytearray((i * 7 + 3) & 0xFF for i in range(0x14DC))
want[0x14D8:0x14DC] = want[1:5]
sys.exit(0 if d == bytes(want) else 1)' "$FIX/save/t_fs_save_write/savedata/new.bin" 2>/dev/null; then
      echo "ok:   guest wrote the save file the game asked for into --save-dir"
    else
      echo "FAIL: guest did not write savedata/new.bin as t_fs_save_write asked"; fail=1
    fi
    # s_<name>.c: a program that must be STOPPED - it asks for something that has no
    # implementation, and the only correct answer is exit 3 with a STOP line, before any PASS.
    for src in tests/guest/s_*.c; do
      [ -e "$src" ] || continue
      tname=$(basename "$src" .c)
      # The first line, "// expect-stop: <text>", names the reason: <text> must be on the STOP line.
      want=$(sed -n '1s|^// expect-stop: ||p' "$src")
      if [ -z "$want" ]; then
        echo "FAIL: $src has no first-line '// expect-stop: <text>' comment"; fail=1; continue
      fi
      save=$(save_dir "$tname" "$src")
      set +e
      sh tools/run-guest.sh "$FIX/guest/$tname.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$save" >"$FIX/guest-$tname.txt" 2>&1; grc=$?
      set -e
      stopline=$(grep -a '^guest: STOP ' "$FIX/guest-$tname.txt" | head -n 1)
      if [ "$grc" -eq 3 ] && printf '%s\n' "$stopline" | grep -aqF -- "$want" &&
         ! grep -q '^debug: PASS\|^debug: FAIL' "$FIX/guest-$tname.txt"; then
        echo "ok:   guest program $tname is stopped as it must be"
      else
        echo "FAIL: $tname was not stopped for the reason it names (exit $grc):"
        echo "      expected a STOP line containing: $want"
        echo "      actual STOP line:                ${stopline:-<none>}"
        grep -v '^svc ' "$FIX/guest-$tname.txt" | tail -5; fail=1
      fi
    done
    # ...and the programs that must fail, so that a CHECK which cannot fail is noticed.
    for src in tests/guest/x_*.c; do
      [ -e "$src" ] || continue
      tname=$(basename "$src" .c)
      set +e
      sh tools/run-guest.sh "$FIX/guest/$tname.elf" 30 "$FIX/guest/guest" >"$FIX/guest-$tname.txt" 2>&1
      set -e
      if grep -q "^debug: FAIL $tname.c:" "$FIX/guest-$tname.txt" &&
         ! grep -q '^debug: PASS' "$FIX/guest-$tname.txt"; then
        echo "ok:   guest program $tname fails as it must"
      else
        echo "FAIL: $tname did not report a failure:"; tail -5 "$FIX/guest-$tname.txt"; fail=1
      fi
    done
    # c_<name>.c: a program that writes memory the game may only read (VRAM, ledger A76; HID's
    # block, A81). The host must kill it (SIGSEGV: exit 139) after its line "debug: VRAM read",
    # before any PASS. tests/guest/c_<name>.input, if there is one, is passed as --input-script.
    # No core file: qemu would write one into the working directory.
    for src in tests/guest/c_*.c; do
      [ -e "$src" ] || continue
      tname=$(basename "$src" .c)
      set +e
      if [ -e "tests/guest/$tname.input" ]; then
        (ulimit -c 0; sh tools/run-guest.sh "$FIX/guest/$tname.elf" 30 "$FIX/guest/guest" --input-script "tests/guest/$tname.input" >"$FIX/guest-$tname.txt" 2>&1); grc=$?
      else
        (ulimit -c 0; sh tools/run-guest.sh "$FIX/guest/$tname.elf" 30 "$FIX/guest/guest" >"$FIX/guest-$tname.txt" 2>&1); grc=$?
      fi
      set -e
      if [ "$grc" -eq 139 ] && grep -aq '^debug: VRAM read$' "$FIX/guest-$tname.txt" &&
         ! grep -aq '^debug: PASS\|^debug: FAIL\|^guest: STOP' "$FIX/guest-$tname.txt"; then
        echo "ok:   guest program $tname is killed as it must be"
      else
        echo "FAIL: $tname was not killed writing read-only memory (exit $grc):"; tail -5 "$FIX/guest-$tname.txt"; fail=1
      fi
    done
    # f_<name>.c: a program that never ends by itself. Its first line "// frames: <n>" is passed
    # as --frames <n>, and tests/guest/f_<name>.input, if there is one, as --input-script; it
    # must print "debug: PASS <name>" and be ended with exit 4 and "guest: END after <n> frames"
    # as its last guest line, with no FAIL and no STOP.
    for src in tests/guest/f_*.c; do
      [ -e "$src" ] || continue
      tname=$(basename "$src" .c); short=${tname#f_}
      n=$(sed -n '1s|^// frames: \([0-9][0-9]*\)$|\1|p' "$src")
      if [ -z "$n" ]; then
        echo "FAIL: $src has no first-line '// frames: <n>' comment"; fail=1; continue
      fi
      save=$(save_dir "$tname" "$src")
      set +e
      if [ -e "tests/guest/$tname.input" ]; then
        sh tools/run-guest.sh "$FIX/guest/$tname.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$save" --frames "$n" --input-script "tests/guest/$tname.input" >"$FIX/guest-$tname.txt" 2>&1; grc=$?
      else
        sh tools/run-guest.sh "$FIX/guest/$tname.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$save" --frames "$n" >"$FIX/guest-$tname.txt" 2>&1; grc=$?
      fi
      set -e
      last=$(grep -a '^guest: ' "$FIX/guest-$tname.txt" | tail -n 1)
      if [ "$grc" -eq 4 ] && [ "$last" = "guest: END after $n frames" ] &&
         grep -aq "^debug: PASS $short\$" "$FIX/guest-$tname.txt" &&
         ! grep -aq 'FAIL\|STOP' "$FIX/guest-$tname.txt"; then
        echo "ok:   guest program $tname runs until --frames ends it"
      else
        echo "FAIL: $tname was not ended by --frames $n (exit $grc):"; grep -av '^svc ' "$FIX/guest-$tname.txt" | tail -5; fail=1
      fi
    done
    # Round 101 (D23, ledger A299-A301): the audio frames on the virtual clock. The line before
    # END counts them: those due before the VBlank pair after the last frame (the formulas in
    # f_dsp_frame.c): 207 for --frames 60, 4094 for --frames 1200.
    for case in "f_dsp_frame|207" "f_dsp_frame_count|4094"; do
      tname=${case%%|*}; want=${case#*|}
      if [ "$(grep -a '^dsp: ' "$FIX/guest-$tname.txt")" = "dsp: $want audio frames" ]; then
        echo "ok:   guest program $tname raises $want audio frames on the virtual clock"
      else
        echo "FAIL: $tname: want 'dsp: $want audio frames', got '$(grep -a '^dsp: ' "$FIX/guest-$tname.txt")'"; fail=1
      fi
    done
    # --capture (docs/pica-capture.md, card 058-a): f_hid_no_input, run above without it, runs
    # twice more with it. Each log is the plain run's plus one line naming the directory, the two
    # recordings are the same bytes: an index of frames 0-4 behind its header. An empty directory
    # name and a second --capture are refused before the program starts.
    rm -rf "$FIX/cap-a" "$FIX/cap-b"
    set +e
    for c in a b; do
      sh tools/run-guest.sh "$FIX/guest/f_hid_no_input.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_hid_no_input tests/guest/f_hid_no_input.c)" --frames 4 --capture "$FIX/cap-$c" >"$FIX/guest-cap-$c.txt" 2>&1
      echo $? >"$FIX/guest-cap-$c.code"
    done
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --capture "" >"$FIX/guest-cap-empty.txt" 2>&1; ce=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --capture "$FIX/cap-c" --capture "$FIX/cap-d" >"$FIX/guest-cap-two.txt" 2>&1; ct=$?
    set -e
    if [ "$(cat "$FIX/guest-cap-a.code")" -eq 4 ] && [ "$(grep -ac '^guest: capture ' "$FIX/guest-cap-a.txt")" -eq 1 ] &&
       grep -aqx "guest: capture $FIX/cap-a" "$FIX/guest-cap-a.txt" &&
       grep -av '^guest: capture ' "$FIX/guest-cap-a.txt" | cmp -s - "$FIX/guest-f_hid_no_input.txt"; then
      echo "ok:   guest --capture adds one line to the log and changes nothing else"
    else
      echo "FAIL: guest --capture changed the run (exit $(cat "$FIX/guest-cap-a.code")):"; tail -3 "$FIX/guest-cap-a.txt"; fail=1
    fi
    if [ "$(cat "$FIX/guest-cap-b.code")" -eq 4 ] && [ "$(head -c 7 "$FIX/cap-a/capture.bin")" = PICACAP ] &&
       [ "$(wc -c <"$FIX/cap-a/index.bin")" -eq 96 ] &&
       cmp -s "$FIX/cap-a/capture.bin" "$FIX/cap-b/capture.bin" && cmp -s "$FIX/cap-a/index.bin" "$FIX/cap-b/index.bin"; then
      echo "ok:   two captured runs write the same recording of frames 0-4"
    else
      echo "FAIL: the two captured runs of f_hid_no_input differ or are not frames 0-4"; fail=1
    fi
    if [ "$ce" -eq 2 ] && grep -aqx 'guest: FAIL capture: the directory name is empty' "$FIX/guest-cap-empty.txt" &&
       [ "$ct" -eq 2 ] && grep -q '^usage: guest <code.elf> \[--romfs' "$FIX/guest-cap-two.txt" &&
       ! grep -q '^guest: enter' "$FIX/guest-cap-empty.txt" "$FIX/guest-cap-two.txt" && [ ! -e "$FIX/cap-c" ]; then
      echo "ok:   guest refuses an empty --capture and a second one"
    else
      echo "FAIL: guest accepted a bad --capture (exit $ce, $ct)"; tail -n 2 "$FIX/guest-cap-empty.txt" "$FIX/guest-cap-two.txt"; fail=1
    fi
    # Card 058-b: tests/capture-check.py reads a recording by docs/pica-capture.md. f_capture's,
    # taken twice, is the same bytes and holds, field by field, what the program sent; the
    # recording above is well-formed: five frames, each only its framebuffer info.
    rm -rf "$FIX/cap-e" "$FIX/cap-f"
    set +e
    for c in e f; do
      sh tools/run-guest.sh "$FIX/guest/f_capture.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_capture tests/guest/f_capture.c)" --frames 3 --capture "$FIX/cap-$c" >"$FIX/guest-cap-$c.txt" 2>&1
      echo $? >"$FIX/guest-cap-$c.code"
    done
    python3 tests/capture-check.py "$FIX/cap-e" --synthetic >"$FIX/capture-check-e.txt" 2>&1
    python3 tests/capture-check.py "$FIX/cap-a" >"$FIX/capture-check-a.txt" 2>&1
    set -e
    if [ "$(cat "$FIX/guest-cap-e.code")" -eq 4 ] && [ "$(cat "$FIX/guest-cap-f.code")" -eq 4 ] &&
       cmp -s "$FIX/cap-e/capture.bin" "$FIX/cap-f/capture.bin" && cmp -s "$FIX/cap-e/index.bin" "$FIX/cap-f/index.bin" &&
       grep -qx 'CAPTURE CHECK: PASS 4 frames, 23 records' "$FIX/capture-check-e.txt"; then
      echo "ok:   the capture holds what f_capture sent, field by field, the same in two runs"
    else
      echo "FAIL: the capture of f_capture (exit $(cat "$FIX/guest-cap-e.code")):"; cat "$FIX/capture-check-e.txt"; fail=1
    fi
    if grep -qx 'CAPTURE CHECK: PASS 5 frames, 5 records' "$FIX/capture-check-a.txt"; then
      echo "ok:   the capture of a program that draws nothing is five framebuffer-info frames"
    else
      echo "FAIL: the capture of f_hid_no_input:"; cat "$FIX/capture-check-a.txt"; fail=1
    fi
    # Card 060-b: the guest's own recording of f_capture replays: its list (TEXUNIT_CONFIG, then
    # FINALIZE) is processed, its DisplayTransfer is done (card 067-b), and the framebuffer info it
    # loads, the program's made-up words, is the first thing without an implementation.
    set +e
    "$BUILD/pica-replay" replay "$FIX/cap-e" >"$FIX/replay-cap-e.txt" 2>&1; rc=$?
    set -e
    if [ "$rc" -eq 3 ] && [ "$(tail -n 1 "$FIX/replay-cap-e.txt")" = "pica: STOP FBINFO top header 0xFB000000 frame 0" ]; then
      echo "ok:   pica-replay replays f_capture's recording through its DisplayTransfer"
    else
      echo "FAIL: pica-replay on f_capture's recording (exit $rc):"; sed 's/^/      /' "$FIX/replay-cap-e.txt"; fail=1
    fi
    # --- round 065 guest checks (review 136) -------------------------------------------------
    # (1) Review 129: what --capture compares of the linear heap. f_capture_heap (4 pages, run
    # above without --capture by the f_ loop) is captured, and tests/capture-heap-check.py replays
    # the MEMORY records onto a model heap and compares it, at each RequestDMA, with the heap the
    # program held: a last page never compared, blocks compared on their first 16 bytes only and a
    # page fast path on its first 2 KiB only each leave the model wrong.
    rm -rf "$FIX/cap-h"
    set +e
    sh tools/run-guest.sh "$FIX/guest/f_capture_heap.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_capture_heap tests/guest/f_capture_heap.c)" --frames 3 --capture "$FIX/cap-h" >"$FIX/guest-cap-h.txt" 2>&1; ch=$?
    python3 tests/capture-heap-check.py heap "$FIX/cap-h" >"$FIX/capture-heap-h.txt" 2>&1
    set -e
    if [ "$ch" -eq 4 ] && grep -qx 'CAPTURE HEAP: PASS 4 frames, the model equals the guest heap at 3 commands' "$FIX/capture-heap-h.txt"; then
      echo "ok:   the capture rebuilds the guest's linear heap at each command (edge pages, blocks, halves)"
    else
      echo "FAIL: the capture of f_capture_heap (exit $ch):"; cat "$FIX/capture-heap-h.txt"; fail=1
    fi
    # (2) A killed run leaves whole frames: both files are flushed at every frame's end. The
    # program ends by a write the host kills (139), no exit handler runs; the checker cuts
    # capture.bin after the last indexed frame (a kill can fall between the two flushes) and
    # requires at least frames 0-2 to be there and well formed.
    rm -rf "$FIX/cap-k"
    set +e
    (ulimit -c 0; sh tools/run-guest.sh "$FIX/guest/c_capture_kill.elf" 30 "$FIX/guest/guest" --capture "$FIX/cap-k" >"$FIX/guest-cap-k.txt" 2>&1); ck=$?
    python3 tests/capture-heap-check.py killed "$FIX/cap-k" >"$FIX/capture-killed-k.txt" 2>&1
    set -e
    if [ "$ck" -eq 139 ] && grep -aq '^debug: VRAM read$' "$FIX/guest-cap-k.txt" && grep -q '^CAPTURE KILLED: PASS ' "$FIX/capture-killed-k.txt"; then
      echo "ok:   a killed captured run leaves its finished frames whole on disk"
    else
      echo "FAIL: the capture of c_capture_kill (exit $ck):"; cat "$FIX/capture-killed-k.txt"; fail=1
    fi
    # (3) Review 107, M01: --frames 1 on a program that is stuck (the audio frame woke only
    # threads that wait again) must still end in the STOP, not in END: the stop check comes first.
    set +e
    sh tools/run-guest.sh "$FIX/guest/s_dsp_frame_only.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir s_dsp_frame_only_1 tests/guest/s_dsp_frame_only.c)" --frames 1 >"$FIX/guest-dsp-only-1.txt" 2>&1; cd1=$?
    set -e
    if [ "$cd1" -eq 3 ] && grep -aq '^guest: STOP no guest thread can run: every one is waiting, and the last VBlank ran only the threads it woke$' "$FIX/guest-dsp-only-1.txt" &&
       ! grep -aq '^guest: END' "$FIX/guest-dsp-only-1.txt"; then
      echo "ok:   --frames 1 on a stuck program ends in the stop, not in END"
    else
      echo "FAIL: s_dsp_frame_only with --frames 1 (exit $cd1):"; grep -av '^svc ' "$FIX/guest-dsp-only-1.txt" | tail -4; fail=1
    fi
    # --- end of round 065 guest checks -------------------------------------------------------
    # --- round 078 (docs/reviews/178): the boundary between the guest and the app --------------
    # (1) runtime/shared/boundary.h compiles for the three builds that share it, the guest's
    # (NDK armv7a), the app's (NDK aarch64) and the host's: its static_asserts pin the layout.
    NDKBIN=${ANDROID_NDK:-/home/ben/Tools/android-sdk/ndk/27.2.12479018}/toolchains/llvm/prebuilt/linux-x86_64/bin
    nhb=0
    for cxx in "$NDKBIN/armv7a-linux-androideabi34-clang++" "$NDKBIN/aarch64-linux-android34-clang++" c++; do
      printf '#include "boundary.h"\nint main() { return boundary::kFileBytes == 0; }\n' |
        "$cxx" -std=c++20 -Wall -Wextra -Werror -fno-exceptions -fno-rtti -I runtime/shared -x c++ - -c -o /dev/null >/dev/null 2>&1 &&
        nhb=$((nhb + 1))
    done
    if [ "$nhb" -eq 3 ]; then
      echo "ok:   the boundary header compiles for the guest, the app and the host"
    else
      echo "FAIL: the boundary header does not compile for all three builds ($nhb of 3)"; fail=1
    fi
    # (2) f_boundary_draw runs with --capture and --boundary at once under pica-live, the 64-bit
    # reader: every frame the guest publishes is read once, in order, with the bytes the capture
    # recorded for it (live-check.py); no wait on either side ended by its timeout (wait 2000 ms:
    # a lost wake-up would); the guest's END wakes the waiting reader; the reader's images of
    # frames 0, 3 and 6 equal pica-replay's of the capture at tolerance 0 (one renderer, one
    # host), and consecutive frames differ on both screens.
    LV=$FIX/live; rm -rf "$LV"; mkdir -p "$LV"
    set +e
    "$BUILD/pica-live" "$LV/b.bin" "$LV/out" 2000 -- sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_boundary_draw tests/guest/f_boundary_draw.c)" --frames 6 --capture "$LV/cap" --boundary "$LV/b.bin" >"$LV/run.txt" 2>&1; lrc=$?
    python3 tests/boundary/live-check.py "$LV/cap" "$LV/out/frames.txt" >"$LV/check.txt" 2>&1
    nli=0
    for k in 0 3 6; do
      "$PR" replay "$LV/cap" "$k" "$LV/want-top-$k.png" "$LV/want-bottom-$k.png" >/dev/null 2>&1 &&
        "$PR" compare "$LV/want-top-$k.png" "$LV/out/top-$k.png" 0 >/dev/null 2>&1 &&
        "$PR" compare "$LV/want-bottom-$k.png" "$LV/out/bottom-$k.png" 0 >/dev/null 2>&1 && nli=$((nli + 1))
    done
    "$PR" compare "$LV/out/top-2.png" "$LV/out/top-3.png" 0 >/dev/null 2>&1; d1=$?
    "$PR" compare "$LV/out/bottom-2.png" "$LV/out/bottom-3.png" 0 >/dev/null 2>&1; d2=$?
    set -e
    if [ "$lrc" -eq 0 ] && grep -qx 'LIVE CHECK: PASS 7 frames' "$LV/check.txt" &&
       grep -qx 'pica-live: 7 frames, timeouts guest 0 app 0, run_state 2 exit_code 4' "$LV/run.txt" &&
       grep -qx 'pica-live: command exit 4' "$LV/run.txt" &&
       [ "$(grep -a '^guest: ' "$LV/run.txt" | tail -n 1)" = "guest: END after 6 frames" ] &&
       [ "$nli" -eq 3 ] && [ "$d1" -eq 1 ] && [ "$d2" -eq 1 ]; then
      echo "ok:   every frame crosses the boundary once, in order, and renders as pica-replay renders it"
    else
      echo "FAIL: f_boundary_draw through the boundary (exit $lrc, $nli of 3 images, differ $d1 $d2):"
      cat "$LV/check.txt"; grep -a '^pica-live\|^guest: ' "$LV/run.txt" | tail -n 4; fail=1
    fi
    # (3) The app's stop request wakes the guest waiting on a full ring: after 2 frames the reader
    # waits until the guest has published 5 (the ring is full) and waits, then asks; the guest
    # ends with exit 5 and its line, and no wait on either side timed out. Its --capture of the
    # same run replays: frames 0-5 once each (review 178: the stop recorded frame 5 twice).
    set +e
    "$BUILD/pica-live" "$LV/s.bin" "$LV/stop" 2000 --stop-after 2 -- sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_boundary_draw tests/guest/f_boundary_draw.c)" --frames 100 --capture "$LV/stopcap" --boundary "$LV/s.bin" >"$LV/stop.txt" 2>&1; src=$?
    "$PR" replay "$LV/stopcap" >"$LV/stopcap.txt" 2>&1
    set -e
    if [ "$src" -eq 0 ] && grep -aqx 'guest: END the app asked to stop after 5 frames' "$LV/stop.txt" &&
       grep -qx 'pica-live: 2 frames, timeouts guest 0 app 0, run_state 2 exit_code 5' "$LV/stop.txt" &&
       grep -qx 'pica-live: command exit 5' "$LV/stop.txt" &&
       [ "$(tail -n 1 "$LV/stopcap.txt")" = "pica: END after 6 frames" ]; then
      echo "ok:   the app's stop wakes the guest waiting on a full ring, which ends with exit 5"
    else
      echo "FAIL: the stop request through the boundary (exit $src):"; grep -a '^pica-live\|^guest: ' "$LV/stop.txt" | tail -n 4; fail=1
    fi
    # (4) The app dies: the reader exits after 2 frames without a word. The guest fills the ring,
    # its wait times out (300 ms), it finds the app's lock released and ends with exit 6 and its
    # line (boundary.h, "Liveness") instead of waiting for ever.
    rm -f "$LV/gone.rc"
    set +e
    "$BUILD/pica-live" "$LV/g.bin" "$LV/gone" 300 --die-after 2 -- sh -c 'sh tools/run-guest.sh "$@"; echo $? >"$0"' "$LV/gone.rc" "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_boundary_draw tests/guest/f_boundary_draw.c)" --frames 100 --boundary "$LV/g.bin" >"$LV/gone.txt" 2>&1; grc=$?
    i=0; while [ ! -s "$LV/gone.rc" ] && [ "$i" -lt 150 ]; do sleep 0.2; i=$((i + 1)); done
    set -e
    if [ "$grc" -eq 0 ] && [ "$(cat "$LV/gone.rc" 2>/dev/null)" = 6 ] &&
       grep -aqx 'pica-live: dying after 2 frames' "$LV/gone.txt" &&
       grep -aqx 'guest: END the app is gone after 5 frames' "$LV/gone.txt"; then
      echo "ok:   a guest whose app died ends at its next wait's timeout with exit 6"
    else
      echo "FAIL: the guest after the app died (reader exit $grc, guest exit $(cat "$LV/gone.rc" 2>/dev/null)):"; grep -a '^pica-live\|^guest: ' "$LV/gone.txt" | tail -n 4; fail=1
    fi
    # (5) A boundary file the guest cannot use is refused before the program starts.
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --boundary "$LV/none.bin" >"$LV/refuse.txt" 2>&1; rrc=$?
    set -e
    if [ "$rrc" -eq 2 ] && grep -aqx 'guest: FAIL boundary: cannot open the boundary file' "$LV/refuse.txt" &&
       ! grep -aq '^guest: enter' "$LV/refuse.txt"; then
      echo "ok:   guest refuses a boundary file it cannot open"
    else
      echo "FAIL: guest accepted a missing boundary file (exit $rrc)"; tail -n 2 "$LV/refuse.txt"; fail=1
    fi
    # --- round 082 (docs/reviews/181): input from the app through the boundary's input block ----
    # tests/guest/b_hid_boundary.c under tests/boundary/t_input (the app's side: it creates the
    # boundary file, writes one input sample and reads the frames). (a) A+START, touched at
    # (123, 201): the PAD section and the touch entry hold them; (b) LEFT+DOWN, not touched: the
    # touch entry is all zero; (c) sample (a) with --input-script SELECT+START: the script wins,
    # the touch section stays zero, the guest prints no input line; (d) a touch at x 320, off the
    # bottom screen: the guest stops by name.
    printf '1 SELECT+START\n' >"$LV/ss.input"
    in_ok=1
    for c in a b c d; do
      case $c in
        a) smp="0x009 0x00C9007B 1"; extra="" ;;
        b) smp="0x0A0 0 0"; extra="" ;;
        c) smp="0x009 0x00C9007B 1"; extra="--input-script $LV/ss.input" ;;
        d) smp="0x009 0x00C90140 1"; extra="" ;;
      esac
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_input" live "$LV/in-$c.bin" $smp -- sh tools/run-guest.sh "$FIX/guest/b_hid_boundary.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir b_hid_boundary tests/guest/b_hid_boundary.c)" --frames 10 --boundary "$LV/in-$c.bin" $extra >"$LV/in-$c.txt" 2>&1; irc=$?
      set -e
      inputs=$(grep -a '^guest: input ' "$LV/in-$c.txt" | tr '\n' '|')
      case $c in
        a) want_exit=4; want_in="guest: input frame 1 pad 0x009 touch down 123 201|" ;;
        b) want_exit=4; want_in="guest: input frame 1 pad 0x0a0 touch up 0 0|" ;;
        c) want_exit=4; want_in="" ;;
        d) want_exit=3; want_in="" ;;
      esac
      if [ "$irc" -ne 0 ] || [ "$inputs" != "$want_in" ] ||
         ! grep -aqx "t_input: command exit $want_exit" "$LV/in-$c.txt"; then
        echo "FAIL: b_hid_boundary sample $c (exit $irc):"; grep -a '^guest: \|^t_input\|^debug' "$LV/in-$c.txt" | tail -n 4; in_ok=0; fail=1
      elif [ "$c" = d ]; then
        [ "$(grep -a '^guest: STOP' "$LV/in-d.txt")" = "guest: STOP boundary input: pad 0x00000009 touch 1 at (320, 201) is not a sample the app writes" ] ||
          { echo "FAIL: b_hid_boundary sample d did not stop by name"; in_ok=0; fail=1; }
      elif ! grep -aqx 'debug: PASS hid_boundary' "$LV/in-$c.txt" || grep -aq 'FAIL\|STOP' "$LV/in-$c.txt" ||
           [ "$(grep -a '^guest: ' "$LV/in-$c.txt" | tail -n 1)" != "guest: END after 10 frames" ]; then
        echo "FAIL: b_hid_boundary sample $c:"; grep -a '^guest: \|^debug' "$LV/in-$c.txt" | tail -n 4; in_ok=0; fail=1
      fi
    done
    if [ "$in_ok" -eq 1 ]; then
      echo "ok:   the app's input sample reaches HID's PAD and touch sections; the script wins; a bad sample stops"
    fi
    # --- round 088 (docs/findings.md, round 082): the other guards of a bad input sample ---------
    # Each sample breaks one rule of the boundary's input block (boundary.h, "Input") and nothing
    # else, so it kills the mutation that drops that one condition of ipc_hid.cpp's stop: (e) a
    # touch at y 240 (x in range); (f) "not down" that still carries a position; (g) pad bit 12;
    # (h) touch_down 2.
    in88_ok=1
    for c in e f g h; do
      case $c in
        e) smp="0x009 0x00F00010 1"; want_exit=3; want_stop="guest: STOP boundary input: pad 0x00000009 touch 1 at (16, 240) is not a sample the app writes"; want_in="" ;;
        f) smp="0x009 0x00C9007B 0"; want_exit=3; want_stop="guest: STOP boundary input: pad 0x00000009 touch 0 at (123, 201) is not a sample the app writes"; want_in="" ;;
        g) smp="0x1000 0 0"; want_exit=3; want_stop="guest: STOP boundary input: pad 0x00001000 touch 0 at (0, 0) is not a sample the app writes"; want_in="" ;;
        h) smp="0x009 0x00C9007B 2"; want_exit=3; want_stop="guest: STOP boundary input: pad 0x00000009 touch 2 at (123, 201) is not a sample the app writes"; want_in="" ;;
      esac
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_input" live "$LV/in-$c.bin" $smp -- sh tools/run-guest.sh "$FIX/guest/b_hid_boundary.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir b_hid_boundary tests/guest/b_hid_boundary.c)" --frames 10 --boundary "$LV/in-$c.bin" >"$LV/in-$c.txt" 2>&1; irc=$?
      set -e
      inputs=$(grep -a '^guest: input ' "$LV/in-$c.txt" | tr '\n' '|')
      if [ "$irc" -ne 0 ] || [ "$inputs" != "$want_in" ] || ! grep -aqx "t_input: command exit $want_exit" "$LV/in-$c.txt"; then
        echo "FAIL: b_hid_boundary sample $c (exit $irc):"; grep -a '^guest: \|^t_input\|^debug' "$LV/in-$c.txt" | tail -n 4; in88_ok=0; fail=1
      elif [ "$want_exit" -eq 3 ]; then
        [ "$(grep -a '^guest: STOP' "$LV/in-$c.txt")" = "$want_stop" ] ||
          { echo "FAIL: b_hid_boundary sample $c did not stop by name:"; grep -a '^guest: STOP' "$LV/in-$c.txt"; in88_ok=0; fail=1; }
      elif ! grep -aqx 'debug: PASS hid_boundary' "$LV/in-$c.txt" || grep -aq 'FAIL\|STOP' "$LV/in-$c.txt"; then
        echo "FAIL: b_hid_boundary sample $c:"; grep -a '^guest: \|^debug' "$LV/in-$c.txt" | tail -n 4; in88_ok=0; fail=1
      fi
    done
    if [ "$in88_ok" -eq 1 ]; then
      echo "ok:   each rule of a bad input sample stops by name (y 240, a position while up, pad bit 12, touch_down 2)"
    fi
    # --- round 096 (docs/reviews/189): the app's circle pad and the latch of short presses -------
    # (i) B held, circle pad (-100, 120): the PAD entries hold the pad and its direction bits
    # (b_hid_boundary sample C), the guest logs it once; (j) A written and released before the
    # guest's first read: A is pressed in frame 1 and released in frame 2 (sample D); (k) a circle
    # pad at X 157, past the range: the guest stops by name.
    in96_ok=1
    for c in i j k; do
      case $c in
        i) smp="0x002 0 0 cpad=-100,120"; want_exit=4; want_stop=""; want_in="guest: input frame 1 pad 0x002 touch up 0 0|guest: input frame 1 cpad -100 120|" ;;
        j) smp="0x001 0 0 then=0"; want_exit=4; want_stop=""; want_in="guest: input frame 1 pad 0x001 touch up 0 0|guest: input frame 2 pad 0x000 touch up 0 0|" ;;
        k) smp="0x000 0 0 cpad=157,0"; want_exit=3; want_stop="guest: STOP boundary input: circle pad (157, 0) is not a sample the app writes"; want_in="" ;;
      esac
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_input" live "$LV/in-$c.bin" $smp -- sh tools/run-guest.sh "$FIX/guest/b_hid_boundary.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir b_hid_boundary tests/guest/b_hid_boundary.c)" --frames 10 --boundary "$LV/in-$c.bin" >"$LV/in-$c.txt" 2>&1; irc=$?
      set -e
      inputs=$(grep -a '^guest: input ' "$LV/in-$c.txt" | tr '\n' '|')
      if [ "$irc" -ne 0 ] || [ "$inputs" != "$want_in" ] || ! grep -aqx "t_input: command exit $want_exit" "$LV/in-$c.txt"; then
        echo "FAIL: b_hid_boundary sample $c (exit $irc):"; grep -a '^guest: \|^t_input\|^debug' "$LV/in-$c.txt" | tail -n 4; in96_ok=0; fail=1
      elif [ "$want_exit" -eq 3 ]; then
        [ "$(grep -a '^guest: STOP' "$LV/in-$c.txt")" = "$want_stop" ] ||
          { echo "FAIL: b_hid_boundary sample $c did not stop by name:"; grep -a '^guest: STOP' "$LV/in-$c.txt"; in96_ok=0; fail=1; }
      elif ! grep -aqx 'debug: PASS hid_boundary' "$LV/in-$c.txt" || grep -aq 'FAIL\|STOP' "$LV/in-$c.txt" ||
           [ "$(grep -a '^guest: ' "$LV/in-$c.txt" | tail -n 1)" != "guest: END after 10 frames" ]; then
        echo "FAIL: b_hid_boundary sample $c:"; grep -a '^guest: \|^debug' "$LV/in-$c.txt" | tail -n 4; in96_ok=0; fail=1
      fi
    done
    if [ "$in96_ok" -eq 1 ]; then
      echo "ok:   the app's circle pad reaches the PAD entries; a press released before a frame is seen in it; a pad past the range stops"
    fi
    # --- round 103 (docs/reviews/195): the guest's audio frames into the boundary's audio ring ---
    # Under tests/boundary/t_audio live (a consumer reading the ring on its own thread, and every
    # frame), the guest with --boundary and --audio-out: the ring carries exactly the bytes of the
    # WAV's data, every audio frame once, no wait timed out, none dropped. f_dsp_frame_count makes
    # 4094 frames (the ring wraps; the guest waits at the high-water mark), t_dsp_mix_pcm the
    # mixer's tones.
    au_ok=1
    for c in "f_dsp_frame_count|--frames 1200|4|4094" "t_dsp_mix_pcm||0|8"; do
      an=${c%%|*}; r=${c#*|}; aargs=${r%%|*}; r=${r#*|}; aexit=${r%%|*}; afr=${r#*|}
      rm -f "$LV/au-$an.wav" "$LV/au-$an.raw"
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_audio" live "$LV/au-$an.bin" "$LV/au-$an.raw" -- sh tools/run-guest.sh "$FIX/guest/$an.elf" 60 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir "$an" "tests/guest/$an.c")" $aargs --boundary "$LV/au-$an.bin" --audio-out "$LV/au-$an.wav" >"$LV/au-$an.txt" 2>&1; arc=$?
      set -e
      if [ "$arc" -ne 0 ] || ! grep -aqx "t_audio: command exit $aexit" "$LV/au-$an.txt" ||
         ! grep -aq "^t_audio: [0-9]* frames, $afr audio frames, timeouts guest 0 audio 0, dropped 0\$" "$LV/au-$an.txt" ||
         ! tail -c +45 "$LV/au-$an.wav" | cmp -s - "$LV/au-$an.raw"; then
        echo "FAIL: the audio ring under $an (exit $arc):"; grep -a '^t_audio\|^guest: \|^dsp:' "$LV/au-$an.txt" | tail -n 4; au_ok=0; fail=1
      fi
    done
    if [ "$au_ok" -eq 1 ]; then
      echo "ok:   the guest's audio frames cross the boundary's audio ring as --audio-out writes them (4094 and 8 frames)"
    fi
    # --- end of round 078 guest checks -------------------------------------------------------
  else
    echo "FAIL: guest loader or its synthetic programs do not build:"; cat "$FIX/guest-build.txt"; fail=1
  fi
elif [ -n "${CI:-}" ]; then
  # The hosted runner has no NDK. Saying so is the point: a silent pass would read as coverage.
  echo "skip  guest loader: no NDK, qemu-arm or user namespaces on this runner (no guest check was run)"
  echo "skip  boundary header three-compiler check: no NDK on this runner (only the host compiler could run; none did)"
else
  echo "FAIL: guest loader checks need the NDK, qemu-arm and unshare (docs/toolchain.md)"; fail=1
fi

# --- round 078-a (docs/reviews/178): the boundary's protocol, both sides in two host processes -
# (tests/boundary/t_boundary.cpp, killed after 120 s: a lost wake-up costs 2 s a frame): 2000
# frames bound to their numbers, no wait timed out, the stop
# and the guest's end wake the waiter, the guest sees a dead app, other layouts are refused.
mkdir -p "$FIX/boundary"
set +e
timeout -s KILL 120 "$BUILD/boundary/t_boundary" "$FIX/boundary" >"$FIX/boundary/t_boundary.txt" 2>&1; tbc=$?
set -e
if [ "$tbc" -eq 0 ] && [ "$(tail -n 1 "$FIX/boundary/t_boundary.txt")" = "PASS boundary" ]; then
  echo "ok:   the boundary's protocol holds between two processes (t_boundary)"
else
  echo "FAIL: t_boundary (exit $tbc):"; sed 's/^/      /' "$FIX/boundary/t_boundary.txt" | tail -n 8; fail=1
fi
# Review 178's blocker, forced: the guest's last publish and its stop between next()'s two loads
# (tests/boundary/t_boundary_order.cpp) must not lose the last frame.
set +e
timeout -s KILL 60 "$BUILD/boundary/t_boundary_order" "$FIX/boundary" >"$FIX/boundary/t_boundary_order.txt" 2>&1; tbo=$?
set -e
if [ "$tbo" -eq 0 ] && [ "$(tail -n 1 "$FIX/boundary/t_boundary_order.txt")" = "PASS boundary_order" ]; then
  echo "ok:   a publish and a stop between the reader's two loads lose no frame (t_boundary_order)"
else
  echo "FAIL: t_boundary_order (exit $tbo):"; sed 's/^/      /' "$FIX/boundary/t_boundary_order.txt"; fail=1
fi

# --- round 082 (docs/reviews/181): the boundary's input block ---------------------------------
# (tests/boundary/t_input.cpp): its layout, no torn sample under a concurrent writer process
# (2,000,000 samples), and a reader that never waits for a writer stopped mid-write.
set +e
timeout -s KILL 60 "$BUILD/boundary/t_input" "$FIX/boundary" >"$FIX/boundary/t_input.txt" 2>&1; tin=$?
set -e
if [ "$tin" -eq 0 ] && [ "$(tail -n 1 "$FIX/boundary/t_input.txt")" = "PASS input" ]; then
  echo "ok:   the boundary's input block: layout, no torn sample, no wait, the latch, the stick (t_input)"
else
  echo "FAIL: t_input (exit $tin):"; sed 's/^/      /' "$FIX/boundary/t_input.txt"; fail=1
fi

# --- round 103 (docs/reviews/195): the boundary's audio ring -----------------------------------
# (tests/boundary/t_audio.cpp): its layout, 20,000 frames through the 32-entry ring with no torn
# or lost frame and never more than the high-water mark unread, the guest's wait at the mark,
# the stop request waking it, a stalled consumer (one counted timeout, then counted drops), a
# dead consumer, a broken index.
set +e
timeout -s KILL 60 "$BUILD/boundary/t_audio" "$FIX/boundary" >"$FIX/boundary/t_audio.txt" 2>&1; tau=$?
set -e
if [ "$tau" -eq 0 ] && [ "$(tail -n 1 "$FIX/boundary/t_audio.txt")" = "PASS audio" ]; then
  echo "ok:   the boundary's audio ring: layout, wrap, high-water wait, stop, stall, gone, bad index (t_audio)"
else
  echo "FAIL: t_audio (exit $tau):"; sed 's/^/      /' "$FIX/boundary/t_audio.txt"; fail=1
fi

# --- round 104 (docs/reviews/196): the app's audio resampler, 32728 -> 48000 Hz -------------------
# (tests/app/t_resample.cpp over app/jni/resample.h, the header the app's AAudio callback runs):
# refused rates, equal rates, every frame against linear interpolation at its exact position,
# a stream cut into calls equal to one call, exact rate over 10 s, a 1000 Hz tone kept at 1000 Hz.
set +e
timeout -s KILL 60 "$BUILD/app/t_resample" >"$FIX/t_resample.txt" 2>&1; trs=$?
set -e
if [ "$trs" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_resample.txt")" = "PASS resample" ]; then
  echo "ok:   the app's audio resampler: rates, identity, values, chunks, exact rate, frequency (t_resample)"
else
  echo "FAIL: t_resample (exit $trs):"; sed 's/^/      /' "$FIX/t_resample.txt"; fail=1
fi

# --- round 105 (docs/reviews/197): the app's audio sink on the host ----------------------------
# (tests/app/t_audio_sink.cpp over app/jni/audio.cpp with the AAudio stand-in, tests/app/fake.h):
# one process per case, each with its own boundary file.
AS=$FIX/audio-sink; rm -rf "$AS"; mkdir -p "$AS"
nas=0; bas=""
for c in play open-fails reopen error-in-reopen second-run; do
  set +e
  timeout -s KILL 30 "$BUILD/app/t_audio_sink" "$c" "$AS" >"$AS/$c.txt" 2>&1; ras=$?
  set -e
  if [ "$ras" -eq 0 ] && [ "$(tail -n 1 "$AS/$c.txt")" = "PASS $c" ]; then nas=$((nas + 1)); else bas="$bas $c"; fi
done
if [ -z "$bas" ]; then
  echo "ok:   the app's audio sink: play, a failed open, a reopen after an error, an error during the reopen, a second run ($nas cases, t_audio_sink)"
else
  echo "FAIL: t_audio_sink:$bas"; for c in $bas; do sed 's/^/      /' "$AS/$c.txt" | tail -n 8; done; fail=1
fi
# The app's run (tests/app/t_app.cpp over app/jni/app.cpp, audio.cpp and input.cpp with the
# stand-ins of tests/app/fake.h; the guest is build/app/fake_guest): one process per case.
TA=$FIX/app-run; rm -rf "$TA"; mkdir -p "$TA"
nta=0; bta=""
for c in normal exit session-fails session-fault spawn-fails spawn-fault boundary-fails quiet slow restart activity-end; do
  set +e
  timeout -s KILL 60 "$BUILD/app/t_app" "$c" "$TA" "$BUILD/app/fake_guest" >"$TA/$c.txt" 2>&1; rta=$?
  set -e
  if [ "$rta" -eq 0 ] && [ "$(tail -n 1 "$TA/$c.txt")" = "PASS $c" ]; then nta=$((nta + 1)); else bta="$bta $c"; fi
done
if [ -z "$bta" ]; then
  echo "ok:   the app's run on the host: a normal run, a guest that exits at once, five start-up failures that stop the sink, a guest gone quiet ended and killed, a slow one not, a second run, the activity's end ($nta cases, t_app)"
else
  echo "FAIL: t_app:$bta"; for c in $bta; do sed 's/^/      /' "$TA/$c.txt" | tail -n 8; done; fail=1
fi

# --- round 069 (review 151): the survivors of reviews 136, 142 and 144 ---------------------------
# (1) Guards of replay.cpp that no recording hit (tests/pica/make-capture-guards.py writes each
# and prints the last line pica-replay must end with): MEMORY records one byte over, one byte past,
# one byte below or exactly fitting the ends of VRAM and the linear heap (place()), a DisplayTransfer
# whose output overlaps or only touches its input, framebuffer-info entry index 1 and 2, the top
# screen's AB with a right framebuffer of its own, AB on the bottom screen, DMA size 2 and 3, a
# framebuffer that fits for one row or for all 400/320, and a screenshot of the last frame, of the
# frame after it and of one far past it. Exit 0 for END, 3 for a STOP, 2 for a FAIL.
GK=$FIX/guards; rm -rf "$GK"; mkdir -p "$GK"
ngk=0; bgk=""
for kind in $(python3 tests/pica/make-capture-guards.py list); do
  case $kind in shot-last) sarg=3;; shot-end) sarg=4;; shot-past) sarg=9;; *) sarg="";; esac
  want=$(python3 tests/pica/make-capture-guards.py "$GK/$kind" "$kind")
  case $want in "pica: END "*) wrc=0;; "pica: STOP "*) wrc=3;; *) wrc=2;; esac
  set +e
  if [ -n "$sarg" ]; then
    "$PR" replay "$GK/$kind" "$sarg" "$GK/$kind-top.png" "$GK/$kind-bottom.png" >"$GK/$kind.got" 2>&1; grc=$?
  else
    "$PR" replay "$GK/$kind" >"$GK/$kind.got" 2>&1; grc=$?
  fi
  set -e
  if [ "$grc" -eq "$wrc" ] && [ "$(tail -n 1 "$GK/$kind.got")" = "$want" ] &&
     { [ "$kind" != shot-last ] || { [ -s "$GK/$kind-top.png" ] && [ -s "$GK/$kind-bottom.png" ]; }; }; then
    ngk=$((ngk + 1))
  else
    bgk="$bgk $kind"; echo "      $kind: exit $grc, want $wrc, last line [$(tail -n 1 "$GK/$kind.got")], want [$want]"
  fi
done
if [ "$ngk" -eq 31 ]; then
  echo "ok:   pica-replay's guards: place() at both ends, transfer overlap, FBINFO fields, row bounds, screenshot frame (31 recordings)"
else
  echo "FAIL: pica-replay guard recordings ($ngk of 31):$bgk"; fail=1
fi
# (2) Review 136: the PNG reader compares all 32 bits of the Adler-32 (the existing damaged file
# flips its last byte, this one its first).
genfix "$GK/png-base.png" python3 tests/pica/make-png.py "$GK/png-base.png" 4 4 336699FF CC9966FF
python3 tests/pica/corrupt-png.py "$GK/png-base.png" "$GK/png-adler-high.png" adler-high
set +e
"$PR" compare tests/pica/golden/clear-4x4.png "$GK/png-adler-high.png" 0 >"$GK/png-adler-high.txt" 2>&1; ahc=$?
set -e
if [ "$ahc" -eq 2 ] && grep -qx "pica-replay: FAIL $GK/png-adler-high.png: the Adler-32 checksum is missing or does not match" "$GK/png-adler-high.txt"; then
  echo "ok:   pica-replay refuses a PNG whose Adler-32 differs in its high half only"
else
  echo "FAIL: pica-replay read a PNG with a damaged high half of the Adler-32 (exit $ahc)"; fail=1
fi
# (3) Review 136: the check of this file's FAIL branches (round 065, item 4) saw only
# double-quoted file arguments. This one sees any two or more arguments of a `tail -N` (quoted
# or not) outside comments; its control lines must be seen, and the legal forms must not be.
t=tail
tail_multi() { grep -vE '^[[:space:]]*#' | sed -E 's/[0-9]*[<>]+&?[^ ]*//g' | grep -E 'tail -[0-9]+( +("[^"]*"|[^ "|;&<>()]+)){2,}'; }
tm_ok=1
for bad in "$t -2 \$a \$b" "$t -2 \"\$a\" \$b" "$t -2 \$a \"\$b\"" "$t -2 \"\$a\" \"\$b\"" "x; $t -3 a b; y"; do
  printf '%s\n' "$bad" | tail_multi >/dev/null || { tm_ok=0; echo "      not seen: $bad"; }
done
for good in "$t -2 \$a" "$t -n 2 \$a \$b" "x | $t -2" "$t -2 \"\$a\"; fail=1" "$t -2 \$a 2>&1" "# $t -2 a b"; do
  printf '%s\n' "$good" | tail_multi >/dev/null && { tm_ok=0; echo "      seen: $good"; }
done
if [ "$tm_ok" -eq 1 ] && ! tail_multi <tests/run.sh >/dev/null; then
  echo "ok:   no line of tests/run.sh has a multi-file 'tail -N' (quoted or not); the check sees both forms"
else
  echo "FAIL: tests/run.sh has a multi-file 'tail -N' (use tail -n N), or the check cannot see one"; fail=1
fi
# (4) Review 136, capture: the first and last byte of a page and of a 32-byte block of the linear
# heap (tests/guest/f_capture_heap_edge.c, tests/capture-heap-edge-check.py).
if [ -x "$FIX/guest/guest" ] && [ -e "$FIX/guest/f_capture_heap_edge.elf" ]; then
  rm -rf "$FIX/cap-he"
  set +e
  sh tools/run-guest.sh "$FIX/guest/f_capture_heap_edge.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 3 --capture "$FIX/cap-he" >"$FIX/guest-cap-he.txt" 2>&1; che=$?
  python3 tests/capture-heap-edge-check.py "$FIX/cap-he" >"$FIX/capture-heap-edge.txt" 2>&1
  set -e
  if [ "$che" -eq 4 ] && grep -qx 'CAPTURE HEAP EDGE: PASS 4 frames, the model equals the guest heap at 3 commands' "$FIX/capture-heap-edge.txt"; then
    echo "ok:   the capture records a change in the first or last byte of a page and of a block"
  else
    echo "FAIL: the capture of f_capture_heap_edge (exit $che):"; cat "$FIX/capture-heap-edge.txt"; fail=1
  fi
fi
# (5) Round 089, capture's write tracking (review 186): every writer of the linear heap reaches
# the recording - the program's own store into a page protected by a compare, FSFile Read's
# pread (a kernel write, no fault), a service's memcpy (CFG), a page committed after the
# tracking began, a second store after the page was protected again
# (tests/guest/f_capture_track.c, tests/capture-track-check.py); and a write to a page freed
# after a compare protected it still kills the process under --capture (c_capture_freed, run
# without --capture by the c_ loop above).
if [ -x "$FIX/guest/guest" ] && [ -e "$FIX/guest/f_capture_track.elf" ] && [ -e "$FIX/guest/c_capture_freed.elf" ]; then
  rm -rf "$FIX/cap-tr" "$FIX/cap-fr"
  set +e
  sh tools/run-guest.sh "$FIX/guest/f_capture_track.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 4 --capture "$FIX/cap-tr" >"$FIX/guest-cap-tr.txt" 2>&1; ctr=$?
  python3 tests/capture-track-check.py "$FIX/cap-tr" >"$FIX/capture-track.txt" 2>&1
  (ulimit -c 0; sh tools/run-guest.sh "$FIX/guest/c_capture_freed.elf" 30 "$FIX/guest/guest" --capture "$FIX/cap-fr" >"$FIX/guest-cap-fr.txt" 2>&1); cfr=$?
  set -e
  if [ "$ctr" -eq 4 ] && grep -aqx 'debug: PASS capture_track' "$FIX/guest-cap-tr.txt" &&
     grep -qx 'CAPTURE TRACK: PASS 5 frames, the model equals the guest heap at 4 commands' "$FIX/capture-track.txt"; then
    echo "ok:   the capture's write tracking records every writer of the linear heap (store, pread, service, new page)"
  else
    echo "FAIL: the capture of f_capture_track (exit $ctr):"; cat "$FIX/capture-track.txt"; tail -n 3 "$FIX/guest-cap-tr.txt"; fail=1
  fi
  if [ "$cfr" -eq 139 ] && grep -aq '^debug: VRAM read$' "$FIX/guest-cap-fr.txt" &&
     ! grep -aq '^debug: PASS\|^debug: FAIL\|^guest: STOP' "$FIX/guest-cap-fr.txt"; then
    echo "ok:   under --capture a write to a freed linear page still kills the process"
  else
    echo "FAIL: c_capture_freed under --capture was not killed (exit $cfr):"; tail -n 3 "$FIX/guest-cap-fr.txt"; fail=1
  fi
fi
# --- end of round 069 ---------------------------------------------------------------------------

# The overnight loop. An unattended session is only as safe as the gate that
# refuses its diff, so both scripts are exercised here instead of trusted: the
# whitelist says what it is, an exhausted whitelist is a normal stop rather than
# a silent no-op, and the guard refuses each thing a round may not spend.
NO_ROUNDS=$FIX/no-rounds
mkdir -p "$NO_ROUNDS"

# These check the *mechanism*, against a fixture whitelist, not the live queue: a
# drained queue is a legal state (the loop says so and stops), and a gate that needs
# a round to exist fails the day the work is finished.
printf 'round: 001\nscope: x\ncommit: y\n' >"$FIX/no-premise.md"
mkdir -p "$FIX/briefs-no-premise" "$FIX/briefs-bad-premise" "$FIX/briefs-ok-premise"
cp "$FIX/no-premise.md" "$FIX/briefs-no-premise/001-no-premise.md"
printf 'round: 001\npremise: exit 1\ncommit: y\n' >"$FIX/briefs-bad-premise/001-false-premise.md"
printf 'round: 001\npremise: true\ncommit: y\n' >"$FIX/briefs-ok-premise/001-true-premise.md"

expect 0 "overnight dry-run runs"                sh tools/overnight.sh --dry-run --briefs "$FIX/briefs-ok-premise"
case "$LAST_OUT" in
  *"would run round: "*"001-true-premise"*) echo "ok:   overnight names the whitelisted round" ;;
  *) echo "FAIL: overnight --dry-run did not name a whitelisted round"; fail=1 ;;
esac

# A brief is a claim about the queue and it rots: the first one shipped here said
# the .code payload was not ARM code, one day before a single ExHeader flag
# retired that. So a round must prove its own relevance before it may spawn, and
# a brief that cannot prove it is refused rather than trusted.

sh tools/overnight.sh --dry-run --briefs "$FIX/briefs-ok-premise" >"$FIX/dry.txt" 2>&1 || { echo "FAIL: overnight dry run failed"; fail=1; }
# The verdict is a property of the queue's current state, not of the loop: the last
# round of a queue brackets the defect it names, so every remaining premise becomes
# false together and "some premise is ok" would fail the day the queue is drained,
# which is not a defect either. So this asks only that the dry run *reports* the
# whitelisted round's premise; the three fixture briefs below own the classification.
if grep -Eq '^  premise   (ok|missing|FAILED) ' "$FIX/dry.txt"; then
  echo "ok:   overnight reports the whitelisted round's premise"
else
  echo "FAIL: overnight did not report the whitelisted round's premise"; fail=1
fi

sh tools/overnight.sh --dry-run --briefs "$FIX/briefs-no-premise" >"$FIX/dry2.txt" 2>&1 || true
if grep -q 'premise   missing' "$FIX/dry2.txt"; then
  echo "ok:   a brief with no premise is reported as missing"
else
  echo "FAIL: a brief with no premise was not flagged"; fail=1
fi

sh tools/overnight.sh --dry-run --briefs "$FIX/briefs-bad-premise" >"$FIX/dry3.txt" 2>&1 || true
if grep -q 'premise   FAILED' "$FIX/dry3.txt"; then
  echo "ok:   a brief whose premise no longer holds is refused"
else
  echo "FAIL: a failed premise was not flagged"; fail=1
fi

sh tools/overnight.sh --dry-run --briefs "$FIX/briefs-ok-premise" >"$FIX/dry4.txt" 2>&1 || true
if grep -q 'premise   ok' "$FIX/dry4.txt"; then
  echo "ok:   a holding premise passes without refusing the round"
else
  echo "FAIL: a holding premise did not pass"; fail=1
fi
expect 0 "overnight stops on an empty whitelist" sh tools/overnight.sh --dry-run --briefs "$NO_ROUNDS"
case "$LAST_OUT" in
  *"no rounds whitelisted"*) echo "ok:   an exhausted whitelist is a stop, not a failure" ;;
  *) echo "FAIL: overnight did not report an empty whitelist"; fail=1 ;;
esac

# The verdict must come from the answer, never from the instructions. The prompt
# itself lists "VERDICT: accept", "accept-with-fixes" and "reject" as the permitted
# answers, so a grep over the whole transcript reads the question and calls it the
# answer: the first live round was reported as an acceptance by a falsifier that
# had said nothing at all. These three fixtures are that failure, an answer, and a
# reviewer that hedged.
cat >"$FIX/falsifier-silent.json" <<'EOF'
[{"type": "message", "role": "user", "content": [{"type": "text", "text": "End with exactly one line: \"VERDICT: accept\", \"VERDICT: accept-with-fixes\", or \"VERDICT: reject\"."}]},
 {"type": "message", "role": "assistant", "content": [{"type": "text", "text": "Checking the first claim, then the second."}]}]
EOF
cat >"$FIX/falsifier-accept.json" <<'EOF'
[{"type": "message", "role": "user", "content": [{"type": "text", "text": "End with \"VERDICT: reject\" if it is false."}]},
 {"type": "message", "role": "assistant", "content": [{"type": "text", "text": "Re-measured the count.\n\nVERDICT: accept"}]}]
EOF
cat >"$FIX/falsifier-hedged.json" <<'EOF'
[{"type": "message", "role": "user", "content": [{"type": "text", "text": "One verdict line."}]},
 {"type": "message", "role": "assistant", "content": [{"type": "text", "text": "VERDICT: accept-with-fixes\n\nActually: VERDICT: reject"}]}]
EOF

expect 0 "verdict reads the answer, not the prompt" python3 tools/verdict.py "$FIX/falsifier-silent.json"
case "$LAST_OUT" in
  "VERDICT: none") echo "ok:   a silent falsifier is a refusal, not an acceptance" ;;
  *) echo "FAIL: a silent falsifier did not report none (got: $LAST_OUT)"; fail=1 ;;
esac
expect 0 "verdict reads an answer" python3 tools/verdict.py "$FIX/falsifier-accept.json"
case "$LAST_OUT" in
  "VERDICT: accept") echo "ok:   an answered verdict is reported" ;;
  *) echo "FAIL: an answered verdict was not reported (got: $LAST_OUT)"; fail=1 ;;
esac
expect 0 "verdict refuses a hedged answer" python3 tools/verdict.py "$FIX/falsifier-hedged.json"
case "$LAST_OUT" in
  "VERDICT: ambiguous") echo "ok:   two different verdicts are ambiguous, not the first one" ;;
  *) echo "FAIL: a hedged verdict was resolved by position (got: $LAST_OUT)"; fail=1 ;;
esac
printf 'not a transcript\n' >"$FIX/falsifier-broken.json"
expect 2 "verdict treats a broken transcript as a harness fault" python3 tools/verdict.py "$FIX/falsifier-broken.json"

# A dry run that says "nothing was created" must have created nothing: the first
# version wrote runs/<date>/ before it printed that line. Only checked when no
# evidence directory is present, so a real night run does not fail the gate.
if [ -d runs ]; then
  echo "skip  overnight creates no state on a dry run (runs/ already present)"
else
  sh tools/overnight.sh --dry-run >/dev/null 2>&1 || { echo "FAIL: overnight dry run failed"; fail=1; }
  if [ -e runs ]; then
    echo "FAIL: overnight --dry-run created runs/ while claiming it created nothing"; fail=1
  else
    echo "ok:   overnight --dry-run creates no state"
  fi
fi

# A round carries its review artifact: AGENTS.md section 8, checked by the guard
# because six rounds landed without one while the rule lived only in prose.
cat >"$FIX/d-good.diff" <<'EOF'
diff --git a/docs/rom-layout.md b/docs/rom-layout.md
--- a/docs/rom-layout.md
+++ b/docs/rom-layout.md
@@ -1,2 +1,3 @@
 intro
+a new line
diff --git a/docs/reviews/099-fixture.md b/docs/reviews/099-fixture.md
--- /dev/null
+++ b/docs/reviews/099-fixture.md
@@ -0,0 +1 @@
+# 099 - fixture
EOF
cat >"$FIX/d-no-review.diff" <<'EOF'
diff --git a/romtool/src/romtool.cpp b/romtool/src/romtool.cpp
--- a/romtool/src/romtool.cpp
+++ b/romtool/src/romtool.cpp
@@ -1,2 +1,3 @@
 int main() {
+  return 0;
 }
EOF
cat >"$FIX/d-data.diff" <<'EOF'
diff --git a/assets/kokiri.zar b/assets/kokiri.zar
--- /dev/null
+++ b/assets/kokiri.zar
@@ -0,0 +1 @@
+not really
EOF
cat >"$FIX/d-iface.diff" <<'EOF'
diff --git a/runtime/guest/guest.h b/runtime/guest/guest.h
--- a/runtime/guest/guest.h
+++ b/runtime/guest/guest.h
@@ -1,2 +1,2 @@
-bool guest_range_ok(uint32_t addr, uint32_t len);
+bool guest_range_ok(uint32_t addr, uint32_t len, int prot);
EOF
# The other direction: a header inside runtime/hle is internal. The guard may refuse this
# diff for other reasons (it carries no review artifact), but not as an interface change.
cat >"$FIX/d-hle-header.diff" <<'EOF'
diff --git a/runtime/hle/handles.h b/runtime/hle/handles.h
--- a/runtime/hle/handles.h
+++ b/runtime/hle/handles.h
@@ -1,2 +1,2 @@
-uint32_t handle_create(int kind);
+uint32_t handle_create(ObjKind kind);
EOF
cat >"$FIX/d-authority.diff" <<'EOF'
diff --git a/AGENTS.md b/AGENTS.md
--- a/AGENTS.md
+++ b/AGENTS.md
@@ -1,2 +1,2 @@
-# AGENTS.md
+# AGENTS.md (edited at 03:00)
EOF
cat >"$FIX/d-status.diff" <<'EOF'
diff --git a/ROADMAP.md b/ROADMAP.md
--- a/ROADMAP.md
+++ b/ROADMAP.md
@@ -1,2 +1,2 @@
-| **P1** | | blocked on P0.5 |
+| **P1** | | done |
EOF
{
  printf 'diff --git a/docs/big.md b/docs/big.md\n'
  printf -- '--- a/docs/big.md\n+++ b/docs/big.md\n@@ -0,0 +1,401 @@\n'
  i=0
  while [ "$i" -lt 401 ]; do printf '+line %s\n' "$i"; i=$((i + 1)); done
} >"$FIX/d-big.diff"
: >"$FIX/d-empty.diff"

expect 0 "guard-autonomy accepts a small docs change" sh tools/guard-autonomy.sh --diff-file "$FIX/d-good.diff"
case "$LAST_OUT" in
  *"GUARD-AUTONOMY: ok"*) echo "ok:   guard-autonomy states a usable verdict" ;;
  *) echo "FAIL: guard-autonomy printed no verdict"; fail=1 ;;
esac
expect 1 "guard-autonomy refuses game data"      sh tools/guard-autonomy.sh --diff-file "$FIX/d-data.diff"
expect 1 "guard-autonomy refuses the public runtime header" sh tools/guard-autonomy.sh --diff-file "$FIX/d-iface.diff"
if sh tools/guard-autonomy.sh --diff-file "$FIX/d-hle-header.diff" 2>&1 | grep -q 'public runtime interface'; then
  echo "FAIL: guard-autonomy treats an internal HLE header as the public interface"; fail=1
else
  echo "ok:   guard-autonomy lets a round change an internal HLE header"
fi
expect 1 "guard-autonomy refuses authority files" sh tools/guard-autonomy.sh --diff-file "$FIX/d-authority.diff"
expect 1 "guard-autonomy refuses a status line with no review" sh tools/guard-autonomy.sh --diff-file "$FIX/d-status.diff"
expect 1 "guard-autonomy refuses an oversized round" sh tools/guard-autonomy.sh --diff-file "$FIX/d-big.diff"
expect 1 "guard-autonomy refuses an empty diff"  sh tools/guard-autonomy.sh --diff-file "$FIX/d-empty.diff"

# A binary can enter a round *after* the guard has approved it: the falsifier runs
# with tool access, and its python runs wrote a __pycache__/*.pyc into one worktree,
# which the commit then swept in. The driver re-runs the guard before committing;
# this is the check that the guard refuses that diff at all.
cat >"$FIX/d-binary.diff" <<'EOF'
diff --git a/tests/fixtures/__pycache__/make_fixture.cpython-314.pyc b/tests/fixtures/__pycache__/make_fixture.cpython-314.pyc
new file mode 100644
index 0000000..1b2c3d4
Binary files /dev/null and b/tests/fixtures/__pycache__/make_fixture.cpython-314.pyc differ
EOF
expect 1 "guard-autonomy refuses a binary change" sh tools/guard-autonomy.sh --diff-file "$FIX/d-binary.diff"
expect 1 "guard-autonomy refuses a round with no review artifact" sh tools/guard-autonomy.sh --diff-file "$FIX/d-no-review.diff"

verdict=1
[ "$fail" -eq 0 ] && echo "ROMTOOL TESTS: PASS" || { echo "ROMTOOL TESTS: FAIL"; exit 1; }
