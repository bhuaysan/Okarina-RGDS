// Thumb-1 decoder in chapter A6.2's order. A6.1's prefix space is removed first: a 32-bit
// first halfword read as two 16-bit instructions is the quiet failure this file exists to
// prevent. DDI 0406C only (AGENTS.md §0).
#include "thumb.h"

namespace recomp {
namespace thumb {
namespace {
// Sign-extend `bits` bits; A6.2.15/A6.2.16 add the result, scaled, to address + 4.
int32_t sext(uint32_t v, int bits) {
  const int32_t m = 1 << (bits - 1); return (int32_t(v) ^ m) - m;
}
Status refuse(TDecoded* out, Status status, const char* reason) {
  out->status = status; out->reason = reason; return status;
}
// A6.2.7 and A6.2.9: same four mnemonics off the same L/B bits; only the offset differs.
Status ld_st(TDecoded* out, uint32_t h, bool load, bool byte, uint8_t flags, uint32_t off) {
  out->form = TForm::load_store; out->offset = off; out->rd = uint8_t(h & 7u);
  out->rn = uint8_t((h >> 3) & 7u);
  out->mnemonic = byte ? (load ? "LDRB" : "STRB") : (load ? "LDR" : "STR");
  out->ls_flags = uint8_t((load ? kLoadBit : 0) | (byte ? kByteBit : 0) | flags);
  return out->status;
}
}  // namespace
Status decode(uint16_t half, TDecoded* out) {
  *out = TDecoded{};
  const uint32_t h = half, rd3 = h & 7u, rs3 = (h >> 3) & 7u;

  // A6.1: 16-bit encodings never begin 11101/11110/11111; those start a 32-bit encoding
  // (0xE800-0xFFFF) whose second halfword — never read here — picks the real form. Thumb-2
  // is outside ARMv6K anyway (`PLAN.md` §4.2).
  if ((h >> 11) >= 0x1du)
    return refuse(out, Status::unsupported,
                  "32-bit Thumb-2 encoding: the second halfword decides B.W/BL/BLX vs a"
                  " 32-bit load/store, and this decoder does not read it (A6.1)");

  switch (h >> 13) {
    case 0:
      // A6.2.2 needs bits[12:11] = 11; ASR is 10, so bit 12 alone would misread `asr`.
      if ((h & 0x1800u) == 0x1800u) {  // 00011: A6.2.2 add/subtract
        const bool imm = ((h >> 10) & 1u) != 0, sub = ((h >> 9) & 1u) != 0;
        out->form = TForm::add_sub; out->mnemonic = sub ? "SUB" : "ADD";
        out->rd = uint8_t(rd3); out->rn = uint8_t(rs3);
        if (imm) out->imm = (h >> 6) & 7u; else out->rm = uint8_t((h >> 6) & 7u);
        return out->status;
      }
      // A6.2.1 move shifted register: bits[11:10] order the shifts, and LSR/ASR #0 mean 32.
      {
        const uint32_t op = (h >> 11) & 3u, amount = (h >> 6) & 0x1fu;
        out->form = TForm::shift_imm; out->shift = Shift(op);
        out->mnemonic = op == 0 ? "LSL" : op == 1 ? "LSR" : "ASR";
        out->shift_imm = uint8_t(op != 0 && amount == 0 ? 32u : amount);
        out->rd = uint8_t(rd3); out->rm = uint8_t(rs3);
        return out->status;
      }
    case 1: {  // 001: A6.2.3 move/compare/add/subtract immediate
      const uint32_t op = (h >> 11) & 3u;
      out->form = TForm::imm8; out->set_flags = op == 1;
      out->mnemonic = op == 0 ? "MOV" : op == 1 ? "CMP" : op == 2 ? "ADD" : "SUB";
      out->rd = uint8_t((h >> 8) & 7u); out->imm = h & 0xffu;
      return out->status;
    }
    case 2:
      if ((h >> 10) == 0x10u) {  // 010000: A6.2.4 ALU operations
        const uint32_t op = (h >> 6) & 0xfu;
        // Only the compares, which always write flags; the other rows' flag-write is not
        // settled here, so they are a named gap rather than a guess.
        if (op != 0x8u && op != 0xau && op != 0xbu)
          return refuse(out, Status::unsupported,
                        "ALU operation other than TST/CMP/CMN: shift-by-register, ADC/SBC,"
                        " ROR, MUL, logical ops (A6.2.4)");
        out->form = TForm::alu; out->set_flags = true;
        out->mnemonic = op == 0x8u ? "TST" : op == 0xau ? "CMP" : "CMN";
        out->rd = uint8_t(rd3); out->rm = uint8_t(rs3);  // Rdn op= Rs, flags always written
        return out->status;
      }
      if ((h >> 10) == 0x11u) {  // 010001: A6.2.5 high registers, BX/BLX
        const uint32_t op = (h >> 8) & 3u, rm = (((h >> 6) & 1u) << 3) | rs3;  // H2
        if (op == 3u) {
          if (rd3 != 0)  // the encoding fixes Rd = 000; nothing else is decoded below
            return refuse(out, Status::unsupported, "BX/BLX with a non-zero Rd field (A6.2.5)");
          out->form = TForm::branch_exchange; out->rm = uint8_t(rm);
          out->mnemonic = (h & 0x80u) ? "BLX" : "BX";  // bit 7: link, and switch state
          return out->status;
        }
        out->form = TForm::hi_reg; out->set_flags = op == 1; out->rm = uint8_t(rm);
        out->mnemonic = op == 0 ? "ADD" : op == 1 ? "CMP" : "MOV";
        out->rd = uint8_t((((h >> 7) & 1u) << 3) | rd3);  // H1 extends Rd, H2 extended Rm
        return out->status;
      }
      if ((h >> 11) == 0x9u) {  // 01001: A6.2.6 PC-relative load
        out->form = TForm::pc_load; out->mnemonic = "LDR"; out->rn = 15;
        out->rd = uint8_t((h >> 8) & 7u); out->offset = (h & 0xffu) * 4u;  // [pc, #imm8*4]
        out->ls_flags = uint8_t(kLoadBit | kAddBit | kPreBit);
        return out->status;
      }
      // 0101: A6.2.7 register offset, or A6.2.8 when bit 9 is set.
      if (h & 0x0200u)
        return refuse(out, Status::unsupported,
                      "load/store sign-extended byte/halfword: LDRH/STRH/LDRSB/LDRSH with"
                      " a register offset (A6.2.8)");
      ld_st(out, h, ((h >> 11) & 1u) != 0, ((h >> 10) & 1u) != 0, 0, 0);
      out->rm = uint8_t((h >> 6) & 7u);  // Ro: the offset register, so `offset` stays 0
      return out->status;
    case 3: {  // 011: A6.2.9 load/store with immediate offset
      const bool byte = ((h >> 12) & 1u) != 0, load = ((h >> 11) & 1u) != 0;
      const uint32_t imm5 = (h >> 6) & 0x1fu;  // words scale by 4, bytes by 1
      return ld_st(out, h, load, byte, uint8_t(kAddBit | kPreBit), byte ? imm5 : imm5 * 4u);
    }
    case 4:  // 100: A6.2.10 halfword, A6.2.11 stack-pointer-relative
      return refuse(out, Status::unsupported,
                    (h & 0x1000u) ? "load/store stack-pointer-relative (A6.2.11)"
                                  : "load/store halfword, immediate offset (A6.2.10)");
    case 5:
      if (!(h & 0x1000u))  // 1010: A6.2.12 load address
        return refuse(out, Status::unsupported, "load address: ADD Rd, {pc,sp}, #imm8*4 (A6.2.12)");
      // 1011 L 10: A6.2.14. Bit 11 is L, so mask bits[10:9] only — masking bit 11 too
      // would send every POP to the refusal below.
      if ((h & 0x0600u) == 0x0400u) {
        const bool pop = ((h >> 11) & 1u) != 0, extra = ((h >> 8) & 1u) != 0;
        out->form = TForm::push_pop; out->mnemonic = pop ? "POP" : "PUSH";
        out->reg_list = uint16_t((h & 0xffu) | (extra ? (pop ? 0x8000u : 0x4000u) : 0u));
        out->list_pc = pop && extra; out->list_lr = !pop && extra;  // P: pc, M: lr
        return out->status;
      }
      return refuse(out, Status::unsupported,
                    "1011 space other than PUSH/POP: add offset to SP (A6.2.13), and the"
                    " ARMv7 additions CBZ/CBNZ, extend, REV, IT/hints, CPS, BKPT");
    case 6: {
      if (!(h & 0x1000u))  // 1100: A6.2 block transfer
        return refuse(out, Status::unsupported, "LDMIA/STMIA (A6.2, load/store multiple)");
      const uint32_t cond = (h >> 8) & 0xfu;  // 1101: A6.2.15 conditional branch
      if (cond == 0xeu)  // A6.2.15: no branch takes cond 1110, so the word is undefined
        return refuse(out, Status::unallocated, "UDF: cond 1110 is permanently undefined");
      if (cond == 0xfu)
        return refuse(out, Status::unsupported, "SVC: cond 1111 does not branch (A6.2.15)");
      out->form = TForm::branch_cond; out->mnemonic = "B"; out->cond = uint8_t(cond);
      out->branch_offset = sext(h & 0xffu, 8) * 2;  // soffset8:'0', from address + 4
      return out->status;
    }
    case 7:  // 11100: A6.2.16 unconditional branch; the prefixes returned above
      out->form = TForm::branch; out->mnemonic = "B";  // offset11:'0', from address + 4
      out->branch_offset = sext(h & 0x7ffu, 11) * 2;
      return out->status;
  }
  // A6.2's rows cover every bits[15:13]; fail loudly if a row is ever dropped, not `ok`.
  return refuse(out, Status::unsupported, "internal: no A6.2 row matched the halfword");
}
}  // namespace thumb
}  // namespace recomp
