// Hand-encoded Thumb-1 halfwords, grouped by the A6.2 section they come from, with the form and
// fields each must decode to. Nothing is assembled at build time, nothing is ROM-derived.
//
// The prefix rows are the point of this slice: a 32-bit first halfword (0xE800-0xFFFF) read as
// two Thumb-1 instructions decodes cleanly and means nothing, so each is refused as
// `unsupported` naming Thumb-2. The counts are asserted too: an empty table would exit 0.
#include <bit>
#include <cstdio>
#include <cstring>

#include "thumb.h"

namespace {
using recomp::Shift;
using recomp::Status;
using recomp::thumb::TForm;

constexpr uint8_t kLoadImm = recomp::kLoadBit | recomp::kAddBit | recomp::kPreBit;
constexpr uint8_t kStrByte = recomp::kByteBit | recomp::kAddBit | recomp::kPreBit;

struct Expect {
  uint8_t cond = 0xe;  // Thumb-1 conditionally executes only B<cond>
  uint8_t rd = 0, rn = 0, rm = 0;  // the encoding's Rd, Rb, and Rs/Ro/Rm
  Shift shift = recomp::kLsl; uint8_t shift_imm = 0;  // A6.2.1
  bool set_flags = false;
  int32_t branch_offset = 0;
  uint32_t imm = 0, offset = 0;
  uint8_t ls_flags = 0;  // k* bits from isa.h, as in the ARM load/store fixtures
  uint16_t reg_list = 0; bool list_lr = false, list_pc = false;
};

struct Fixture {
  uint16_t half;
  const char* asm_text;
  TForm form;
  const char* mnemonic;
  Expect want;  // every field compared, so a zero here asserts that field is 0
  Status status = Status::ok;
  const char* reason = "";  // required substring when status != ok
};
const Fixture kFixtures[] = {
    // A6.2.1 move shifted register: 000 op offset5 Rs Rd; #0 means #32 for LSR and ASR.
    {0x0088, "lsl r0, r1, #2", TForm::shift_imm, "LSL", {.rm = 1, .shift_imm = 2}},
    {0x1053, "asr r3, r2, #1", TForm::shift_imm, "ASR",
     {.rd = 3, .rm = 2, .shift = recomp::kAsr, .shift_imm = 1}},
    {0x0800, "lsr r0, r0, #32", TForm::shift_imm, "LSR", {.shift = recomp::kLsr, .shift_imm = 32}},
    // A6.2.2 add/subtract: 00011 I op Rn/imm3 Rs Rd — three-bit immediate, then register.
    {0x1C4A, "add r2, r1, #1", TForm::add_sub, "ADD", {.rd = 2, .rn = 1, .imm = 1}},
    // A6.2.3 move/compare/add/subtract immediate: 001 op Rd imm8.
    {0x2CFF, "cmp r4, #0xff", TForm::imm8, "CMP", {.rd = 4, .set_flags = true, .imm = 0xff}},
    // A6.2.4 ALU operations: 010000 op Rs Rd. Only the compares are decoded here.
    {0x4288, "cmp r0, r1", TForm::alu, "CMP", {.rm = 1, .set_flags = true}},
    {0x4008, "and r0, r1", TForm::none, "", {}, Status::unsupported, "A6.2.4"},
    // A6.2.5 high registers and branch exchange: 010001 op H1 H2 Rm Rd.
    {0x4680, "mov r8, r0", TForm::hi_reg, "MOV", {.rd = 8}},
    {0x4770, "bx lr", TForm::branch_exchange, "BX", {.rm = 14}},
    {0x4780, "blx r0", TForm::branch_exchange, "BLX", {}},
    // A6.2.6 PC-relative load: 01001 Rd word8, scaled by four from pc+4.
    {0x4801, "ldr r0, [pc, #4]", TForm::pc_load, "LDR", {.rn = 15, .offset = 4, .ls_flags = kLoadImm}},
    // A6.2.7 register offset (the offset is a register, so `offset` stays 0), A6.2.8.
    {0x5888, "ldr r0, [r1, r2]", TForm::load_store, "LDR", {.rn = 1, .rm = 2, .ls_flags = recomp::kLoadBit}},
    {0x5200, "ldrh r0, [r0, r1]", TForm::none, "", {}, Status::unsupported, "A6.2.8"},
    // A6.2.9 load/store immediate: 011 B L imm5 Rb Rd, imm5 scaled by 4 for words only.
    {0x6848, "ldr r0, [r1, #4]", TForm::load_store, "LDR", {.rn = 1, .offset = 4, .ls_flags = kLoadImm}},
    {0x6093, "str r3, [r2, #8]", TForm::load_store, "STR",
     {.rd = 3, .rn = 2, .offset = 8, .ls_flags = recomp::kAddBit | recomp::kPreBit}},
    {0x7048, "strb r0, [r1, #1]", TForm::load_store, "STRB", {.rn = 1, .offset = 1, .ls_flags = kStrByte}},
    // A6.2.10, A6.2.11: the halfword and stack-pointer forms are this slice's named gaps.
    {0x8000, "ldrh r0, [r0, #0]", TForm::none, "", {}, Status::unsupported, "A6.2.10"},
    // A6.2.14 push/pop: 1011 L 10 M/P list8. Bit 8 stores lr for PUSH and loads pc for POP.
    {0xB510, "push {r4, lr}", TForm::push_pop, "PUSH", {.reg_list = 0x4010, .list_lr = true}},
    {0xBD10, "pop {r4, pc}", TForm::push_pop, "POP", {.reg_list = 0x8010, .list_pc = true}},
    // A6.2.15 conditional branch: 1101 cond soffset8, relative to pc+4.
    {0xD0FE, "beq .", TForm::branch_cond, "B", {.cond = 0x0, .branch_offset = -4}},
    {0xD1FC, "bne #-8", TForm::branch_cond, "B", {.cond = 0x1, .branch_offset = -8}},
    {0xDE00, "udf", TForm::none, "", {}, Status::unallocated, "undefined"},
    {0xDF00, "svc #0", TForm::none, "", {}, Status::unsupported, "SVC"},
    // A6.2.16 unconditional branch: 11100 offset11.
    {0xE7FE, "b .", TForm::branch, "B", {.branch_offset = -4}},
    // A6.1: one halfword from each 32-bit prefix class. Refused, never paired up.
    {0xE800, "(first halfword)", TForm::none, "", {}, Status::unsupported, "Thumb-2"},
    {0xF000, "(bl suffix)", TForm::none, "", {}, Status::unsupported, "Thumb-2"},
};

const char* const kFormName[] = {"none", "shift_imm", "add_sub", "imm8", "alu", "hi_reg",
                                 "branch_exchange", "pc_load", "load_store", "push_pop",
                                 "branch", "branch_cond"};
constexpr unsigned kAllForms = 0xffeu;  // one bit per implemented TForm
}  // namespace

