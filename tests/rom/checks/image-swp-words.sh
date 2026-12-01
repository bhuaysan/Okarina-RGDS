# Round 160 (ROADMAP item 116): the image holds no SWP or SWPB word, so the kernel's SWP emulation
# (the RG DS runs with abi.swp=1, PLAN.md "Device") never runs for the game, and
# runtime/guest/patch.cpp rightly rewrites only svc, the thread-register read and the CP15 barriers.
# Every word of code.elf's executable segments is counted, as patch.cpp scans them (no list of
# "all code" exists, so a data word of the same shape counts too).
#
# SWP, SWPB A1 (ARM ARM DDI 0406C A8.8.229; the synchronization primitives table A5.2.10, bit 22 = B):
#   cond 0001 0B00 Rn Rt 0000 1001 Rt2  ->  (w & 0x0FB00FF0) == 0x01000090, cond != 1111
# docs/assumptions.md row A32 holds the llvm-mc check of that reading: swp e1020091, swpb e1420091,
# and e1200090 (op 0010) is no swap; the check tests its own mask against those three first.
# The CP15 barriers (mcr p15,0,Rt,c7,c10,4|5) are counted with patch.cpp's own mask; the image's
# count is patch.cpp's `barrier=` of every guest log.
# ASSUMPTION: the game executes no SWP/SWPB; flips if this check counts one or tools/device-profile.sh
# shows emulation-faults above 0 a VBlank (the only other emulated forms, the barriers, are rewritten).
# Offsets and counts only, never bytes (AGENTS.md §1).
# expect: image exec words 992874: swp 0 swpb 0; cp15 barriers 61 (patch.cpp rewrites them)
[ -f "$ELF" ] || { echo "skip no code.elf at $ELF"; exit 0; }
python3 - "$ELF" <<'EOF'
import struct, sys
SWP_MASK, SWP_BITS = 0x0FB00FF0, 0x01000090
is_swp = lambda w: w >> 28 != 0xF and (w & SWP_MASK) == SWP_BITS
# the mask against row A32's words: swp and swpb are swaps, op 0010 is not
if not (is_swp(0xE1020091) and is_swp(0xE1420091) and not is_swp(0xE1200090)):
    print("the SWP mask disagrees with docs/assumptions.md row A32"); sys.exit(1)
d = open(sys.argv[1], "rb").read()
phoff, = struct.unpack_from("<I", d, 28)
phentsize, phnum = struct.unpack_from("<HH", d, 42)
words = swp = swpb = barriers = 0
where = []
for i in range(phnum):
    p_type, off, vaddr, _, filesz, _, flags, _ = struct.unpack_from("<8I", d, phoff + i * phentsize)
    if p_type != 1 or not flags & 1:  # PT_LOAD with PF_X
        continue
    for k, (w,) in enumerate(struct.iter_unpack("<I", d[off:off + filesz - filesz % 4])):
        words += 1
        if is_swp(w):
            if w & 0x00400000: swpb += 1
            else: swp += 1
            where.append(vaddr + 4 * k)
        elif w >> 28 != 0xF and (w & 0x0FFF0FDF) == 0x0E070F9A:  # patch.cpp's barrier mask
            barriers += 1
for a in where[:20]:
    print(f"swap-shaped word at 0x{a:08x}")
print(f"image exec words {words}: swp {swp} swpb {swpb}; cp15 barriers {barriers} (patch.cpp rewrites them)")
EOF
