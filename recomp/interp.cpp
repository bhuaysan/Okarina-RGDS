// The block interpreter. Each rule cites its ARM ARM section: a wrong carry or a wrong
// zero-amount shift is invisible in review and shows up only as a register file that
// disagrees with the oracle (recomp/diff_test.cpp).
#include "interp.h"

namespace recomp {
namespace {

// A8.3 Table A8-1. cond == 1111 is not a data-processing condition (the decoder refuses that
// space), so only 1110 needs the early exit.
bool cond_passed(const State& s, uint8_t cond) {
  if (cond >= 0xe) return true;
  const bool f[4] = {s.n, s.z, s.c, s.v};  // N, Z, C, V
  switch (cond >> 1) {
    case 0: return f[1];                   // EQ
    case 1: return f[2];                   // CS
    case 2: return f[0];                   // MI
    case 3: return f[3];                   // VS
    case 4: return f[2] && !f[1];          // HI
    case 5: return f[0] == f[3];           // GE
    case 6: return !f[1] && f[0] == f[3];  // GT
    default: return f[1] || f[0] != f[3];  // LE
  }
}

struct Shifted { uint32_t value; bool carry; };

// A5.2.1 Table A5-4: a zero amount is not "no shift" for LSR/ASR/ROR — it is #32, #32 and RRX.
// Only LSL #0 leaves the carry untouched.
Shifted shift_by(uint32_t v, uint8_t type, uint8_t n, bool c_in) {
  switch (type) {
    case kLsl: return n == 0 ? Shifted{v, c_in} : Shifted{v << n, ((v >> (32 - n)) & 1u) != 0};
    case kLsr: return n == 0 ? Shifted{0, ((v >> 31) & 1u) != 0}
                             : Shifted{v >> n, ((v >> (n - 1)) & 1u) != 0};
    case kAsr:
      if (n == 0) {
        const bool sign = ((v >> 31) & 1u) != 0;
        return Shifted{sign ? 0xffffffffu : 0u, sign};
      }
      return Shifted{uint32_t(int32_t(v) >> n), ((v >> (n - 1)) & 1u) != 0};
    default:  // kRor, where #0 is RRX
      if (n == 0) return Shifted{((c_in ? 1u : 0u) << 31) | (v >> 1), (v & 1u) != 0};
      return Shifted{(v >> n) | (v << (32 - n)), ((v >> (n - 1)) & 1u) != 0};
  }
}

// A5.2.1, the pseudocode ADD..RSC share: subtraction is addition of the complement with
// carry-in set, which is why C means "no borrow" and V falls out of the same addition.
struct AddResult { uint32_t result; bool carry, overflow; };
AddResult add_with_carry(uint32_t x, uint32_t y, bool c_in) {
  const uint64_t wide = uint64_t(x) + uint64_t(y) + (c_in ? 1u : 0u);
  const uint32_t result = uint32_t(wide);
  return {result, (wide >> 32) != 0, ((~(x ^ y) & (x ^ result)) >> 31) != 0};
}

}  // namespace

RunResult run_block(State* state, const uint32_t* words, size_t count, uint32_t base) {
  RunResult out;
  auto refuse = [&out, words](size_t i, const char* reason) {
    out.outcome = Outcome::refused;
    out.reason = reason;
    out.index = i;
    out.word = words[i];
    return out;
  };
  for (size_t i = 0; i < count; ++i) {
    const uint32_t pc = base + uint32_t(4 * i);
    state->r[15] = pc + 8;  // A5.2.1/A5.2.3: the pc a shifter operand reads is this + 8
    Decoded d;
    // Decode before the condition is tested: a word we cannot decode is refused even when it
    // would not have run, because "the condition was false" is not something to assume.
    if (decode(words[i], &d) != Status::ok) return refuse(i, d.reason);
    if (!cond_passed(*state, d.cond)) continue;  // A8.3: no register, no flag, no access

    switch (d.form) {
      case Form::branch:
      case Form::branch_link:
      case Form::branch_exchange:
        return refuse(i, "branch: a straight-line block contains none");
      case Form::load_store: {
        uint32_t address = d.rn == 15 ? pc + 8 : state->r[d.rn];  // LDR (literal), A8.8.66
        if (d.ls_flags & kAddBit) address += d.offset; else address -= d.offset;
        if (!(d.ls_flags & kPreBit)) address = state->r[d.rn];     // post-indexed: base first
        const uint32_t size = (d.ls_flags & kByteBit) ? 1u : 4u;
        // STR/STRB of pc is legal and implementation-defined (pc+8 or pc+12): refuse it rather
        // than pick one and have the oracle agree by accident. A load into pc ends a block.
        if (d.rd == 15) return refuse(i, "pc as the load/store register");
        if (address < kWindowBase || address - kWindowBase > kWindowSize - size) {
          out.outcome = Outcome::fault;
          out.reason = "data access outside the window";
          out.index = i;
          out.word = words[i];
          out.address = address;
          return out;
        }
        uint8_t* const host = state->mem + (address - kWindowBase);
        // ARMv6 allows unaligned access with SCTLR.A == 0 and, unlike ARMv5's rotated read,
        // accesses the bytes at the address (A3.2.1).
        if (d.ls_flags & kLoadBit) {
          uint32_t value = 0;
          for (uint32_t b = 0; b < size; ++b) value |= uint32_t(host[b]) << (8 * b);
          state->r[d.rd] = value;
        } else {
          for (uint32_t b = 0; b < size; ++b) host[b] = uint8_t(state->r[d.rd] >> (8 * b));
        }
        // A5.3: writeback is W, and it happens after the access whether indexed or not.
        if (d.ls_flags & kWbackBit) state->r[d.rn] += (d.ls_flags & kAddBit) ? d.offset : 0u - d.offset;
        break;
      }
      case Form::data_proc_reg:
      case Form::data_proc_imm: {
        Shifted op2;
        if (d.form == Form::data_proc_reg) {
          op2 = shift_by(state->r[d.rm], d.shift, d.shift_imm, state->c);
        } else {
          // A5.2.4 ARMExpandImm_C: with rotate_imm == 0 the carry out is C unchanged, else it is
          // imm8<7>. `Decoded` carries the expanded value but not the carry, so the rotate field
          // is read from the decoded word rather than guessed.
          const uint32_t rotate = (d.word >> 8) & 0xfu;
          op2 = {d.imm, rotate == 0 ? state->c : ((d.word >> 7) & 1u) != 0};
        }
        const uint32_t rn = state->r[d.rn];
        const uint32_t opcode = (d.word >> 21) & 0xfu;  // Table A5-3/A5-5 order
        uint32_t result = 0;
        bool carry = op2.carry, overflow = state->v;
        switch (opcode) {
          case 0x0: case 0x8: result = rn & op2.value; break;  // AND, TST
          case 0x1: case 0x9: result = rn ^ op2.value; break;  // EOR, TEQ
          case 0xc: result = rn | op2.value; break;            // ORR
          case 0xd: result = op2.value; break;                 // MOV
          case 0xe: result = rn & ~op2.value; break;           // BIC
          case 0xf: result = ~op2.value; break;                // MVN
          default: {  // Table A5-3 opcodes 2-7 (arithmetic) and 10-11 (comparisons)
            const bool cin = state->c;
            uint32_t x = rn, y = op2.value;
            bool carry_in = false;
            switch (opcode) {
              case 0x2: case 0xa: y = ~y; carry_in = true; break;        // SUB, CMP
              case 0x3: x = op2.value; y = ~rn; carry_in = true; break;  // RSB
              case 0x4: case 0xb: break;                                 // ADD, CMN
              case 0x5: carry_in = cin; break;                           // ADC
              case 0x6: y = ~y; carry_in = cin; break;                   // SBC
              default: x = op2.value; y = ~rn; carry_in = cin; break;    // RSC
            }
            const AddResult a = add_with_carry(x, y, carry_in);
            result = a.result; carry = a.carry; overflow = a.overflow;
            break;
          }
        }
        if (d.set_flags) {
          state->n = (result >> 31) != 0; state->z = result == 0;
          state->c = carry; state->v = overflow;
        }
        if (opcode < 8 || opcode > 11) {  // A5.2.1: TST..CMN write no register
          if (d.rd == 15) return refuse(i, "write to pc: the block does not end here");
          state->r[d.rd] = result;
        }
        break;
      }
      case Form::none:
        return refuse(i, d.reason);  // unreachable while status == ok; keeps the switch total
    }
  }
  state->r[15] = base + uint32_t(4 * count);
  return out;
}

}  // namespace recomp