int main() {
  int bad = 0;
  unsigned forms_seen = 0;
  size_t decoded = 0, unallocated = 0, unsupported = 0;
  for (const Fixture& f : kFixtures) {
    recomp::thumb::TDecoded d;
    const Status got = recomp::thumb::decode(f.half, &d);
    const char* status =
        got == Status::ok ? "ok" : got == Status::unsupported ? "unsupported" : "unallocated";
    std::printf("%-11s %04x  %-20s %-15s %s\n", status, f.half, f.asm_text,
                kFormName[size_t(d.form)], d.reason);
    auto num = [&](const char* what, long long found, long long want) {
      if (found != want) {
        std::printf("FAIL: %04x %-20s %s is %lld, want %lld\n", f.half, f.asm_text, what,
                    found, want);
        ++bad;
      }
    };
    const Expect& w = f.want;
    num("status", int(got), int(f.status));  num("form", int(d.form), int(f.form));
    num("mnemonic", std::strcmp(d.mnemonic, f.mnemonic) == 0, 1);
    num("cond", d.cond, w.cond);  num("set_flags", d.set_flags, w.set_flags);
    num("rd", d.rd, w.rd);  num("rn", d.rn, w.rn);  num("rm", d.rm, w.rm);
    num("shift", int(d.shift), int(w.shift));  num("shift_imm", d.shift_imm, w.shift_imm);
    num("imm", d.imm, w.imm);  num("branch_offset", d.branch_offset, w.branch_offset);
    num("offset", d.offset, w.offset);  num("ls_flags", d.ls_flags, w.ls_flags);
    num("reg_list", d.reg_list, w.reg_list);  num("list_lr", d.list_lr, w.list_lr);
    num("list_pc", d.list_pc, w.list_pc);
    if (got == Status::ok) {
      num("reason (empty on ok)", d.reason != nullptr && d.reason[0] == '\0', 1);
      ++decoded;
      forms_seen |= 1u << unsigned(d.form);
    } else {
      // The reason is the deliverable: a refusal that does not name the form is the quiet bug.
      num("reason names the form", std::strstr(d.reason, f.reason) != nullptr, 1);
      (got == Status::unallocated ? unallocated : unsupported) += 1;
    }
  }
  const unsigned forms_covered = unsigned(std::popcount(forms_seen));
  if (forms_seen != kAllForms) {  // every TForm needs a fixture, or a gap hides in the table
    std::printf("FAIL: the fixture table misses an implemented form (%#x)\n", forms_seen);
    ++bad;
  }
  if (decoded == 0 || unallocated == 0 || unsupported == 0) {
    std::printf("FAIL: need an ok, an unallocated and an unsupported fixture\n");
    ++bad;
  }
  std::printf("THUMB: %zu of %zu fixture halfwords decoded, %u forms covered,"
              " %zu refused by name (%zu unallocated, %zu unsupported)\n",
              decoded, sizeof kFixtures / sizeof kFixtures[0], forms_covered,
              unallocated + unsupported, unallocated, unsupported);
  std::printf("%s\n", bad ? "THUMB DECODE TESTS: FAIL" : "THUMB DECODE TESTS: PASS");
  return bad ? 1 : 0;
}
