// Hand-encoded Thumb-1 halfwords, grouped by their A6.2 section. Nothing is assembled at build
// time and nothing is ROM-derived; every word was confirmed with
// `llvm-mc -triple=thumbv6m-none-eabi` (LLVM 22.1.8), one halfword per run so a 32-bit first
// halfword cannot swallow its neighbour.
//
// Three things this file must be able to fail at: a 32-bit prefix read as two Thumb-1
// instructions, a form that always writes NZCV reporting none, and a form added to the decode
// table with no row — the last was green before round 008 because the expected set was a mask
// kept by hand. It is `thumb::kForms` now, and `--self-check` feeds both mutations back in.
//
// The `FLAGS:` count is read from decoded rows, not from the fixture table: it says how many
// always-flag forms the decoder was observed to state a flag write for. Counting the policy table
// printed "4 forms, each asserted" while every shifted-register row refused, so a pruned decoder
// left the gate green on the one line named after that rule.
#include <cstdio>
#include <cstring>

#include "thumb.h"

namespace {
using recomp::Shift;
using recomp::Status;
using recomp::thumb::kForms;
using recomp::thumb::TDecoded;
using recomp::thumb::TForm;
using SF = recomp::thumb::SetFlags;

constexpr uint8_t kLoadImm = recomp::kLoadBit | recomp::kAddBit | recomp::kPreBit;
constexpr uint8_t kStrByte = recomp::kByteBit | recomp::kAddBit | recomp::kPreBit;

struct Expect {
  uint8_t cond = 0xe;  // Thumb-1 conditionally executes only B<cond>
  uint8_t rd = 0, rn = 0, rm = 0;             // the encoding's Rd, Rb, and Rs/Ro/Rm
  Shift shift = recomp::kLsl; uint8_t shift_imm = 0;  // A6.2.1
  int32_t branch_offset = 0;
  uint32_t imm = 0, offset = 0;
  uint8_t ls_flags = 0;  // k* bits from isa.h, as in the ARM load/store fixtures
  uint16_t reg_list = 0; bool list_lr = false, list_pc = false;
  // Last on purpose: C++20 wants designators in declaration order, and every decoded row states
  // its flag write — one that writes none says so rather than falling back on a default.
  SF set_flags = SF::unset;
};

struct Fixture {
  uint16_t half;
  const char* asm_text;  // what llvm-mc calls this halfword
  TForm form;
  const char* mnemonic;
  Expect want;  // every field compared, so a zero here asserts that field is 0
  Status status = Status::ok;
  const char* reason = "";  // required substring when status != ok
};
const Fixture kFixtures[] = {
    // A6.2.1 move shifted register: 000 op offset5 Rs Rd. No S bit, so all three write NZCV;
    // #0 is a shift by 32 for LSR/ASR and by 0 for LSL.
    {0x0088, "lsls r0, r1, #2", TForm::shift_imm, "LSL", {.rm = 1, .shift_imm = 2, .set_flags = SF::yes}},
    {0x1053, "asrs r3, r2, #1", TForm::shift_imm, "ASR",
     {.rd = 3, .rm = 2, .shift = recomp::kAsr, .shift_imm = 1, .set_flags = SF::yes}},
    {0x0800, "lsrs r0, r0, #32", TForm::shift_imm, "LSR",
     {.shift = recomp::kLsr, .shift_imm = 32, .set_flags = SF::yes}},
    // A6.2.2 add/subtract: 00011 I op Rn/imm3 Rs Rd, both forms writing NZCV. I = 1 with
    // imm3 = 0 is the value an off-by-one on the I bit still decodes plausibly, so it is pinned
    // beside the register form that I = 0 selects.
    {0x1C0A, "adds r2, r1, #0", TForm::add_sub, "ADD",
     {.rd = 2, .rn = 1, .set_flags = SF::yes}},
    {0x1C4A, "adds r2, r1, #1", TForm::add_sub, "ADD",
     {.rd = 2, .rn = 1, .imm = 1, .set_flags = SF::yes}},
    {0x188B, "adds r3, r1, r2", TForm::add_sub, "ADD",
     {.rd = 3, .rn = 1, .rm = 2, .set_flags = SF::yes}},
    // A6.2.3 move/compare/add/subtract immediate: 001 op Rd imm8. All four write NZCV, MOV
    // included — `movs r0, #0` clears the register and the flags in one instruction.
    {0x2005, "movs r0, #5", TForm::imm8, "MOV", {.imm = 5, .set_flags = SF::yes}},
    {0x2CFF, "cmp r4, #0xff", TForm::imm8, "CMP", {.rd = 4, .imm = 0xff, .set_flags = SF::yes}},
    {0x3005, "adds r0, #5", TForm::imm8, "ADD", {.imm = 5, .set_flags = SF::yes}},
    {0x3805, "subs r0, #5", TForm::imm8, "SUB", {.imm = 5, .set_flags = SF::yes}},
    // A6.2.4 ALU operations: 010000 op Rs Rd. Only the compares are decoded here; all write flags.
    {0x4288, "cmp r0, r1", TForm::alu, "CMP", {.rm = 1, .set_flags = SF::yes}},
    {0x42C8, "cmn r0, r1", TForm::alu, "CMN", {.rm = 1, .set_flags = SF::yes}},
    {0x4008, "ands r0, r1", TForm::none, "", {}, Status::unsupported, "A6.2.4"},
    // A6.2.5 high registers and branch exchange: 010001 op H1 H2 Rm Rd. The one form whose flag
    // write is per opcode: CMP writes, ADD and MOV with a high register do not.
    {0x4480, "add r8, r0", TForm::hi_reg, "ADD", {.rd = 8, .set_flags = SF::no}},
    {0x4580, "cmp r8, r0", TForm::hi_reg, "CMP", {.rd = 8, .set_flags = SF::yes}},
    {0x4680, "mov r8, r0", TForm::hi_reg, "MOV", {.rd = 8, .set_flags = SF::no}},
    {0x4770, "bx lr", TForm::branch_exchange, "BX", {.rm = 14, .set_flags = SF::no}},
    {0x4780, "blx r0", TForm::branch_exchange, "BLX", {.set_flags = SF::no}},
    // A6.2.6 PC-relative load: 01001 Rd word8, scaled by four from pc+4.
    {0x4801, "ldr r0, [pc, #4]", TForm::pc_load, "LDR",
     {.rn = 15, .offset = 4, .ls_flags = kLoadImm, .set_flags = SF::no}},
    // A6.2.7 register offset (the offset is a register, so `offset` stays 0), and A6.2.8.
    {0x5888, "ldr r0, [r1, r2]", TForm::load_store, "LDR",
     {.rn = 1, .rm = 2, .ls_flags = recomp::kLoadBit, .set_flags = SF::no}},
    {0x5200, "strh r0, [r0, r0]", TForm::none, "", {}, Status::unsupported, "A6.2.8"},
    // A6.2.9 load/store immediate: 011 B L imm5 Rb Rd, imm5 scaled by 4 for words only.
    {0x6848, "ldr r0, [r1, #4]", TForm::load_store, "LDR",
     {.rn = 1, .offset = 4, .ls_flags = kLoadImm, .set_flags = SF::no}},
    {0x6093, "str r3, [r2, #8]", TForm::load_store, "STR",
     {.rd = 3, .rn = 2, .offset = 8, .ls_flags = recomp::kAddBit | recomp::kPreBit,
      .set_flags = SF::no}},
    {0x7048, "strb r0, [r1, #1]", TForm::load_store, "STRB",
     {.rn = 1, .offset = 1, .ls_flags = kStrByte, .set_flags = SF::no}},
    // A6.2.10, A6.2.11: the halfword and stack-pointer forms are this slice's named gaps. The
    // word is a store, which is what llvm-mc calls it — an earlier table said `ldrh`.
    {0x8000, "strh r0, [r0]", TForm::none, "", {}, Status::unsupported, "A6.2.10"},
    // A6.2.14 push/pop: 1011 L 10 M/P list8. Bit 8 stores lr for PUSH and loads pc for POP.
    {0xB510, "push {r4, lr}", TForm::push_pop, "PUSH",
     {.reg_list = 0x4010, .list_lr = true, .set_flags = SF::no}},
    {0xBD10, "pop {r4, pc}", TForm::push_pop, "POP",
     {.reg_list = 0x8010, .list_pc = true, .set_flags = SF::no}},
    // A6.2.15 conditional branch: 1101 cond soffset8, relative to pc+4.
    {0xD0FE, "beq #-4", TForm::branch_cond, "B",
     {.cond = 0x0, .branch_offset = -4, .set_flags = SF::no}},
    {0xD1FC, "bne #-8", TForm::branch_cond, "B",
     {.cond = 0x1, .branch_offset = -8, .set_flags = SF::no}},
    {0xDE00, "udf #0", TForm::none, "", {}, Status::unallocated, "undefined"},
    {0xDF00, "svc #0", TForm::none, "", {}, Status::unsupported, "SVC"},
    // A6.2.16 unconditional branch: 11100 offset11.
    {0xE7FE, "b #-4", TForm::branch, "B", {.branch_offset = -4, .set_flags = SF::no}},
    // A6.1: one halfword from each 32-bit prefix class. Refused, never paired up.
    {0xE800, "(first halfword)", TForm::none, "", {}, Status::unsupported, "Thumb-2"},
    {0xF000, "(bl suffix)", TForm::none, "", {}, Status::unsupported, "Thumb-2"},
};

const char* const kFormName[] = {"none",    "shift_imm", "add_sub",   "imm8",
                                 "alu",     "hi_reg",    "branch_exchange",
                                 "pc_load", "load_store", "push_pop", "branch",
                                 "branch_cond"};

// The four forms that write NZCV on every opcode: no S bit exists in their 16-bit encodings, so
// the write is not per-instruction. A6.2.5 is the exception (only CMP writes flags), and the
// loads, stores, push/pop and branches never do. `section` is the A6.2 subsection each rule in
// thumb.cpp cites; this table repeats the citation so the verdict line can name it per form,
// which is why it does not print the four as one range — the numbering is `docs/spikes/S6`.
struct FormPolicy { TForm form; bool always_flags; const char* section; };
constexpr FormPolicy kPolicy[] = {
    {TForm::shift_imm, true, "A6.2.1"},  {TForm::add_sub, true, "A6.2.2"},
    {TForm::imm8, true, "A6.2.3"},       {TForm::alu, true, "A6.2.4"},
    {TForm::hi_reg, false, "A6.2.5"},    {TForm::branch_exchange, false, "A6.2.5"},
    {TForm::pc_load, false, "A6.2.6"},   {TForm::load_store, false, "A6.2.7"},
    {TForm::push_pop, false, "A6.2.14"}, {TForm::branch, false, "A6.2.16"},
    {TForm::branch_cond, false, "A6.2.15"},
};
constexpr std::size_t kFormCount = sizeof(kForms) / sizeof(kForms[0]);
constexpr std::size_t kPolicyCount = sizeof(kPolicy) / sizeof(kPolicy[0]);
constexpr std::size_t kFixtureCount = sizeof(kFixtures) / sizeof(kFixtures[0]);

// The completeness check as a function of the row set, so a mutation can be fed to it: `missing`
// counts implemented forms with no decoded row, `unknown` counts decoded rows naming a form the
// table does not have. A hand-kept mask cannot express either direction.
struct Coverage {
  unsigned missing = 0, unknown = 0;
};
Coverage cover(const Fixture* rows, std::size_t n) {
  Coverage c;
  for (std::size_t i = 0; i < kFormCount; ++i) {
    bool seen = false;
    for (std::size_t r = 0; r < n; ++r)
      if (rows[r].status == Status::ok && rows[r].form == kForms[i]) seen = true;
    if (!seen) ++c.missing;
  }
  for (std::size_t r = 0; r < n; ++r) {
    if (rows[r].status != Status::ok) continue;
    bool known = false;
    for (std::size_t i = 0; i < kFormCount; ++i) known |= kForms[i] == rows[r].form;
    if (!known) ++c.unknown;
  }
  return c;
}

// The reviewer's mutation is "add a form with no row", emulated by dropping each form's rows in
// turn so the check must catch every one; the reverse appends a row naming an absent form.
int self_check() {
  int bad = 0;
  unsigned caught = 0;
  Fixture scratch[kFixtureCount + 1];
  std::memcpy(scratch, kFixtures, sizeof kFixtures);
  for (std::size_t f = 0; f < kFormCount; ++f) {
    std::size_t kept = 0;
    for (std::size_t r = 0; r < kFixtureCount; ++r)
      if (!(kFixtures[r].status == Status::ok && kFixtures[r].form == kForms[f]))
        scratch[kept++] = kFixtures[r];
    const Coverage c = cover(scratch, kept);
    if (c.missing >= 1 && c.unknown == 0) ++caught;
    else std::printf("FAIL: dropping the %s rows did not fail coverage\n",
                     kFormName[std::size_t(kForms[f])]);
  }
  if (caught != kFormCount) ++bad;
  std::printf("self-check: %u of %zu forms caught with no row\n", caught, kFormCount);

  std::memcpy(scratch, kFixtures, sizeof kFixtures);
  scratch[kFixtureCount] = {0x0000, "(invented)", TForm(0x7f), "LSL", {}, Status::ok, ""};
  const Coverage c = cover(scratch, kFixtureCount + 1);
  if (c.unknown == 1 && c.missing == 0)
    std::printf("self-check: a row naming form 0x7f is caught (%u unknown)\n", c.unknown);
  else { std::printf("FAIL: a row naming an unlisted form did not fail coverage\n"); ++bad; }
  std::printf("%s\n", bad ? "COMPLETENESS SELF-CHECK: FAIL" : "COMPLETENESS SELF-CHECK: PASS");
  return bad ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::strcmp(argv[1], "--self-check") == 0) return self_check();

