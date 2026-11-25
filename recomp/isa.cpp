// ARM-mode decoder, first slice. One decision tree in the ARM ARM's own order: Table A5-1
// splits on bits[31:25,4], then each space's table splits on the fields it names. Order is
// load-bearing (the first row that matches a word is that word's instruction), so each
// refusal names the space the word actually fell into. DDI 0406C only (AGENTS.md §0).
#include "isa.h"
namespace recomp {
namespace {
// A8.8.18 B / A8.8.25 BL: imm32 = SignExtend(imm24:'00', 32), relative to pc+8.
int32_t branch_offset(uint32_t word) {
  int32_t imm = int32_t(word & 0xffffffu);
  if (imm & 0x800000) imm -= 0x1000000;
  return imm * 4;
}
// A5.2.4 ARMExpandImm_C: ROR(ZeroExtend(imm12<7:0>, 32), 2 * UInt(imm12<11:8>)).
uint32_t expand_imm(uint32_t imm12) {
  const uint32_t rot = 2 * ((imm12 >> 8) & 0xfu);
  const uint32_t byte = imm12 & 0xffu;
  return rot == 0 ? byte : (byte >> rot) | (byte << (32 - rot));
}
// A5.2.1 Table A5-3 and A5.2.3 Table A5-5 share one opcode order: bits[24:21].
const char* const kDataProc[] = {"AND", "EOR", "SUB", "RSB", "ADD", "ADC", "SBC",
                                 "RSC", "TST", "TEQ", "CMP", "CMN", "ORR", "MOV",
                                 "BIC", "MVN"};
Status refuse(Decoded* out, Status status, const char* reason) {
  out->status = status;
  out->reason = reason;
  return status;
}
}  // namespace
Status decode(uint32_t word, Decoded* out) {
  *out = Decoded{};
  out->word = word;
  out->cond = uint8_t(word >> 28);
  const uint32_t space = (word >> 25) & 7u;     // bits[27:25], Table A5-1
  const bool is_imm = (word >> 25) & 1u;        // bit 25: I in A5.2, A in A5.3
  const uint32_t opcode = (word >> 21) & 0xfu;  // bits[24:21], Tables A5-3/A5-5
  const bool s = ((word >> 20) & 1u) != 0;      // bit 20
  const uint32_t sel = (word >> 4) & 0xfu;      // bits[7:4], the A5.2 sub-table key
  // A5.1.1: cond == 1111 selects the unconditional space of A5.7, not any table below.
  if (out->cond == 0xf) {
    if (space == 5)
      return refuse(out, Status::unsupported, "BLX (immediate), unconditional space (A5.7)");
    return refuse(out, Status::unsupported,
                  "unconditional instruction space: PLD, SRS, RFE, coprocessor, NEON (A5.7)");
  }
  // A5.5 Table A5-21: space 101 is B (bit 24 clear) or BL (set); imm24:00 added to pc+8.
  if (space == 5) {
    const bool link = ((word >> 24) & 1u) != 0;
    out->form = link ? Form::branch_link : Form::branch;
    out->mnemonic = link ? "BL" : "B";
    out->branch_offset = branch_offset(word);
    return out->status;
  }
  // A5.3 Table A5-15: space 010, or 011 with bit 4 clear, is a single data transfer (011
  // with bit 4 set is A5.4 media). Bit 25 (A) set is a register-specified offset.
  if (space == 2 || (space == 3 && !(word & (1u << 4)))) {
    if (is_imm)
      return refuse(out, Status::unsupported, "register-specified load/store offset (A5.3)");
    const bool pre = ((word >> 24) & 1u) != 0, add = ((word >> 23) & 1u) != 0;
    const bool byte = ((word >> 22) & 1u) != 0, w = ((word >> 21) & 1u) != 0;
    const bool load = ((word >> 20) & 1u) != 0;
    // Table A5-15: P == 0 && W == 1 is the unprivileged form (LDRT/STRT), which bypasses
    // the user-mode check; "post-indexed" would hide the difference that matters.
    if (!pre && w)
      return refuse(out, Status::unsupported, "unprivileged load/store: LDRT/STRT (A5.3)");
    out->form = Form::load_store;
    out->mnemonic = byte ? (load ? "LDRB" : "STRB") : (load ? "LDR" : "STR");
    // A5.3 names Rt; Rn == 1111 is LDR (literal) under the same encoding (A8.8.65).
    out->rd = uint8_t((word >> 12) & 0xfu);
    out->rn = uint8_t((word >> 16) & 0xfu);
    out->offset = word & 0xfffu;
    out->ls_flags = uint8_t((load ? kLoadBit : 0) | (byte ? kByteBit : 0) |
                            (add ? kAddBit : 0) | (pre ? kPreBit : 0) |
                            ((!pre || w) ? kWbackBit : 0));
    return out->status;
  }
  if (space == 3) return refuse(out, Status::unsupported, "media instructions (A5.4)");
  if (space == 4) return refuse(out, Status::unsupported, "block data transfer: LDM/STM (A5.5)");
  if (space >= 6) return refuse(out, Status::unsupported, "coprocessor instructions, SVC (A5.6)");
  // A5.2: Table A5-2 splits on bit 25 (I), bits[24:21] with bit 20 (S), and bits[7:4].
  // op2 == 1001 is multiply (bits[27:22] clear, A5.2.5) or sync primitives (A5.2.10).
  if (!is_imm && sel == 0x9) {
    if ((word & 0x0fc00000u) == 0)
      return refuse(out, Status::unsupported, "multiply and multiply-accumulate (A5.2.5)");
    if ((word & 0x0f000000u) == 0x01000000u) {
      // A5.2.10 Table A5-12: `op` is bits[23:20] and bit 22 is inside it as B, so SWP is
      // 0000 and SWPB is 0100. Reading bit 21 (0010) as the byte flag inverts both answers
      // at once: it refuses SWPB, a real instruction, and reports an encoding the table
      // leaves UNDEFINED as if it were a swap.
      const uint32_t prim = (word >> 20) & 0xfu;  // Table A5-12 `op`
      if (prim == 0x0) return refuse(out, Status::unsupported, "swap: SWP (A5.2.10)");
      if (prim == 0x4) return refuse(out, Status::unsupported, "swap byte: SWPB (A5.2.10)");
      if (prim >= 0x8) return refuse(out, Status::unsupported, "LDREX/STREX (A5.2.10)");
      // A5.2.10: "Other encodings in this space are UNDEFINED." 0001-0011 and 0101-0111
      // have no instruction, so this refusal is a fact about the word, not our gap.
      return refuse(out, Status::unallocated,
                    "no synchronization primitive at this op value: the space leaves the"
                    " encoding UNDEFINED (A5.2.10, Table A5-12)");
    }
    return refuse(out, Status::unsupported, "halfword multiply, other A5.2 op2 == 1001 rows");
  }
  // A5.2.8: op2 == 1011 or 11x1 is extra load/store (halfword, signed, doubleword).
  if (!is_imm && (sel == 0xb || sel == 0xd || sel == 0xf))
    return refuse(out, Status::unsupported, "extra load/store: LDRH/LDRSB/LDRSH/LDRD (A5.2.8)");
  // Table A5-3 sends opcodes 8-11 with S clear back to Table A5-2 (op1 = 10xx0). ORR/MOV/
  // BIC/MVN are 12-15; TST/TEQ/CMP/CMN always have S set, so neither lands here.
  if (!is_imm && opcode >= 8 && opcode <= 11 && !s) {
    if ((word & 0x0ffffff0u) == 0x012fff10u) {  // A8.8.27 encoding A1
      out->form = Form::branch_exchange;
      out->mnemonic = "BX";
      out->rm = uint8_t(word & 0xfu);
      return out->status;
    }
    if ((word & 0x0ffffff0u) == 0x012fff30u)
      return refuse(out, Status::unsupported, "BLX (register) (A5.2.12)");
    return refuse(out, Status::unsupported, "miscellaneous space: MRS/MSR/CLZ/BKPT/BXJ (A5.2.12)");
  }
  // A5.2.11: with bit 25 set that range is MOVW/MOVT (ARMv6T2, absent from ARMv6K) and hints.
  if (is_imm && opcode >= 8 && opcode <= 11 && !s) {
    if (opcode == 8 || opcode == 10)
      return refuse(out, Status::unsupported, "MOVW/MOVT: ARMv6T2, not ARMv6K (A5.2)");
    return refuse(out, Status::unsupported, "MSR (immediate) and hints (A5.2.11)");
  }
  // A5.2.2: bit 4 set means the shift amount comes from a register.
  if (!is_imm && (word & (1u << 4)))
    return refuse(out, Status::unsupported, "register-specified shift (A5.2.2)");

  out->set_flags = s;
  out->rd = uint8_t((word >> 12) & 0xfu);
  out->rn = uint8_t((word >> 16) & 0xfu);
  out->mnemonic = kDataProc[opcode];
  if (is_imm) {
    out->form = Form::data_proc_imm;       // A5.2.3
    out->imm = expand_imm(word & 0xfffu);  // A5.2.4
  } else {
    out->form = Form::data_proc_reg;  // A5.2.1
    out->rm = uint8_t(word & 0xfu);
    out->shift = Shift((word >> 5) & 3u);
    out->shift_imm = uint8_t((word >> 7) & 0x1fu);
  }
  return out->status;
}
}  // namespace recomp
