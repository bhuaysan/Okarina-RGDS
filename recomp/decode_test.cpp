// Hand-encoded ARM fixture words: what each must decode to, and the ARM ARM section the
// encoding came from. Nothing is assembled at build time and nothing is ROM-derived.
//
// Refusals are part of the table on purpose: a decoder that accepts everything and one
// that refuses everything both pass a happy-path-only check, so the exit status needs
// "ok" words on their expected fields *and* refusals on the expected status with a reason
// that names the form.
#include <cstdio>
#include <cstring>
#include "isa.h"
namespace {
using recomp::Decoded;
using recomp::Form;
using recomp::Shift;
using recomp::Status;

struct Fixture {
  uint32_t word = 0;
  const char* asm_text = "";
  const char* arm_arm = "";  // the section that defines this encoding
  Status status = Status::ok;
  Form form = Form::none;
  const char* mnemonic = "";
  const char* reason = nullptr;  // required substring when status != ok
  // Every field below is compared, so an unset one asserts "left at zero", not "skipped".
  uint8_t cond = 0xe;
  uint8_t rd = 0, rn = 0, rm = 0;
  Shift shift = recomp::kLsl;
  uint8_t shift_imm = 0;
  bool set_flags = false;
  int32_t branch_offset = 0;
  uint32_t imm = 0, offset = 0;
  uint8_t ls_flags = 0;
};
const Fixture kFixtures[] = {
    // Data-processing (register), A5.2.1 Table A5-3: cond 000 opcode S Rn Rd imm5 type,
    // where the shift type is bits[6:5] and the amount bits[11:7].
    {.word = 0xE1A00002, .asm_text = "mov r0, r2", .arm_arm = "A5.2.1 / A8.8.105",
     .form = Form::data_proc_reg, .mnemonic = "MOV", .rm = 2},
    {.word = 0xE0813002, .asm_text = "add r3, r1, r2", .arm_arm = "A5.2.1 / A8.8.7",
     .form = Form::data_proc_reg, .mnemonic = "ADD", .rd = 3, .rn = 1, .rm = 2},
    {.word = 0xE0410002, .asm_text = "sub r0, r1, r2", .arm_arm = "A5.2.1 / A8.8.224",
     .form = Form::data_proc_reg, .mnemonic = "SUB", .rn = 1, .rm = 2},
    {.word = 0xE1510002, .asm_text = "cmp r1, r2", .arm_arm = "A5.2.1 / A8.8.38",
     .form = Form::data_proc_reg, .mnemonic = "CMP", .rn = 1, .rm = 2, .set_flags = true},
    {.word = 0xE0810182, .asm_text = "add r0, r1, r2, lsl #3", .arm_arm = "A5.2.1",
     .form = Form::data_proc_reg, .mnemonic = "ADD", .rn = 1, .rm = 2, .shift_imm = 3},
    {.word = 0xE3A00005, .asm_text = "mov r0, #5", .arm_arm = "A5.2.3 / A5.2.4",
     .form = Form::data_proc_imm, .mnemonic = "MOV", .imm = 5},
    {.word = 0xE2810004, .asm_text = "add r0, r1, #4", .arm_arm = "A5.2.3 / A8.8.5",
     .form = Form::data_proc_imm, .mnemonic = "ADD", .rn = 1, .imm = 4},
    {.word = 0xE2413001, .asm_text = "sub r3, r1, #1", .arm_arm = "A5.2.3 / A8.8.223",
     .form = Form::data_proc_imm, .mnemonic = "SUB", .rd = 3, .rn = 1, .imm = 1},
    {.word = 0xE35400FF, .asm_text = "cmp r4, #0xff", .arm_arm = "A5.2.3 / A8.8.37",
     .form = Form::data_proc_imm, .mnemonic = "CMP", .rn = 4, .set_flags = true, .imm = 0xff},
    {.word = 0x12800001, .asm_text = "addne r0, r0, #1", .arm_arm = "A5.2.3 / A5.1.1",
     .form = Form::data_proc_imm, .mnemonic = "ADD", .cond = 0x1, .imm = 1},
    // Branches, A5.5 Table A5-21: imm24:'00' added to pc+8 (A8.8.18, A8.8.25).
    {.word = 0xEAFFFFFE, .asm_text = "b #-8", .arm_arm = "A5.5 / A8.8.18",
     .form = Form::branch, .mnemonic = "B", .branch_offset = -8},
    {.word = 0xEB00003F, .asm_text = "bl #252", .arm_arm = "A5.5 / A8.8.25",
     .form = Form::branch_link, .mnemonic = "BL", .branch_offset = 252},
    {.word = 0xE12FFF1E, .asm_text = "bx lr", .arm_arm = "A5.2.12 / A8.8.27",
     .form = Form::branch_exchange, .mnemonic = "BX", .rm = 14},
    // Single data transfer, A5.3 Table A5-15: cond 01 A P U B W L Rn Rt imm12.
    {.word = 0xE5910004, .asm_text = "ldr r0, [r1, #4]", .arm_arm = "A5.3 / A8.8.64",
     .form = Form::load_store, .mnemonic = "LDR", .rn = 1, .offset = 4,
     .ls_flags = recomp::kLoadBit | recomp::kAddBit | recomp::kPreBit},
    {.word = 0xE5032008, .asm_text = "str r2, [r3, #-8]", .arm_arm = "A5.3 / A8.8.205",
     .form = Form::load_store, .mnemonic = "STR", .rd = 2, .rn = 3, .offset = 8,
     .ls_flags = recomp::kPreBit},
    // Refusals: the first is undefined by A5.2.10 (not our gap), the second is real.
    {.word = 0xE1100090, .asm_text = "(no instruction)",
     .arm_arm = "A5.2.10 / Table A5-12", .status = Status::unallocated, .reason = "A5.2.10"},
    {.word = 0xE8B00006, .asm_text = "ldm r0!, {r1, r2}", .arm_arm = "A5.5 / Table A5-21",
     .status = Status::unsupported, .reason = "block data transfer"},
};
const char* const kFormName[] = {"none",         "data_proc_reg",  "data_proc_imm", "branch",
                                 "branch_link",  "branch_exchange", "load_store"};
constexpr unsigned kAllForms = 0x7eu;  // one bit per implemented Form

}  // namespace
int main() {
  int bad = 0;
  unsigned forms_seen = 0;
  size_t decoded = 0, unallocated = 0, unsupported = 0;
  for (const Fixture& f : kFixtures) {
    Decoded d;
    const Status got = recomp::decode(f.word, &d);
    const char* status = got == Status::ok            ? "ok"
                         : got == Status::unsupported ? "unsupported"
                                                      : "unallocated";
    std::printf("%-11s %08x  %-24s %-15s %-20s %s\n", status, f.word, f.asm_text,
                kFormName[size_t(d.form)], f.arm_arm, d.reason);
    auto num = [&](const char* what, long long found, long long want) {
      if (found != want) {
        std::printf("FAIL: %08x %-24s %s is %lld, want %lld\n", f.word, f.asm_text, what,
                    found, want);
        ++bad;
      }
    };
    num("status", int(got), int(f.status));      num("form", int(d.form), int(f.form));
    num("mnemonic", std::strcmp(d.mnemonic, f.mnemonic) == 0, 1);
    num("cond", d.cond, f.cond);                 num("set_flags", d.set_flags, f.set_flags);
    num("rd", d.rd, f.rd);                       num("rn", d.rn, f.rn);
    num("rm", d.rm, f.rm);                       num("shift", int(d.shift), int(f.shift));
    num("shift_imm", d.shift_imm, f.shift_imm);  num("imm", d.imm, f.imm);
    num("branch_offset", d.branch_offset, f.branch_offset);
    num("offset", d.offset, f.offset);           num("ls_flags", d.ls_flags, f.ls_flags);
    if (got == Status::ok) {
      num("reason (empty on ok)", d.reason != nullptr && d.reason[0] == '\0', 1);
      ++decoded;
      forms_seen |= 1u << unsigned(d.form);
    } else {
      // The reason is the deliverable: a refusal that does not name the form is the
      // quiet wrong answer this slice exists to avoid.
      num("reason names the form",
          f.reason != nullptr && std::strstr(d.reason, f.reason) != nullptr, 1);
      (got == Status::unallocated ? unallocated : unsupported) += 1;
    }
  }
  unsigned forms_covered = 0;
  for (unsigned bits = forms_seen; bits; bits >>= 1) forms_covered += bits & 1u;
  if (forms_seen != kAllForms) {  // every Form needs a fixture, or a gap hides in the table
    std::printf("FAIL: fixture table misses an implemented form (%#x)\n", forms_seen);
    ++bad;
  }
  if (decoded == 0 || unallocated == 0 || unsupported == 0) {
    std::printf("FAIL: need an ok, an unallocated and an unsupported fixture\n");
    ++bad;
  }
  std::printf("ISA: %zu of %zu fixture words decoded, %u forms covered, %zu refused by name"
              " (%zu unallocated, %zu unsupported)\n",
              decoded, sizeof kFixtures / sizeof kFixtures[0], forms_covered,
              unallocated + unsupported, unallocated, unsupported);
  std::printf("%s\n", bad ? "DECODE TESTS: FAIL" : "DECODE TESTS: PASS");
  return bad ? 1 : 0;
}
