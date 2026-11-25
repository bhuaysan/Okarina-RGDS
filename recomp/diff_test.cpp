// The differential harness: one set of straight-line sequences, run twice — by recomp/interp
// and by qemu-arm -cpu arm11mpcore — with the fifteen-register file (r0-r14) compared
// byte for byte. r15 is not compared: the interpreter refuses branches, so its pc is
// not a value it computes, and comparing a planted constant proves nothing.
// It tests the *harness*: the sequences are hand-written, no C is generated, nothing is
// ROM-derived. P1's gate is 10 000 generated blocks; this prints no claim to it.
#include <sys/stat.h>
#include <sys/wait.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "interp.h"
#include "isa.h"

namespace {
constexpr uint32_t kBase = recomp::kWindowBase;  // the guest loads where our window starts
constexpr uint32_t kData = 0x10800;              // fixture bytes, the same on both sides
constexpr uint32_t kBuf = 0x10C00;               // the 64-byte register dump
constexpr size_t kHeader = 84;                   // ELF header (52) + one program header (32)
constexpr size_t kDump = 64;                     // r0..r14, then pc
constexpr size_t kCompare = 60;                  // r0..r14 only: see below
constexpr size_t kSetup = 18, kTeardown = 25;    // words before and after a sequence
constexpr const char* kDir = "build/diff-test";  // not build/diff_test: that is the binary
constexpr uint8_t kDataBytes[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

// The guest's own setup and teardown: emitted, never decoded, each named for its section.
// A8.8.66 LDR (literal), A8.8.205 STR, A8.8.114 MSR, A8.8.120 MOV (immediate), A8.8.247 SVC.
// The syscall numbers and the r7 convention are the Linux ARM EABI's, which is the oracle's
// syscall surface and not the 3DS's (docs/toolchain.md).
uint32_t ldr_lit(uint8_t rd, long d) { return 0xE59F0000u | (uint32_t(rd) << 12) | uint32_t(d); }
uint32_t str_lit(uint8_t rt, long d) { return 0xE58F0000u | (uint32_t(rt) << 12) | uint32_t(d); }
uint32_t mov_imm(uint8_t rd, uint32_t imm) { return 0xE3A00000u | (uint32_t(rd) << 12) | imm; }
constexpr uint32_t kMsrFlags = 0xE128F00Cu;  // msr apsr_nzcvq, ip: writes bits 31..28 only
constexpr uint32_t kSvc = 0xEF000000u;

struct Override {
  uint8_t reg = 16;  // 16 == unused, so a short initializer never means "r0 := 0"
  uint32_t value = 0;
};
struct Sequence {
  const char* name = "";
  uint32_t words[3] = {};
  uint8_t count = 1;
  Override init[3] = {};
  uint8_t nzcv = 0;               // bit 3 N, 2 Z, 1 C, 0 V
  const char* refuses = nullptr;  // non-null: we must refuse it, naming this substring
};

// Every word's encoding is A5.2.1/A5.2.3. The pc-relative, unaligned and zero-amount shift
// rows are what a "reasonable" implementation gets wrong, so they are sequences, not notes.
const Sequence kSequences[] = {
    {.name = "shifter-imm", .words = {0xE1A00181, 0xE1A04025, 0xE1A06047}, .count = 3,
     .init = {{1, 0x80000001}, {5, 0x12345678}, {7, 0x80000000}}},  // LSL #3, LSR #32, ASR #32
    {.name = "carry-chain", .words = {0xE0910002, 0xE0A43005}, .count = 2,
     .init = {{1, 0xffffffff}, {2, 1}}},                            // ADDS carry, then ADC
    {.name = "conditional-taken", .words = {0xE1500001, 0xC3A02001}, .count = 2,
     .init = {{0, 5}, {1, 3}}},                                     // CMP, MOVGT taken
    {.name = "conditional-skipped", .words = {0xE1500001, 0xC3A02001}, .count = 2,
     .init = {{0, 3}, {1, 5}}},                                     // the same, MOVGT skipped
    {.name = "flags-seeded-eq", .words = {0x03A00007}, .nzcv = 0x4},  // MOVeq on flags we inject
    {.name = "flags-seeded-ne", .words = {0x03A00007}},               // the same word, Z clear
    {.name = "store-and-reload", .words = {0xE5813004, 0xE5914004, 0xE5D15001}, .count = 3,
     .init = {{1, kData}, {3, 0xdeadbeef}}},                         // STR, then LDR, LDRB
    {.name = "unaligned-word", .words = {0xE5914001}, .init = {{1, kData}}},  // LDR kData+1
    {.name = "pc-relative", .words = {0xE28F5008}},                  // ADD rd, pc, #8
    // The other direction: a form the decoder calls unsupported is refused and named, never
    // executed. LDM is real ARM, so this is our gap, not an UNDEFINED encoding.
    {.name = "ldm-refused", .words = {0xE8B0000E}, .refuses = "block data transfer"},
};

// One table of initial values, read by both sides — the interpreter's state and the guest's
// constant pool. Two lists would let a harness bug look like an instruction bug.
uint32_t reg_init(const Sequence& s, size_t i) {
  for (const Override& o : s.init) {
    if (o.reg == i) return o.value;
  }
  return 0x11110000u + uint32_t(i);
}
uint32_t flags_word(const Sequence& s) {
  return ((s.nzcv & 0x8) ? 0x80000000u : 0u) | ((s.nzcv & 0x4) ? 0x40000000u : 0u) |
         ((s.nzcv & 0x2) ? 0x20000000u : 0u) | ((s.nzcv & 0x1) ? 0x10000000u : 0u);
}
uint32_t seq_addr() { return kBase + uint32_t(kHeader + 4 * kSetup); }
uint32_t pc_after(const Sequence& s) { return seq_addr() + 4u * s.count; }

recomp::State seed(const Sequence& s) {
  recomp::State st;
  for (size_t i = 0; i < 15; ++i) st.r[i] = reg_init(s, i);
  st.n = (s.nzcv & 0x8) != 0; st.z = (s.nzcv & 0x4) != 0;
  st.c = (s.nzcv & 0x2) != 0; st.v = (s.nzcv & 0x1) != 0;
  std::memcpy(st.mem + (kData - kBase), kDataBytes, sizeof kDataBytes);
  return st;
}

// A static ELF32 ARM executable: one read/write/execute PT_LOAD, entry at the first word. No
// libc and no PT_INTERP, so `qemu-arm -cpu arm11mpcore FILE` runs it to the exit syscall.
std::vector<uint8_t> build_guest(const Sequence& s) {
  const size_t ncode = kSetup + s.count + kTeardown;
  const uint32_t consts = kBase + uint32_t(kHeader + 4 * ncode);
  auto at = [](size_t i) { return long(kBase + kHeader + 4 * i); };
  auto off = [](long target, long here) { return target - (here + 8); };  // pc is here + 8
  std::vector<uint32_t> w(ncode, 0);
  for (size_t i = 0; i < 15; ++i) w[i] = ldr_lit(uint8_t(i), off(long(consts + 4 * i), at(i)));
  w[15] = ldr_lit(12, off(long(consts) + 15 * 4, at(15)));  // ip := the flags word
  w[16] = kMsrFlags;
  w[17] = ldr_lit(12, off(long(consts) + 12 * 4, at(17)));  // ip := its real value
  for (size_t i = 0; i < s.count; ++i) w[kSetup + i] = s.words[i];
  size_t k = kSetup + s.count;
  for (uint8_t r = 0; r < 15; ++r, ++k) w[k] = str_lit(r, off(long(kBuf) + 4 * r, at(k)));
  w[k] = ldr_lit(1, off(long(consts) + 17 * 4, at(k)));  // the pc after the block
  ++k; w[k] = str_lit(1, off(long(kBuf) + 60, at(k)));
  ++k; w[k] = ldr_lit(1, off(long(consts) + 16 * 4, at(k)));  // the dump buffer
  ++k; w[k++] = mov_imm(0, 1);                                // write(1, buf, 64)
  w[k++] = mov_imm(2, uint32_t(kDump)); w[k++] = mov_imm(7, 4); w[k++] = kSvc;
  w[k++] = mov_imm(0, 0);                // exit(0)
  w[k++] = mov_imm(7, 1); w[k] = kSvc;

  std::vector<uint8_t> f(kHeader + (kBuf + kDump) - (kBase + kHeader), 0);
  auto put16 = [&f](size_t o, uint16_t v) { f[o] = uint8_t(v); f[o + 1] = uint8_t(v >> 8); };
  auto put32 = [&f](size_t o, uint32_t v) {
    for (int b = 0; b < 4; ++b) f[o + size_t(b)] = uint8_t(v >> (8 * b));
  };
  const char ident[8] = {'\x7f', 'E', 'L', 'F', 1, 1, 1, 0};  // class 32, little-endian, v1
  std::memcpy(f.data(), ident, sizeof ident);
  const uint32_t total = uint32_t(f.size());
  put16(16, 2); put16(18, 40); put32(20, 1);          // ET_EXEC, EM_ARM, e_version
  put32(24, kBase + uint32_t(kHeader));               // e_entry: the first setup word
  put32(28, 52); put32(36, 0x05000000u);              // e_phoff, e_flags (EABI 5)
  put16(40, 52); put16(42, 32); put16(44, 1);         // e_ehsize, e_phentsize, e_phnum
  put32(52, 1); put32(56, 0); put32(60, kBase);       // PT_LOAD, p_offset, p_vaddr
  put32(64, kBase); put32(68, total); put32(72, total);  // p_paddr, p_filesz, p_memsz
  put32(76, 7); put32(80, 0x1000);                    // R|W|X (the sequences store), p_align
  for (size_t i = 0; i < ncode; ++i) put32(kHeader + 4 * i, w[i]);
  for (size_t i = 0; i < 15; ++i) put32(kHeader + 4 * ncode + 4 * i, reg_init(s, i));
  put32(kHeader + 4 * ncode + 60, flags_word(s));   // the constant pool: 15 values, flags,
  put32(kHeader + 4 * ncode + 64, kBuf);            // the dump buffer, then the pc after it
  put32(kHeader + 4 * ncode + 68, pc_after(s));
  std::memcpy(f.data() + kData - kBase, kDataBytes, sizeof kDataBytes);
  return f;
}

// qemu-arm on a non-executable file exits 1 with no output at all (docs/toolchain.md), so
// chmod is part of the invocation; a short read is a harness bug, never a mismatch.
const char* run_oracle(const std::string& path, uint8_t out[kDump]) {
  if (::chmod(path.c_str(), 0755) != 0) return "chmod failed on the guest image";
  FILE* p = ::popen(("qemu-arm -cpu arm11mpcore " + path + " 2>/dev/null").c_str(), "r");
  if (p == nullptr) return "cannot run qemu-arm";
  const size_t got = std::fread(out, 1, kDump, p);
  const int status = ::pclose(p);
  if (got == kDump) return nullptr;
  static char buf[192];
  std::snprintf(buf, sizeof buf,
                "the oracle wrote %zu of %zu bytes (exit %d): a silent non-zero exit is a"
                " harness bug, not a mismatch",
                got, kDump, WIFEXITED(status) ? WEXITSTATUS(status) : -1);
  return buf;
}
}  // namespace

int main(int argc, char** argv) {
  const bool corrupt = argc > 1 && std::strcmp(argv[1], "--corrupt") == 0;
  if (argc > 1 && !corrupt) {
    std::fprintf(stderr, "diff_test: unknown argument %s\n", argv[1]);
    return 2;
  }
  if (::mkdir(kDir, 0755) != 0 && errno != EEXIST) {
    std::printf("DIFFERENTIAL: FAILED (mkdir %s: %s)\n", kDir, std::strerror(errno));
    return 1;
  }

  size_t compared = 0, refused = 0, mismatches = 0;
  for (const Sequence& s : kSequences) {
    recomp::State st = seed(s);
    const recomp::RunResult r = recomp::run_block(&st, s.words, s.count, seq_addr());
    if (s.refuses != nullptr) {  // the refusal direction: name the form, compare nothing
      if (r.outcome == recomp::Outcome::refused && std::strstr(r.reason, s.refuses) != nullptr) {
        std::printf("ok   %-20s refused by name: %s\n", s.name, r.reason);
        ++refused;
      } else {
        std::printf("FAIL %s: wanted a refusal naming \"%s\", got %d (%.60s)\n", s.name,
                    s.refuses, int(r.outcome), r.reason);
        ++mismatches;
      }
      continue;
    }
    if (r.outcome != recomp::Outcome::ok) {
      std::printf("FAIL %s: stopped at word %zu: %s (%.8x)\n", s.name, r.index, r.reason, r.word);
      ++mismatches;
      continue;
    }
    const std::string path = std::string(kDir) + "/" + s.name + ".arm";
    const std::vector<uint8_t> elf = build_guest(s);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr || std::fwrite(elf.data(), 1, elf.size(), f) != elf.size()) {
      std::printf("DIFFERENTIAL: FAILED (cannot write %s)\n", path.c_str());
      return 1;
    }
    std::fclose(f);

    // r15 is deliberately NOT compared. This interpreter refuses any write to pc, so
    // the value there is whichever the harness computes, and a planted constant cannot
    // fail: an earlier version compared it and a wrong pc passed silently.
    uint8_t ours[kDump] = {}, theirs[kDump] = {};
    for (int i = 0; i < 15; ++i) std::memcpy(ours + 4 * i, &st.r[i], 4);
    const char* why = run_oracle(path, theirs);
    if (why != nullptr) {
      std::printf("DIFFERENTIAL: FAILED (%s: %s)\n", s.name, why);
      return 1;
    }
    if (corrupt && compared == 0) {
      theirs[0] ^= 1;  // one bit of one expected value: the comparison has to notice it
      std::printf("corrupt: %s r0 is one bit wrong on purpose\n", s.name);
    }
    ++compared;
    if (std::memcmp(ours, theirs, kCompare) == 0) {
      std::printf("ok   %-20s %u words, 15 registers agree\n", s.name, unsigned(s.count));
      continue;
    }
    for (int i = 0; i < 15; ++i) {  // r15 is not compared: see above
      uint32_t a = 0, b = 0;
      std::memcpy(&a, ours + 4 * i, 4);
      std::memcpy(&b, theirs + 4 * i, 4);
      if (a != b) {
        std::printf("FAIL %s: r%d ours=%.8x oracle=%.8x\n", s.name, i, a, b);
        ++mismatches;
      }
    }
  }

  std::printf("DIFFERENTIAL: %s (%zu compared, %zu refused by name, %zu mismatch%s)\n",
              mismatches == 0 ? "ok" : "FAILED", compared, refused, mismatches,
              mismatches == 1 ? "" : "es");
  return mismatches == 0 ? 0 : 1;
}
