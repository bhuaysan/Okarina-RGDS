// Hand-encoded VFPv2 fixture words: what each must decode to, and where the encoding comes from.
// Nothing is assembled at build time, nothing is ROM-derived (AGENTS.md §1). Every word was
// assembled by llvm-mc 22.1.8 (`-triple armv6k-none-eabi -mattr=+vfp2 -show-encoding`) and the
// refused ones were fed back through `-disassemble` to confirm no encoder claims them.
#include <cstdio>
#include <cstring>
#include "vfp.h"

namespace {
using recomp::Status;
using recomp::vfp::VDecoded;
using recomp::vfp::VForm;
struct Fixture {
  uint32_t word = 0;
  const char* asm_text = "";
  const char* arm_arm = "";  // the section that defines, or refuses, this encoding
  Status status = Status::ok;
  VForm form = VForm::none;
  const char* mnemonic = "";
  const char* reason = nullptr;  // required substring when status != ok
  // Every field below is compared, so an unset one asserts zero, not "skipped".
  uint8_t cond = 0xe;
  uint8_t vd = 0, vn = 0, vm = 0, rn = 0, rt = 0, sysreg = 0;
  uint32_t imm = 0, offset = 0;
  bool exact = false, compare_zero = false, add = true, load = false;
};
const Fixture kFixtures[] = {
    {.word = 0xEE388A89, .asm_text = "vadd.f32 s16, s17, s18", .arm_arm = "A7.5",
     .form = VForm::data_proc, .mnemonic = "VADD", .vd = 16, .vn = 17, .vm = 18},
    {.word = 0xEE732A63, .asm_text = "vsub.f32 s5, s6, s7", .arm_arm = "A7.5",
     .form = VForm::data_proc, .mnemonic = "VSUB", .vd = 5, .vn = 6, .vm = 7},
    {.word = 0xEE6FFA2E, .asm_text = "vmul.f32 s31, s30, s29", .arm_arm = "A7.5",
     .form = VForm::data_proc, .mnemonic = "VMUL", .vd = 31, .vn = 30, .vm = 29},
    {.word = 0xEEC54A25, .asm_text = "vdiv.f32 s9, s10, s11", .arm_arm = "A7.5",
     .form = VForm::data_proc, .mnemonic = "VDIV", .vd = 9, .vn = 10, .vm = 11},
    {.word = 0xEEB70A00, .asm_text = "vmov.f32 s0, #1.0", .arm_arm = "A7.5 / A2.7.5",
     .form = VForm::move_imm, .mnemonic = "VMOV", .imm = 0x3F800000},
    {.word = 0xEEB01A00, .asm_text = "vmov.f32 s2, #2.0", .arm_arm = "A7.5 / A2.7.5",
     .form = VForm::move_imm, .mnemonic = "VMOV", .vd = 2, .imm = 0x40000000},
    {.word = 0xEEF02A43, .asm_text = "vmov.f32 s5, s6", .arm_arm = "A7.5",
     .form = VForm::move_reg, .mnemonic = "VMOV", .vd = 5, .vm = 6},
    // A8.8.304: E (bit 7) is a free field on both compare rows, so both are real instructions.
    {.word = 0xEEB40A60, .asm_text = "vcmp.f32 s0, s1", .arm_arm = "A8.8.304 T1/A1 (E = 0)",
     .form = VForm::compare, .mnemonic = "VCMP", .vm = 1},
    {.word = 0xEEB50A40, .asm_text = "vcmp.f32 s0, #0.0", .arm_arm = "A8.8.304 T2/A2 (E = 0)",
     .form = VForm::compare, .mnemonic = "VCMP", .compare_zero = true},
    {.word = 0xEEB50AC0, .asm_text = "vcmpe.f32 s0, #0.0", .arm_arm = "A8.8.304 T2/A2 (E = 1)",
     .form = VForm::compare, .mnemonic = "VCMP", .exact = true, .compare_zero = true},
    // A7.6: bit 24 = 1 and W (bit 21) = 0 is the single register form; L, Rn, Vd, imm8 * 4.
    {.word = 0xEDD21A02, .asm_text = "vldr s3, [r2, #8]", .arm_arm = "A7.6 Table A7-19 1xx01",
     .form = VForm::load_store, .mnemonic = "VLDR", .vd = 3, .rn = 2, .offset = 8, .load = true},
    {.word = 0xED420A01, .asm_text = "vstr s1, [r2, #-4]", .arm_arm = "A7.6 Table A7-19 1xx00",
     .form = VForm::load_store, .mnemonic = "VSTR", .vd = 1, .rn = 2, .offset = 4, .add = false},
    // A8.8.349: bits[7:5] and bits[3:0] = 0000; bits[19:16] is the system register of B9.3.21.
    {.word = 0xEEF10A10, .asm_text = "vmrs r0, fpscr", .arm_arm = "A8.8.349",
     .form = VForm::core_transfer, .mnemonic = "VMRS", .sysreg = 1, .load = true},
    {.word = 0xEEE13A10, .asm_text = "vmsr fpscr, r3", .arm_arm = "A8.8.349",
     .form = VForm::core_transfer, .mnemonic = "VMSR", .rt = 3, .sysreg = 1},
    {.word = 0xEEF80A10, .asm_text = "vmrs r0, fpexc", .arm_arm = "A8.8.349 / B9.3.21 (0b1000)",
     .form = VForm::core_transfer, .mnemonic = "VMRS", .sysreg = 8, .load = true},
    // Refusals: named real forms, plus words no A7 table assigns.
    {.word = 0xEE310B02, .asm_text = "vadd.f64 d0, d1, d2", .arm_arm = "A7.5, sz = 1",
     .status = Status::unsupported, .reason = "double-precision"},
    {.word = 0xEE000A81, .asm_text = "vmla.f32 s0, s1, s2", .arm_arm = "A7.5, opc1 = 0x00",
     .status = Status::unsupported, .reason = "VMLA"},
    {.word = 0xEE202A40, .asm_text = "vnmul.f32 s4, s0, s0", .arm_arm = "A7.5, bit 6",
     .status = Status::unsupported, .reason = "VNMUL"},
    // A7.6 Table A7-19: bit 24 = 0 with bit 23 = 1 is a register list, whichever way it moves.
    {.word = 0xEC921A02, .asm_text = "vldmia r2, {s2, s3}", .arm_arm = "A7.6 Table A7-19 01x01",
     .status = Status::unsupported, .reason = "register list"},
    {.word = 0xEC821A02, .asm_text = "vstmia r2, {s2, s3}", .arm_arm = "A7.6 Table A7-19 01x00",
     .status = Status::unsupported, .reason = "register list"},
    {.word = 0xED2D8A04, .asm_text = "vpush {s16-s19}", .arm_arm = "A7.6 Table A7-19 10x10, Rn=1101",
     .status = Status::unsupported, .reason = "multiple load/store"},
    // Bit 24 = 0 with bit 23 = 0 is not a register list either: 0010x is the 64-bit core
    // transfer (A7.9), and the rest of that pair of rows has no encoding at all.
    {.word = 0xEC510B10, .asm_text = "vmov r0, r1, d0", .arm_arm = "A7.9, Table A7-19 0010x",
     .status = Status::unsupported, .reason = "doubleword"},
    {.word = 0xEC000A00, .asm_text = "(no A7.6 row: bit 24 = 0, bit 23 = 0, bits[22:21] = 00)",
     .arm_arm = "A7.6 Table A7-19, UNDEFINED", .status = Status::unallocated, .reason = "no row"},
    {.word = 0xEDA00A00, .asm_text = "(no A7.6 row: W = 1 with bit 23 = 1)",
     .arm_arm = "A7.6 Table A7-19, UNDEFINED", .status = Status::unallocated, .reason = "no row"},
    {.word = 0xEF305AED, .asm_text = "svc #0x305aed", .arm_arm = "A5.6",
     .status = Status::unsupported, .reason = "SVC"},
    {.word = 0xF2220844, .asm_text = "vadd.i32 q0, q1, q2", .arm_arm = "A5.7 advanced SIMD",
     .status = Status::unsupported, .reason = "NEON", .cond = 0xf},
    {.word = 0xEEB00A20, .asm_text = "(no A8.8.340 row: VMOV immediate, bits[7:5] = 001)",
     .arm_arm = "A8.8.340 (0) bit, UNPREDICTABLE (A5.1.2)", .status = Status::unallocated,
     .reason = "bits[7:5]"},
    {.word = 0xEEB50A60, .asm_text = "(no A8.8.304 row: VCMP #0.0 with bit 5 set)",
     .arm_arm = "A8.8.304 (0) bit 5, UNPREDICTABLE (A5.1.2)", .status = Status::unallocated,
     .reason = "bits[5]"},
    {.word = 0xEEB50A41, .asm_text = "(no A8.8.304 row: VCMP #0.0 with imm4 = 0001)",
     .arm_arm = "A8.8.304 (0) imm4, UNPREDICTABLE (A5.1.2)", .status = Status::unallocated,
     .reason = "imm4"},
    {.word = 0xEEF10A11, .asm_text = "(no A8.8.349 row: VMRS with bits[3:0] = 0001)",
     .arm_arm = "A8.8.349 (0) bits[3:0], UNPREDICTABLE (A5.1.2)", .status = Status::unallocated,
     .reason = "bits[3:0]"},
    {.word = 0xEEB00A80, .asm_text = "(no A8.8.340 row: VMOV immediate with bit 7 set)",
     .arm_arm = "A8.8.340 (0) bit 7, UNPREDICTABLE (A5.1.2)", .status = Status::unallocated,
     .reason = "bits[7:5]"},
    // Bit 7 is not a column of A7.8's Table A7-22; each row owns it. It is N on the core <-> single
    // row — the last bit of the single register number, A8.8.344's `n = UInt(Vn:N)` — and a fixed
    // (0) on the system row (A8.8.349), so the same bit is a register in one row and a fault in the
    // other. The pair below is that pair: one word refused for the bit, one refused for its row.
    {.word = 0xEEF10A90, .asm_text = "(no A8.8.349 row: VMRS with bit 7 set)",
     .arm_arm = "A8.8.349 (0) bit 7, UNPREDICTABLE (A5.1.2)", .status = Status::unallocated,
     .reason = "bit 7"},
    {.word = 0xEE000A90, .asm_text = "vmov s1, r0", .arm_arm = "A8.8.344, N is bit 7",
     .status = Status::unsupported, .reason = "ARM core and single"},
    // Bit 8 is C here, not sz: with C = 1, Table A7-22 hands the space to the scalar transfers,
    // and both rows have a VFPv2 word encoding (A8.8.342 `opc1:opc2 == '0x00'`, A8.8.343
    // `U:opc1:opc2 == '00x00'`). One word per row, so neither the to-scalar nor the from-scalar
    // row can be renamed for the other. Refusals of real rows, not UNDEFINED words.
    {.word = 0xEE000B10, .asm_text = "vmov.32 d0[0], r0",
     .arm_arm = "A7.8 Table A7-22 (C = 1), A8.8.342", .status = Status::unsupported,
     .reason = "scalar transfer"},
    {.word = 0xEE100B10, .asm_text = "vmov.32 r0, d0[0]",
     .arm_arm = "A7.8 Table A7-22 (C = 1), A8.8.343", .status = Status::unsupported,
     .reason = "scalar transfer"},
};
const char* const kFormName[] = {"none",    "data_proc", "move_imm", "move_reg",
                                 "compare", "load_store", "core_transfer"};
const char* const kField[] = {"status",     "form", "cond",  "vd",  "vn",       "vm",
                              "rn",         "rt",   "sysreg", "imm", "offset",  "exact",
                              "compare_zero", "add", "load"};
}  // namespace
int main() {
  int bad = 0;
  std::size_t decoded = 0, unallocated = 0, unsupported = 0;
  for (const Fixture& f : kFixtures) {
    VDecoded d;
    const Status got = recomp::vfp::decode(f.word, &d);
    const char* status = got == Status::ok            ? "ok"
                         : got == Status::unsupported ? "unsupported"
                                                      : "unallocated";
    std::printf("%-11s %08x  %-42s %-14s %-10s imm=0x%08x  %s\n", status, f.word, f.asm_text,
                kFormName[std::size_t(d.form)], d.mnemonic, d.imm, d.reason);
    const long long want[] = {int(f.status),  int(f.form), f.cond,     f.vd,     f.vn,     f.vm,
                              f.rn,           f.rt,         f.sysreg,   f.imm,    f.offset, f.exact,
                              f.compare_zero, f.add,        f.load};
    const long long have[] = {int(got),        int(d.form), d.cond,     d.vd,     d.vn,     d.vm,
                              d.rn,            d.rt,         d.sysreg,   d.imm,    d.offset, d.exact,
                              d.compare_zero,  d.add,        d.load};
    auto mismatch = [&](const char* what, long long found, long long wanted) {
      if (found == wanted) return;
      std::printf("FAIL: %08x %-38s %s is %lld, want %lld\n", f.word, f.asm_text, what, found,
                  wanted);
      ++bad;
    };
    for (std::size_t i = 0; i < sizeof want / sizeof want[0]; ++i)
      mismatch(kField[i], have[i], want[i]);
    mismatch("mnemonic", std::strcmp(d.mnemonic, f.mnemonic) == 0, 1);
    if (got == Status::ok) {
      mismatch("reason (empty on ok)", d.reason[0] == '\0', 1);
      ++decoded;
      continue;
    }
    mismatch("reason names the form",
             f.reason != nullptr && std::strstr(d.reason, f.reason) != nullptr, 1);
    (got == Status::unallocated ? unallocated : unsupported) += 1;
  }
  std::size_t covered = 0;  // every form needs a row
  for (int form = 1; form < int(VForm::kCount); ++form) {
    bool has_row = false;
    for (const Fixture& f : kFixtures) has_row |= f.status == Status::ok && int(f.form) == form;
    if (has_row) ++covered;
    else std::printf("FAIL: implemented form %s has no decoded fixture row\n", kFormName[form]);
  }
  if (decoded == 0 || unallocated == 0 || unsupported == 0)
    std::printf("FAIL: need an ok, an unallocated and an unsupported fixture\n"), ++bad;
  std::printf("VFP: %zu of %zu fixture words decoded, %zu of %d forms covered with rows,"
              " %zu refused by name (%zu unallocated, %zu unsupported)\n",
              decoded, sizeof kFixtures / sizeof kFixtures[0], covered, int(VForm::kCount) - 1,
              unallocated + unsupported, unallocated, unsupported);
  std::printf("%s\n", bad ? "VFP DECODE TESTS: FAIL" : "VFP DECODE TESTS: PASS");
  return bad ? 1 : 0;
}
