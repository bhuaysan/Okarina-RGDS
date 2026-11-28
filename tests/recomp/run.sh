#!/bin/sh
# tests/recomp: the frozen recompiler (docs/recompiler.md): romtool cfg, the ARM/Thumb/VFP decoders, the qemu differential.
# Run by tests/run.sh, or alone: sh tests/recomp/run.sh
. "$(dirname "$0")/../lib.sh"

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
# Seen from outside, not through `strings`: a Release build merges the literal's tail with
# another string, so the text is not in the binary whole (review 197 N9). A qemu-arm in front
# of PATH records the arguments the harness really passes, then runs the real one.
QSPY=$FIX/qemu-spy; rm -rf "$QSPY"; mkdir -p "$QSPY"
REALQ=$(command -v qemu-arm || true)
printf '#!/bin/sh\necho "$1 $2" >>"%s/args"\nexec "%s" "$@"\n' "$QSPY" "$REALQ" >"$QSPY/qemu-arm"
chmod +x "$QSPY/qemu-arm"
PATH="$QSPY:$PATH" "$DIFF" >/dev/null 2>&1 || true
if [ -s "$QSPY/args" ] && [ "$(sort -u "$QSPY/args")" = "-cpu arm11mpcore" ]; then
  echo "ok:   the oracle invocation is pinned to -cpu arm11mpcore"
else
  echo "FAIL: the oracle was not always invoked with -cpu arm11mpcore: $(sort -u "$QSPY/args" 2>/dev/null | head -n 3)"; fail=1
fi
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

area_done recomp
