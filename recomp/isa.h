// ARM11 (ARMv6K) ARM-mode decoder, first slice. The only source for the encodings is the
// ARM ARM (ARMv7-A/R, DDI 0406C); each rule in isa.cpp names its section (AGENTS.md §1),
// and docs/recompiler.md carries the status table.
//
// A word this build does not implement is REFUSED BY NAME: `unsupported` is a real form we
// do not implement, `unallocated` is a word no architectural form assigns — UNDEFINED, or a bit
// the encoding diagram fixes that is set (UNPREDICTABLE, ARM ARM A5.1.2), and the reason says
// which. A decoder that quietly treats an unknown word as plausible poisons every block
// downstream of it.
#ifndef RECOMP_ISA_H
#define RECOMP_ISA_H

#include <cstdint>

namespace recomp {
enum class Status : uint8_t { ok, unsupported, unallocated };

enum class Form : uint8_t {
  none,             // status != ok
  data_proc_reg,    // A5.2.1
  data_proc_imm,    // A5.2.3, with the modified constant of A5.2.4
  branch,           // A5.5, B
  branch_link,      // A5.5, BL
  branch_exchange,  // A5.2.12, BX
  load_store,       // A5.3, LDR/STR/LDRB/STRB with an immediate offset
};
enum Shift : uint8_t { kLsl = 0, kLsr = 1, kAsr = 2, kRor = 3 };
// Load/store addressing: L, B, U, P, and the writeback A5.3 gives as (P == 0) || (W == 1).
enum : uint8_t { kLoadBit = 1, kByteBit = 2, kAddBit = 4, kPreBit = 8, kWbackBit = 16 };

struct Decoded {
  Status status = Status::ok;
  const char* reason = "";    // empty when ok, else why: the form, or the table
  Form form = Form::none;
  const char* mnemonic = "";  // no condition suffix: `cond` carries that
  uint8_t cond = 0;           // bits[31:28], A5.1.1
  bool set_flags = false;     // S, bit 20. Always set by TST/TEQ/CMP/CMN
  uint8_t rd = 0, rn = 0;     // destination or Rt; first source or base
  uint8_t rm = 0;             // shifter operand register, or the BX register
  Shift shift = kLsl;         // A5.2.1 shifter operand
  uint8_t shift_imm = 0;
  uint32_t imm = 0;           // A5.2.4 expanded constant, not the imm12 field
  int32_t branch_offset = 0;  // bytes from pc+8 (A8.8.18, A8.8.25)
  uint32_t offset = 0;        // load/store magnitude; the sign is kAddBit
  uint8_t ls_flags = 0;       // k* bits above
  uint32_t word = 0;
};

// Decode one ARM (A32) word; `out` must not be null and is fully overwritten.
Status decode(uint32_t word, Decoded* out);

}  // namespace recomp
#endif  // RECOMP_ISA_H