  int bad = 0;
  unsigned flag_forms = 0;
  unsigned flag_confirmed[kPolicyCount] = {};  // decoded rows per always-flag form, by policy index
  std::size_t decoded = 0, unallocated = 0, unsupported = 0;
  for (const Fixture& f : kFixtures) {
    TDecoded d;
    const Status got = recomp::thumb::decode(f.half, &d);
    const char* status =
        got == Status::ok ? "ok" : got == Status::unsupported ? "unsupported" : "unallocated";
    std::printf("%-11s %04x  %-20s %-15s %s\n", status, f.half, f.asm_text,
                kFormName[std::size_t(d.form)], d.reason);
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
    num("cond", d.cond, w.cond);
    num("set_flags", int(d.set_flags), int(w.set_flags));
    num("rd", d.rd, w.rd);  num("rn", d.rn, w.rn);  num("rm", d.rm, w.rm);
    num("shift", int(d.shift), int(w.shift));  num("shift_imm", d.shift_imm, w.shift_imm);
    num("imm", d.imm, w.imm);  num("branch_offset", d.branch_offset, w.branch_offset);
    num("offset", d.offset, w.offset);  num("ls_flags", d.ls_flags, w.ls_flags);
    num("reg_list", d.reg_list, w.reg_list);  num("list_lr", d.list_lr, w.list_lr);
    num("list_pc", d.list_pc, w.list_pc);
    if (got == Status::ok) {
      num("reason (empty on ok)", d.reason != nullptr && d.reason[0] == '\0', 1);
      ++decoded;
    } else {
      // The reason is the deliverable: a refusal that does not name the form is the quiet bug.
      num("reason names the form", std::strstr(d.reason, f.reason) != nullptr, 1);
      (got == Status::unallocated ? unallocated : unsupported) += 1;
    }
    // The form's rule on the decoder's output, not the row's expectation: flags must be stated,
    // and a stated write is what the count below is made of.
    for (std::size_t pi = 0; pi < kPolicyCount; ++pi) {
      const FormPolicy& p = kPolicy[pi];
      if (got != Status::ok || d.form != p.form || !p.always_flags) continue;
      if (d.set_flags != SF::yes) {
        std::printf("FAIL: %04x %-20s form %s always writes flags (%s) but reports none\n",
                    f.half, f.asm_text, kFormName[std::size_t(d.form)], p.section);
        ++bad;
      } else {
        ++flag_confirmed[pi];
      }
    }
  }
  for (std::size_t pi = 0; pi < kPolicyCount; ++pi) {
    const FormPolicy& p = kPolicy[pi];
    if (!p.always_flags) continue;
    if (flag_confirmed[pi] == 0) {  // a pruned decoder loses this form here, and the count drops
      std::printf("FAIL: no decoded row states the %s flag write (%s)\n",
                  kFormName[std::size_t(p.form)], p.section);
      ++bad;
      continue;
    }
    ++flag_forms;
  }
  if (kPolicyCount != kFormCount) {  // a form with no policy is a form nobody decided for
    std::printf("FAIL: the flag-write policy covers %zu of %zu forms\n", kPolicyCount, kFormCount);
    ++bad;
  }

