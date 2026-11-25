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

#include <cstddef>
#include <cstdint>

#include "isa.h"  // recomp::Status, and the Decoded field vocabulary this mirrors

namespace recomp {
namespace thumb {

// A6.2 states the flag write per encoding, and for two forms it depends on the opcode rather
// than the form (A6.2.3 MOV/CMP/ADD/SUB, A6.2.5 ADD/CMP/MOV), so no per-form table can carry
// it: each decoder branch states it instead. `unset` is therefore a real value, not a synonym
// for `no` — it is what a refused halfword and a forgotten branch look like, and the decoder
// refuses the latter by name. A default `false` here used to mean "this form writes no flags",
// which is exactly how a recompiler drops NZCV updates the guest depends on, silently.
enum class SetFlags : uint8_t { unset, yes, no };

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
  kCount,           // not a form: the enum's extent, so one cannot be added past kForms
};

// The decode table's form set, in enum order: the fixture test derives "every form has a row" from
// it, not from a hand-written mask, and the static_asserts below make an omitted line fail to build.
inline constexpr TForm kForms[] = {
    TForm::shift_imm, TForm::add_sub,  TForm::imm8,   TForm::alu,         TForm::hi_reg,
    TForm::branch_exchange, TForm::pc_load, TForm::load_store, TForm::push_pop, TForm::branch,
    TForm::branch_cond,
};
constexpr bool forms_are_consecutive() {  // kForms starts after TForm::none, so enumerate from 1
  for (std::size_t i = 0; i < sizeof(kForms) / sizeof(kForms[0]); ++i)
    if (kForms[i] != TForm(i + 1)) return false;
  return true;
}
static_assert(forms_are_consecutive(), "kForms must list TForm's forms in order, none excluded");
static_assert(sizeof(kForms) / sizeof(kForms[0]) == std::size_t(TForm::kCount) - 1,
              "a TForm enumerator was added without a kForms line: the fixture coverage check"
              " derives from kForms, so it would silently stop covering that form");

// Neither assert above can see an enumerator appended AFTER `kCount`: the sentinel is not a bound,
// its value does not move, so both comparisons still balance while the new form is never covered.
// This total switch is what closes that: it has no `default:`, so -Wswitch (in -Wall, and -Werror on
// every recomp target) names any enumerator it does not handle, wherever it was inserted. The
// assert keeps the function evaluated and fails on the other half of the hole — an explicit value
// that would make `kCount` stop being the count.
constexpr std::size_t form_ordinal(TForm f) {
  switch (f) {
    case TForm::none: return 0;
    case TForm::shift_imm: return 1;
    case TForm::add_sub: return 2;
    case TForm::imm8: return 3;
    case TForm::alu: return 4;
    case TForm::hi_reg: return 5;
    case TForm::branch_exchange: return 6;
    case TForm::pc_load: return 7;
    case TForm::load_store: return 8;
    case TForm::push_pop: return 9;
    case TForm::branch: return 10;
    case TForm::branch_cond: return 11;
    case TForm::kCount: return 12;
  }
  return 0;  // unreachable for a TForm that came from this enum
}
static_assert(form_ordinal(TForm::kCount) == std::size_t(TForm::kCount),
              "kCount disagrees with form_ordinal's table: a form was inserted without updating"
              " it, or an explicit value was given — either way `kForms == kCount - 1` in the"
              " coverage check above no longer means what it says");

struct TDecoded {
  Status status = Status::ok;
  const char* reason = "";  // empty when ok, else why: the form, or the space
  TForm form = TForm::none;
  const char* mnemonic = "";  // no condition suffix: `cond` carries that
  uint8_t cond = 0xe;         // A6.2: only B<cond> has one; the rest always execute
  SetFlags set_flags = SetFlags::unset;  // A6.2 per form; `unset` when nothing was decoded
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
