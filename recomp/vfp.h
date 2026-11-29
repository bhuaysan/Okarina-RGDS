// ARM11 (ARMv6K) VFPv2 decoder. Decode only: nothing here evaluates a floating-point
// operation, picks a rounding mode or reads FPSCR — AGENTS.md §1 owns that question. Only
// source: ARM ARM (ARMv7-A/R, DDI 0406C.d) chapter A7 with the instruction pages A8.8, plus
// VFPExpandImm from A2.7.5; each rule in vfp.cpp names its section, and docs/recompiler.md
// carries the status table.
//
// The field a hand-written decoder gets wrong: bits[19:16], [15:12] and [3:0] hold the
// *d*-register and D (bit 22), N (bit 7), M (bit 5) its half: s = (field << 1) | high, and
// reading it as `s<field>` decodes a different, plausible program.
#ifndef RECOMP_VFP_H
#define RECOMP_VFP_H

#include <cstdint>
#include "isa.h"  // recomp::Status
namespace recomp {
namespace vfp {

enum class VForm : uint8_t {
  none,           // status != ok
  data_proc,      // A7.5  VADD/VSUB/VMUL/VDIV, single precision
  move_imm,       // A7.5  VMOV (immediate), constant expanded by A2.7.5
  move_reg,       // A7.5  VMOV (register)
  compare,        // A8.8.304  VCMP/VCMPE, against a register or #0.0
  load_store,     // A7.6  VLDR/VSTR, single register (bit 24 = 1, W = 0)
  core_transfer,  // A8.8.349  VMRS/VMSR
  kCount,         // not a form: the enum's extent, so the fixture test can walk every form
};

struct VDecoded {
  Status status = Status::ok;
  const char* reason = "";    // empty when ok, else why: the form, or the space
  VForm form = VForm::none;
  const char* mnemonic = "";  // no condition suffix: `cond` carries that
  uint8_t cond = 0xe;         // bits[31:28], A5.1.1
  // Single-precision numbers, each (field << 1) | high bit. Fields a form does not use stay
  // 0, so the test compares "left at zero" rather than "skipped".
  uint8_t vd = 0, vn = 0, vm = 0;
  uint8_t rn = 0;       // load_store: the ARM base register
  uint8_t rt = 0;       // core_transfer: the ARM core register
  uint8_t sysreg = 0;   // core_transfer: bits[19:16]; 1 = FPSCR, 0 = FPSID, 8 = FPEXC (B9.3.21)
  uint32_t imm = 0;     // move_imm: the expanded constant, not the imm8 field
  uint32_t offset = 0;  // load_store: imm8 * 4; the sign is `add`
  bool exact = false;         // compare: VCMPE (signals on a NaN compare), bit 7
  bool compare_zero = false;  // compare: #0.0 instead of a register
  bool add = true, load = false;  // load_store: U, L (P = 0 is the register list, refused)
  uint32_t word = 0;
};

// Decode one ARM (A32) word; `out` must not be null and is fully overwritten.
Status decode(uint32_t word, VDecoded* out);

}  // namespace vfp
}  // namespace recomp
#endif  // RECOMP_VFP_H