  const Coverage c = cover(kFixtures, kFixtureCount);
  if (c.missing != 0) {  // every implemented form needs a row, or a gap hides in the table
    std::printf("FAIL: %u implemented form(s) have no fixture row\n", c.missing);
    ++bad;
  }
  if (c.unknown != 0) {  // and every row must name a form that exists
    std::printf("FAIL: %u fixture row(s) name a form outside the decode table\n", c.unknown);
    ++bad;
  }
  if (decoded == 0 || unallocated == 0 || unsupported == 0) {
    std::printf("FAIL: need an ok, an unallocated and an unsupported fixture\n");
    ++bad;
  }
  std::printf("FLAGS: %u always-flag forms confirmed on a decoded row:", flag_forms);
  for (std::size_t pi = 0; pi < kPolicyCount; ++pi)
    if (kPolicy[pi].always_flags && flag_confirmed[pi] != 0)
      std::printf(" %s (%s)", kFormName[std::size_t(kPolicy[pi].form)], kPolicy[pi].section);
  std::printf("\n");
  std::printf("THUMB: %zu of %zu fixture halfwords decoded, %zu of %zu forms covered with rows,"
              " %zu refused by name (%zu unallocated, %zu unsupported)\n", decoded, kFixtureCount,
              kFormCount - c.missing, kFormCount, unallocated + unsupported, unallocated,
              unsupported);
  std::printf("%s\n", bad ? "THUMB DECODE TESTS: FAIL" : "THUMB DECODE TESTS: PASS");
  return bad ? 1 : 0;
}
