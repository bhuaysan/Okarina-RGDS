// ARM11 (ARMv6K) Thumb-1 decoder. The only source for the encodings is the ARM ARM (ARMv7-A/R,
// DDI 0406C) chapter A6.2; each rule in thumb.cpp names its section (AGENTS.md §0), and
// docs/recompiler.md carries the status table; fields follow A6.2's own names (`rd` is Rd or the
// compared register for CMP/TST/CMN, `rn` is Rb else the first source, `rm` is Rs/Ro) and
// `branch_offset` is from this halfword's address + 4 where isa.h's ARM field is from pc+8.
//
// Same refusal discipline and vocabulary as the ARM slice: `Status` is `recomp::Status` from
// isa.h and `TDecoded` keeps `Decoded`'s field names and meanings; only the form enum differs,
// because `Form` is the ARM table and its "every form has a fixture" check must not be stretched
// over encodings it cannot represent. `word` has no counterpart: a caller holds the halfword.
//
// The prefix that must not be misread: a halfword in 11101/11110/11111 (0xE800-0xFFFF) is the
// FIRST halfword of a 32-bit encoding (A6.1), so it is refused by name rather than read as two
// plausible Thumb-1 instructions. Thumb-2 is outside ARMv6K too (`PLAN.md` §4.2).
#ifndef RECOMP_THUMB_H
#define RECOMP_THUMB_H

#include <cstdint>

#include "isa.h"  // recomp::Status, and the Decoded field vocabulary this mirrors

namespace recomp {
namespace thumb {

enum class TForm : uint8_t {
  none,             // status != ok
  shift_imm,        // A6.2.1  LSL/LSR/ASR (immediate)
  add_sub,          // A6.2.2  ADD/SUB, register or 3-bit immediate
  imm8,             // A6.2.3  MOV/CMP/ADD/SUB, 8-bit immediate
  alu,              // A6.2.4  TST/CMP/CMN only (see thumb.cpp)
  hi_reg,           // A6.2.5  ADD/CMP/MOV with a high register
  branch_exchange,  // A6.2.5  BX/BLX (register); `mnemonic` tells them apart
  pc_load,          // A6.2.6  LDR Rd, [pc, #imm8*4]
  load_store,       // A6.2.7 register offset, A6.2.9 immediate offset
  push_pop,         // A6.2.14 PUSH/POP
  branch,           // A6.2.16 B
  branch_cond,      // A6.2.15 B<cond>
};

struct TDecoded {
  Status status = Status::ok;
  const char* reason = "";  // empty when ok, else why: the form, or the space
  TForm form = TForm::none;
  const char* mnemonic = "";  // no condition suffix: `cond` carries that
  uint8_t cond = 0xe;         // A6.2: only B<cond> has one; the rest always execute
  bool set_flags = false;     // TST/CMP/CMN only
  uint8_t rd = 0, rn = 0, rm = 0;
  Shift shift = kLsl;         // A6.2.1
  uint8_t shift_imm = 0;      // 0-32: LSR/ASR of #0 is a shift by 32
  uint32_t imm = 0;           // A6.2.2 imm3, A6.2.3 imm8
  int32_t branch_offset = 0;  // bytes from the address of the halfword + 4
  uint32_t offset = 0;        // load/store magnitude, already scaled
  uint8_t ls_flags = 0;       // k* bits from isa.h; 0 for the register-offset form
  uint16_t reg_list = 0;      // A6.2.14 mask: r0-r7, plus lr or pc below
  bool list_lr = false;       // push {..., lr} — the A6.2.14 M bit
  bool list_pc = false;       // pop {..., pc} — the A6.2.14 P bit
};

// Decode one Thumb (T16) halfword; `out` must not be null and is fully overwritten.
Status decode(uint16_t half, TDecoded* out);

}  // namespace thumb
}  // namespace recomp
#endif  // RECOMP_THUMB_H
