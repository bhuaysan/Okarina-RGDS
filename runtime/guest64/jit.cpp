// The 64-bit guest's translator: the game's ARMv6K/VFPv2 code (ARM state) to AArch64, for devices
// whose CPU has no 32-bit state (the RG DDS). It takes the place of runtime/guest's entry.s,
// patch.cpp and trap.cpp; everything else of the guest process is the same source. Written from
// the ARM Architecture Reference Manual's encodings only (docs/architecture/10-method.md).
//
// A block is translated when it is first reached and stays. One guest thread runs at a time
// (runtime/hle/threads.cpp), so one translator and one code buffer serve all of them. Guest
// addresses are host addresses: a load or store is one host instruction.
//
// Registers while translated code runs:
//   w0-w14     the game's r0-r14, the upper halves always zero
//   x15-x17, x22, x30   scratch (T0-T4); x18 is the platform's and never touched
//   x19        &g_cpu; x20 the table (one u32 per guest word: its code's offset, 0 = not yet
//              translated, which is the offset of the stub that translates it); x25 the code
//   w21        the FPSCR's N Z C V (bits 31-28); the rest of the FPSCR: RM, FZ, DN in the host's
//              FPCR, the exception bits in its FPSR, what is left in g_cpu.fpscr
//   NZCV       the game's; Q and GE are in g_cpu.cpsr
//   v0-v29     s0-s29, one each; s30 and s31 in g_cpu.d[15]; v30, v31 scratch
//
// What the translator does not know ends the run by name ("guest: STOP jit: ..."). Not built, and
// not in the USA image (its .text searched on 2026-12-16): Thumb, SWP, MSR with a constant, QADD's
// family, FPSCR vectors and traps. ASSUMPTION: a branch target with bits 1:0 = 10 does not happen
// (unpredictable on the ARM11 too); it would read the table between two entries.
// A difference kept: LDM, LDRD and VLDR take an address that is not a multiple of 4, where the
// ARM11 and the 32-bit guest end with a data abort. A check would cost a test for each of them.
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <asm/hwcap.h>
#include <sys/auxv.h>
#include <sys/mman.h>

#include <algorithm>
#include <unordered_map>
#include <vector>

#include "../guest/guest.h"

namespace {
typedef uint32_t u32;
typedef uint64_t u64;

constexpr size_t kCodeSize = 64u << 20;
constexpr u64 kTableSpan = 1ull << 32;
u32* g_code = nullptr;
u32* g_p = nullptr;
u32* g_table = nullptr;   // indexed by the guest address itself: one u32 offset per word
u32 g_exec_lo = 0, g_exec_hi = 0;
u64 g_dispatch = 0, g_svc = 0, g_trap = 0;   // offsets of the common stubs
std::unordered_map<u32, std::vector<u32*>> g_links;   // branches waiting for a block
// Where each translated word's code starts, in the order it was written: translated_pc's table.
struct Origin { u32 code, guest; };
Origin* g_origin = nullptr;
u32 g_origins = 0;

enum { T0 = 15, T1 = 16, T2 = 17, T3 = 22, T4 = 30, CPU = 19, TAB = 20, FL = 21, CB = 25, ZR = 31 };
enum { V0 = 30, V1 = 31 };
enum { LSL, LSR, ASR, ROR };
enum { fN = 8, fZ = 4, fC = 2, fV = 1, fAll = 15 };
constexpr u32 oCPSR = offsetof(GuestCpu, cpsr), oFPSCR = offsetof(GuestCpu, fpscr),
              oD = offsetof(GuestCpu, d), oTLS = offsetof(GuestCpu, guest_tls);

void e(u32 w) { *g_p++ = w; }
// A block is translated past a conditional exit, and what follows two exits with opposite
// conditions can be data (the game, 0x003D9A78: a float after popeq, beq). So an unknown word that
// is not the first of its block ends the block before it, and stops the run by name only when the
// game gets there. g_not_first: the word being translated is such a one.
jmp_buf g_before_word;
bool g_not_first = false;
[[noreturn]] void stop(u32 pc, u32 w, const char* what) {
  if (g_not_first) longjmp(g_before_word, 1);
  fprintf(stderr, "guest: STOP jit: %s at 0x%08x word 0x%08x\n", what, pc, w);
  exit(3);
}

// --- AArch64 emitters ---------------------------------------------------------------------
void alu(u32 op, u32 rd, u32 rn, u32 rm, u32 st = 0, u32 am = 0) {
  e(op | (st << 22) | (rm << 16) | (am << 10) | (rn << 5) | rd);
}
constexpr u32 ADD = 0x0B000000, ADDS = 0x2B000000, SUB = 0x4B000000, SUBS = 0x6B000000,
              AND = 0x0A000000, BIC = 0x0A200000, ORR = 0x2A000000, ORN = 0x2A200000,
              EOR = 0x4A000000, ANDS = 0x6A000000, BICS = 0x6A200000, ADC = 0x1A000000,
              ADCS = 0x3A000000, SBC = 0x5A000000, SBCS = 0x7A000000, X = 0x80000000;
void mov(u32 rd, u32 rm) { if (rd != rm) alu(ORR, rd, ZR, rm); }
void imm(u32 rd, u32 v) {
  if ((v & 0xFFFF0000u) == 0) { e(0x52800000u | (v << 5) | rd); return; }
  if ((~v & 0xFFFF0000u) == 0) { e(0x12800000u | ((~v & 0xFFFF) << 5) | rd); return; }
  if ((v & 0xFFFFu) == 0) { e(0x52A00000u | ((v >> 16) << 5) | rd); return; }
  if ((~v & 0xFFFFu) == 0) { e(0x12A00000u | ((~v >> 16) << 5) | rd); return; }
  e(0x52800000u | ((v & 0xFFFF) << 5) | rd);
  e(0x72A00000u | ((v >> 16) << 5) | rd);
}
void ubfx(u32 rd, u32 rn, u32 lsb, u32 n) { e(0x53000000u | (lsb << 16) | ((lsb + n - 1) << 10) | (rn << 5) | rd); }
void sbfx(u32 rd, u32 rn, u32 lsb, u32 n) { e(0x13000000u | (lsb << 16) | ((lsb + n - 1) << 10) | (rn << 5) | rd); }
void ubfxX(u32 rd, u32 rn, u32 lsb, u32 n) { e(0xD3400000u | (lsb << 16) | ((lsb + n - 1) << 10) | (rn << 5) | rd); }
void bfi(u32 rd, u32 rn, u32 lsb, u32 n) { e(0x33000000u | (((32 - lsb) & 31) << 16) | ((n - 1) << 10) | (rn << 5) | rd); }
void lslX(u32 rd, u32 rn, u32 n) { e(0xD3400000u | (((64 - n) & 63) << 16) | ((63 - n) << 10) | (rn << 5) | rd); }
void lsrX(u32 rd, u32 rn, u32 n) { ubfxX(rd, rn, n, 64 - n); }
void cset(u32 rd, u32 c) { e(0x1A9F07E0u | ((c ^ 1) << 12) | rd); }
void mrsN(u32 r) { e(0xD53B4200u | r); }
void msrN(u32 r) { e(0xD51B4200u | r); }
void rmif(u32 rn, u32 ror, u32 mask) { e(0xBA000400u | (ror << 15) | (rn << 5) | mask); }
// add/sub with any constant; flags only with S. scratch: T1 (or `scr`)
void addi(u32 op, u32 rd, u32 rn, u32 v, u32 scr = T1) {   // op: ADD ADDS SUB SUBS
  const u32 base = op == ADD ? 0x11000000u : op == ADDS ? 0x31000000u : op == SUB ? 0x51000000u : 0x71000000u;
  const bool s = op == ADDS || op == SUBS;
  if (!s && v == 0) { mov(rd, rn); return; }
  if (!s && v > 0xFFFFF000u) { addi(op == ADD ? SUB : ADD, rd, rn, 0u - v, scr); return; }
  if (v < 4096) { e(base | (v << 10) | (rn << 5) | rd); return; }
  if ((v & 0xFFF) == 0 && v < (1u << 24)) { e(base | (1u << 22) | ((v >> 12) << 10) | (rn << 5) | rd); return; }
  imm(scr, v);
  alu(op, rd, rn, scr);
}
bool logimm(u32 v, u32* out) {   // one run of ones in a 32-bit element
  if (v == 0 || v == 0xFFFFFFFFu) return false;
  for (u32 r = 0; r < 32; ++r) {
    const u32 x = (v << r) | (r ? v >> (32 - r) : 0);   // x = v rol r; v = x ror r
    if ((x & (x + 1)) == 0) { *out = (r << 16) | (u32(__builtin_popcount(x) - 1) << 10); return true; }
  }
  return false;
}
// width: 0 byte, 1 half, 2 word; opc 0 store, 1 load, 3 load signed to W
void ldst(u32 sz, u32 opc, u32 rt, u32 rn, int32_t off, bool fp = false) {
  const u32 b = (sz << 30) | 0x38000000u | (fp ? 0x04000000u : 0) | (opc << 22) | (rn << 5) | rt;
  if (off >= 0 && (off & ((1 << sz) - 1)) == 0 && (off >> sz) < 4096) e(b | 0x01000000u | (u32(off >> sz) << 10));
  else if (off >= -256 && off < 256) e(b | ((u32(off) & 0x1FF) << 12));
  else { addi(off < 0 ? SUB : ADD, T0, rn, u32(off < 0 ? -off : off), T1); ldst(sz, opc, rt, T0, 0, fp); }
}
void ldstp(bool load, u32 rt, u32 rt2, u32 rn, int32_t off, bool fp = false) {
  e((fp ? 0x2D000000u : 0x29000000u) | (load ? 0x00400000u : 0) | ((u32(off >> 2) & 0x7F) << 15) | (rt2 << 10) | (rn << 5) | rt);
}
u32* hole() { e(0); return g_p - 1; }
void bcond_to(u32* at, u32 c, u32* to) { *at = 0x54000000u | ((u32(to - at) & 0x7FFFF) << 5) | c; }
void cbz_to(u32* at, u32 r, u32* to) { *at = 0x34000000u | ((u32(to - at) & 0x7FFFF) << 5) | r; }
void b_to(u32* at, u32* to) { *at = 0x14000000u | (u32(to - at) & 0x03FFFFFF); }
void bl_off(u64 off) { u32* at = hole(); *at = 0x94000000u | (u32((g_code + off / 4) - at) & 0x03FFFFFF); }
void b_off(u64 off) { u32* at = hole(); b_to(at, g_code + off / 4); }

// --- guest helpers ------------------------------------------------------------------------
u32 rdw(u32 a) { return *reinterpret_cast<const u32*>(u64(a)); }
u32 ror32(u32 v, u32 n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }

u32 cond_reads(u32 c) {
  switch (c >> 1) {
    case 0: return fZ; case 1: return fC; case 2: return fN; case 3: return fV;
    case 4: return fC | fZ; case 5: return fN | fV; case 6: return fN | fZ | fV; default: return 0;
  }
}
// What a word does to the flags: reads, and what it sets for certain (0 when conditional).
struct Fx { u32 use, def; bool end; };
Fx fx(u32 w) {
  const u32 c = w >> 28;
  if (c == 15) return {fAll, 0, true};
  Fx f{cond_reads(c), 0, false};
  const u32 k = (w >> 25) & 7;
  if (k <= 1) {
    const bool regsh = k == 0 && (w & 0x10) && !(w & 0x80), ext = k == 0 && (w & 0x90) == 0x90;
    const u32 op = (w >> 21) & 15; const bool s = w & (1u << 20);
    if (ext) { if ((w & 0x0FC000F0) == 0x90 && s) { f.def = fN | fZ; } if (((w >> 5) & 3) == 0 && s && !(w & 0x01000000) && !f.def) return {fAll, 0, true}; }
    else if (!s && op >= 8 && op <= 11) { return {fAll, 0, true}; }
    else {
      if (op == 5 || op == 6 || op == 7) f.use |= fC;
      if (k == 0 && !regsh && (w & 0xFF0) == 0x060) f.use |= fC;   // RRX
      const bool logical = op <= 1 || op == 8 || op == 9 || op >= 12;
      if (s) {
        if (!logical) f.def = fAll;
        else {
          f.def = fN | fZ;
          const bool carry = k == 1 ? ((w >> 8) & 15) != 0 : regsh ? false : (w & 0xFE0) != 0;
          if (carry) f.def |= fC;
        }
      }
      if (((w >> 12) & 15) == 15 && !(op >= 8 && op <= 11)) return {fAll, 0, true};
    }
  } else if (k == 2 || (k == 3 && !(w & 0x10))) {
    if (k == 3 && (w & 0xFF0) == 0x060) f.use |= fC;
    if ((w & (1u << 20)) && ((w >> 12) & 15) == 15) return {fAll, 0, true};
  } else if (k == 4) {
    if ((w & (1u << 20)) && (w & 0x8000)) return {fAll, 0, true};
  } else if (k == 5 || k == 7) {
    if (k == 7 && !(w & (1u << 24)) && (w & 0x0FFFFFFF) == 0x0EF1FA10) f.def = fAll;   // vmrs APSR
    else if (k == 5 || (w & (1u << 24))) return {fAll, 0, true};
  }
  if (c != 14) f.def = 0;
  return f;
}
// The flags of `want` that may still be read from `pc` on.
u32 live_at(u32 pc, u32 want, int depth) {
  u32 live = 0;
  for (int i = 0; i < 10 && want; ++i, pc += 4) {
    if (pc < g_exec_lo || pc >= g_exec_hi) return live | want;
    const u32 w = rdw(pc);
    const Fx f = fx(w);
    if ((w & 0x0F000000) == 0x0A000000 && (w >> 28) != 15 && depth > 0) {   // B
      live |= f.use & want;
      const u32 t = pc + 8 + u32(int32_t(w << 8) >> 6);
      live |= live_at(t, want & ~live, depth - 1);
      if ((w >> 28) == 14) return live;
      want &= ~live;
      continue;
    }
    live |= f.use & want;
    if (f.end) return live | want;
    want &= ~(f.def | live);
  }
  return live | want;
}

u32* g_inline_dispatch() {   // w15 = target, bit 0 = Thumb (refused in the translator)
  e(0xB8600000u | (T0 << 16) | (2u << 13) | (0u << 12) | (2u << 10) | (TAB << 5) | T1 | 0x00000000u);
  // ldr w16, [x20, w15, uxtw]  (no scale)
  alu(ADD | X, T1, T1, CB);
  e(0xD61F0000u | (T1 << 5));
  return g_p;
}
void dispatch_bx() {   // interworking branch to w15
  u32* t = hole();
  g_inline_dispatch();
  *t = 0x37000000u | ((u32(g_p - t) & 0x3FFF) << 5) | T0;   // tbnz w15, #0, stop stub
  b_off(g_trap);
}
// Ends in a jump to guest address `t`; linked directly once that block exists.
void jump(u32 t) {
  if (g_table[t / 4] != 0) { b_off(g_table[t / 4]); return; }
  u32* at = g_p;
  g_links[t].push_back(at);
  imm(T0, t);
  while (g_p < at + 2) e(0xD503201F);
  b_off(g_dispatch);
}

struct Op2 { u32 reg, st, am; bool is_imm; u32 v; bool carry; };

// The exception bits (IOC DZC OFC UFC IXC, IDC: 0x9F) stand in the host's FPSR while the guest
// runs, at the same places; g_cpu.fpscr has them (and NZCV, w21) clear then.
void read_fpsr(u32 rd, u32 scr) { e(0xD53B4420u | rd); imm(scr, 0x9F); alu(AND, rd, rd, scr); }
// w16 = a whole FPSCR but NZCV: to FPSR, FPCR (RM FZ DN, bits 25-22) and g_cpu. Scratch T2.
void put_fpscr() {
  imm(T2, 0x9F); alu(AND, T2, T2, T1); e(0xD51B4420u | T2);
  imm(T2, 0xF000009Fu); alu(BIC, T1, T1, T2); ldst(2, 0, T1, CPU, oFPSCR);
  ubfx(T1, T1, 22, 4); alu(ORR, T1, ZR, T1, LSL, 22); e(0xD51B4400u | T1);
}
void call(const void* fn);
extern "C" [[noreturn]] void jit_stop_fpscr(u32 pc, u32 value) {
  stop(pc, value, "FPSCR with vectors or traps (the word is the value)");
}

// --- one instruction ----------------------------------------------------------------------
struct Tr {
  u32 pc, w;
  bool ended = false;

  u32 rs(u32 r, u32 scr) { if (r == 15) { imm(scr, pc + 8); return scr; } return r; }

  // logical-S tail: N Z from w(r) already wanted; c_in: bit 0 of T2 is the carry
  void old_flags(u32 keep) { if (keep) mrsN(T4); }
  void put_flags(u32 keep, bool c_from_t2) {
    if (keep) rmif(T4, 28, keep);
    if (c_from_t2) rmif(T2, 63, fC);
  }

  void data(u32 live) {
    const u32 op = (w >> 21) & 15, rn = (w >> 16) & 15, rd = (w >> 12) & 15;
    const bool s = w & (1u << 20), I = w & (1u << 25);
    const bool logical = op <= 1 || op == 8 || op == 9 || op >= 12;
    const bool want_c = s && logical && (live & fC);
    if (rd == 15 && s && !(op >= 8 && op <= 11)) stop(pc, w, "S with pc");
    Op2 o{};
    bool c_t2 = false;
    if (I) {
      const u32 rot = ((w >> 8) & 15) * 2;
      o.is_imm = true; o.v = ror32(w & 0xFF, rot);
      if (rot && want_c) { imm(T2, o.v >> 31); c_t2 = true; }
    } else if (!(w & 0x10)) {
      u32 rm = rs(w & 15, T1), st = (w >> 5) & 3, am = (w >> 7) & 31;
      if (st == LSL || am != 0) {
        if (am && want_c) { ubfx(T2, rm, st == LSL ? 32 - am : am - 1, 1); c_t2 = true; }
        o.reg = rm; o.st = st; o.am = am;
      } else if (st == LSR) {
        if (want_c) { ubfx(T2, rm, 31, 1); c_t2 = true; }
        o.is_imm = true; o.v = 0;
      } else if (st == ASR) {
        if (want_c) { ubfx(T2, rm, 31, 1); c_t2 = true; }
        o.reg = rm; o.st = ASR; o.am = 31;
      } else {   // RRX
        cset(T3, 2);
        if (want_c) { ubfx(T2, rm, 0, 1); c_t2 = true; }
        e(0x13800000u | (rm << 16) | (1 << 10) | (T3 << 5) | T1);
        o.reg = T1;
      }
    } else {   // shift by register
      const u32 rm = rs(w & 15, T1), r = (w >> 8) & 15, st = (w >> 5) & 3;
      ubfx(T2, r, 0, 8);
      if (want_c) cset(T4, 2);
      if (st == ROR) {
        e(0x1AC02C00u | (T2 << 16) | (rm << 5) | T1);
        if (want_c) { u32* h = hole(); ubfx(T4, T1, 31, 1); cbz_to(h, T2, g_p); }
      } else {
        // T3 = the amount, at most 63
        ubfx(T3, T2, 6, 2);
        { u32* h = hole(); imm(T2, 63); cbz_to(h, T3, g_p); }
        if (st == LSL) {
          e(0x9AC02000u | (T2 << 16) | (rm << 5) | T1);
          // 63 gives bit 31 = 0 and bit 32 = 0 for every 32-bit value but the low bit at 63
          if (want_c) { u32* h = hole(); ubfxX(T4, T1, 32, 1); cbz_to(h, T2, g_p); }
          alu(ORR, T1, ZR, T1);   // the upper half cleared
        } else {
          lslX(T1, rm, 32);
          e((st == LSR ? 0x9AC02400u : 0x9AC02800u) | (T2 << 16) | (T1 << 5) | T1);
          if (want_c) { u32* h = hole(); ubfxX(T4, T1, 31, 1); cbz_to(h, T2, g_p); }
          lsrX(T1, T1, 32);
        }
      }
      if (want_c) { mov(T2, T4); c_t2 = true; }
      o.reg = T1;
    }
    // a plain register in T1 when a form needs one
    auto plain = [&]() -> u32 {
      if (o.is_imm) { if (o.v == 0) return ZR; imm(T1, o.v); return T1; }
      if (o.am) { alu(ORR, T1, ZR, o.reg, o.st, o.am); return T1; }
      return o.reg;
    };
    const u32 D = op == 9 ? u32(T3) : (op >= 8 && op <= 11) ? u32(ZR) : rd == 15 ? u32(T0) : rd;
    if (logical) {
      u32 keep = 0;
      if (s) { keep = live & (fV | (c_t2 ? 0 : fC)); old_flags(keep); }
      const u32 N = (op == 13 || op == 15) ? u32(ZR) : rs(rn, T0);
      u32 enc;
      if (op == 13 || op == 15) {   // MOV MVN
        if (o.is_imm) imm(D, op == 13 ? o.v : ~o.v);
        else if (op == 13 && !o.am) mov(D, o.reg);
        else alu(op == 13 ? ORR : ORN, D, ZR, o.reg, o.st, o.am);
        if (s) alu(ANDS, ZR, D, D);
      } else {
        const bool andlike = op == 0 || op == 8 || op == 14;
        u32 v = op == 14 ? ~o.v : o.v;
        if (o.is_imm && logimm(v, &enc)) {
          const u32 b = andlike ? (s ? 0x72000000u : 0x12000000u) : op == 12 ? 0x32000000u : 0x52000000u;
          e(b | enc | (N << 5) | D);
          if (s && !andlike) alu(ANDS, ZR, D, D);
        } else {
          if (o.is_imm) { o.reg = plain(); o.st = o.am = 0; }
          const u32 a = op == 0 || op == 8 ? (s ? ANDS : AND) : op == 14 ? (s ? BICS : BIC) : op == 12 ? ORR : EOR;
          alu(a, D, N, o.reg, o.st, o.am);
          if (s && !andlike) {
            alu(ANDS, ZR, D, D);
          }
        }
      }
      if (s) put_flags(keep, c_t2);
    } else {
      u32 N = rs(rn, T0);
      switch (op) {
        case 2: case 10: case 4: case 11: {   // SUB CMP ADD CMN
          const u32 a = (op == 2 || op == 10) ? (s ? SUBS : SUB) : (s ? ADDS : ADD);
          if (o.is_imm) addi(a, D, N, o.v);
          else if (o.st == ROR && o.am) alu(a, D, N, plain());
          else alu(a, D, N, o.reg, o.st, o.am);
          break;
        }
        case 3: { const u32 m = plain(); alu(s ? SUBS : SUB, D, m, N); break; }   // RSB
        case 5: { const u32 m = plain(); alu(s ? ADCS : ADC, D, N, m); break; }
        case 6: { const u32 m = plain(); alu(s ? SBCS : SBC, D, N, m); break; }
        case 7: { const u32 m = plain(); alu(s ? SBCS : SBC, D, m, N); break; }
      }
    }
    if (rd == 15 && !(op >= 8 && op <= 11)) {   // not interworking: bits 1:0 cleared (ARMv6)
      e(0x121E7400u | (T0 << 5) | T0);   // and w15, w15, #0xfffffffc
      g_inline_dispatch();
      ended = true;
    }
  }

  // w15 = the address of a single transfer; writes the base back through `wb`
  void addr_wb(u32 rn, bool P, bool U, bool W, u32 off_reg, u32 st, u32 am, int32_t off, bool reg,
               u32* base, int32_t* disp, bool* post) {
    const u32 N = rs(rn, T0);
    *post = false;
    if (!reg) {
      if (P && !W) { *base = N; *disp = off; return; }
      if (P) { addi(ADD, T0, N, u32(off)); *base = T0; *disp = 0; *post = true; return; }
      mov(T3, N); addi(ADD, T0, N, u32(off)); *base = T3; *disp = 0; *post = true; return;
    }
    u32 m = off_reg;
    if (st == ROR) {
      if (am == 0) { cset(T3, 2); e(0x13800000u | (m << 16) | (1 << 10) | (T3 << 5) | T1); }
      else alu(ORR, T1, ZR, m, ROR, am);
      m = T1; st = 0; am = 0;
    } else if (st == LSR && am == 0) { m = ZR; st = 0; }
    else if (st == ASR && am == 0) am = 31;
    if (P) { alu(U ? ADD : SUB, T0, N, m, st, am); *base = T0; *disp = 0; *post = W; return; }
    mov(T3, N); alu(U ? ADD : SUB, T0, N, m, st, am); *base = T3; *disp = 0; *post = true;
  }

  void single() {
    const bool I = w & (1u << 25), P = w & (1u << 24), U = w & (1u << 23), B = w & (1u << 22),
               W = w & (1u << 21), L = w & (1u << 20);
    const u32 rn = (w >> 16) & 15, rd = (w >> 12) & 15;
    const int32_t i12 = int32_t(w & 0xFFF) * (U ? 1 : -1);
    if (rn == 15 && !I && L && P && !W && !B && rd != 15) {
      const u32 a = pc + 8 + u32(i12);
      if (a >= g_exec_lo && a + 4 <= g_exec_hi && (a & 3) == 0) { imm(rd, rdw(a)); return; }
    }
    if (!L && rd == 15) stop(pc, w, "store of pc");
    u32 base; int32_t disp; bool post;
    addr_wb(rn, P, U, W || !P, w & 15, (w >> 5) & 3, (w >> 7) & 31, i12, I, &base, &disp, &post);
    const u32 t = L ? u32(rd == 15 || (post && rd == rn) ? T1 : rd) : rd;
    if (post && L) {   // the new base is in T0 and survives (disp is 0)
      ldst(B ? 0 : 2, 1, T1, base, 0);
      mov(rn, T0);
      if (rd == 15) { mov(T0, T1); } else mov(rd, T1);
    } else {
      ldst(B ? 0 : 2, L ? 1 : 0, t, base, disp);
      if (post) mov(rn, T0);
      if (L && rd == 15) mov(T0, T1);
    }
    if (L && rd == 15) { dispatch_bx(); ended = true; }
  }

  void extra() {   // halfword, signed, dual
    const bool P = w & (1u << 24), U = w & (1u << 23), I = w & (1u << 22), W = w & (1u << 21), L = w & (1u << 20);
    const u32 rn = (w >> 16) & 15, rd = (w >> 12) & 15, sh = (w >> 5) & 3;
    const int32_t i8 = int32_t(((w >> 4) & 0xF0) | (w & 15)) * (U ? 1 : -1);
    if (rd == 15) stop(pc, w, "halfword with pc");
    u32 base; int32_t disp; bool post;
    addr_wb(rn, P, U, W || !P, w & 15, 0, 0, i8, !I, &base, &disp, &post);
    const bool dual = !L && sh >= 2;
    if (dual) {
      const bool load = sh == 2;
      if (disp < -256 || disp > 252) stop(pc, w, "dual offset");
      if (disp & 3) { addi(ADD, T0, base, u32(disp)); base = T0; disp = 0; }
      if (load && post && (rd == rn || rd + 1 == rn)) stop(pc, w, "dual base in list");
      if (rd & 1) stop(pc, w, "dual odd register");
      if (rd == 14) stop(pc, w, "dual r14");
      ldstp(load, rd, rd + 1, base, disp);
      if (post) mov(rn, T0);
      return;
    }
    const u32 sz = sh == 2 ? 0 : 1, opc = !L ? 0 : sh == 1 ? 1 : 3;
    if (post && L) { ldst(sz, opc, T1, base, 0); mov(rn, T0); mov(rd, T1); return; }
    ldst(sz, opc, rd, base, disp);
    if (post) mov(rn, T0);
  }

  void multiple() {
    const bool P = w & (1u << 24), U = w & (1u << 23), S = w & (1u << 22), W = w & (1u << 21), L = w & (1u << 20);
    const u32 rn = (w >> 16) & 15, list = w & 0xFFFF, n = u32(__builtin_popcount(list));
    if (S || rn == 15 || n == 0) stop(pc, w, "ldm form");
    const int32_t lo = U ? (P ? 4 : 0) : (P ? -int32_t(4 * n) : -int32_t(4 * n) + 4);
    u32 r[16], k = 0;
    for (u32 i = 0; i < 16; ++i) if (list & (1u << i)) r[k++] = i == 15 ? u32(T1) : i;
    if (!L && (list & 0x8000)) stop(pc, w, "stm with pc");
    if (!L) {   // the stored base is the old one
      for (u32 i = 0; i < n; i += 2) {
        const int32_t o = lo + int32_t(4 * i);
        if (i + 1 < n) ldstp(false, r[i], r[i + 1], rn, o); else ldst(2, 0, r[i], rn, o);
      }
      if (W) addi(U ? ADD : SUB, rn, rn, 4 * n);
      return;
    }
    mov(T0, rn);
    if (W && !(list & (1u << rn))) addi(U ? ADD : SUB, rn, rn, 4 * n);
    for (u32 i = 0; i < n; i += 2) {
      const int32_t o = lo + int32_t(4 * i);
      if (i + 1 < n) ldstp(true, r[i], r[i + 1], T0, o); else ldst(2, 1, r[i], T0, o);
    }
    if (list & 0x8000) { mov(T0, T1); dispatch_bx(); ended = true; }
  }

  void mul(u32 live) {
    const u32 op = (w >> 21) & 7, hi = (w >> 16) & 15, lo = (w >> 12) & 15, rsr = (w >> 8) & 15, rm = w & 15;
    const bool s = w & (1u << 20);
    if (s && op > 1) stop(pc, w, "long multiply with S");
    if (op == 0 && lo != 0) stop(pc, w, "multiply");
    const u32 keep = s ? live & (fC | fV) : 0;
    switch (op) {
      case 0: e(0x1B007C00u | (rsr << 16) | (rm << 5) | hi); break;
      case 1: e(0x1B000000u | (rsr << 16) | (lo << 10) | (rm << 5) | hi); break;
      case 2:   // UMAAL: rm * rs + hi + lo
        e(0x9BA00000u | (rsr << 16) | (lo << 10) | (rm << 5) | T1);
        alu(ADD | X, T1, T1, hi);
        mov(lo, T1); lsrX(hi, T1, 32); break;
      case 4: case 6:
        e((op == 4 ? 0x9BA07C00u : 0x9B207C00u) | (rsr << 16) | (rm << 5) | T1);
        alu(ORR, lo, ZR, T1); lsrX(hi, T1, 32); break;
      case 5: case 7:
        alu(ORR | X, T2, lo, hi, LSL, 32);
        e((op == 5 ? 0x9BA00000u : 0x9B200000u) | (rsr << 16) | (T2 << 10) | (rm << 5) | T1);
        alu(ORR, lo, ZR, T1); lsrX(hi, T1, 32); break;
      default: stop(pc, w, "multiply");
    }
    if (s) { old_flags(keep); alu(ANDS, ZR, hi, hi); put_flags(keep, false); }
  }

  // The sticky Q flag (g_cpu.cpsr bit 27; MRS reads it there). No host flag is touched.
  void set_q() {
    u32 enc = 0; logimm(1u << 27, &enc);
    ldst(2, 1, T2, CPU, oCPSR); e(0x32000000u | enc | (T2 << 5) | T2); ldst(2, 0, T2, CPU, oCPSR);
  }
  // x16 = a sum of at most 33 signed bits: Q when it is not a signed 32-bit number (bit 31 and
  // bit 32 differ).
  void q_if_wide() {
    alu(EOR | X, T2, T1, T1, LSR, 1);
    u32* h = hole();
    set_q();
    *h = 0x36000000u | (31u << 19) | ((u32(g_p - h) & 0x3FFF) << 5) | T2;   // tbz w17, #31
  }
  void add_sx(u32 acc) { e(0x8B20C000u | (acc << 16) | (T1 << 5) | T1); }   // add x16, x16, wacc, sxtw
  void half(u32 to, u32 r, bool top) { sbfx(to, r, top ? 16 : 0, 16); }
  void misc() {   // bits 27-23 = 00010, S = 0
    const u32 op = (w >> 21) & 3, k = (w >> 4) & 15, rd = (w >> 12) & 15, rn = (w >> 16) & 15, rm = w & 15, r = (w >> 8) & 15;
    if (k == 1 && op == 1) { mov(T0, rs(rm, T0)); dispatch_bx(); ended = true; return; }   // BX
    if (k == 3 && op == 1) { mov(T0, rm); imm(14, pc + 4); dispatch_bx(); ended = true; return; }   // BLX
    if (k == 1 && op == 3) { e(0x5AC01000u | (rm << 5) | rd); return; }   // CLZ
    if (k == 0 && op == 0) {   // MRS
      ldst(2, 1, T1, CPU, oCPSR); mrsN(T2); lsrX(T2, T2, 28); bfi(T1, T2, 28, 4);
      { u32 enc = 0; logimm(0x10, &enc); e(0x32000000u | enc | (T1 << 5) | rd); }   // mode: User
      return;
    }
    if (k == 0 && op == 1) {   // MSR
      if (w & (3u << 16)) stop(pc, w, "MSR control");
      ldst(2, 1, T1, CPU, oCPSR);
      if (w & (1u << 18)) { ubfx(T2, rm, 16, 4); bfi(T1, T2, 16, 4); }
      if (w & (1u << 19)) { ubfx(T2, rm, 27, 1); bfi(T1, T2, 27, 1); msrN(rm); }
      ldst(2, 0, T1, CPU, oCPSR); return;
    }
    if ((k & 9) == 8) {
      const bool x = k & 2, y = k & 4;
      // here rd field (19-16) is the result, rd (15-12) the accumulator
      if (op == 3) { half(T1, rm, x); half(T2, r, y); e(0x1B007C00u | (T2 << 16) | (T1 << 5) | rn); return; }
      if (op == 0) { half(T1, rm, x); half(T2, r, y);   // SMLAxy
        e(0x9B207C00u | (T2 << 16) | (T1 << 5) | T1); add_sx(rd); q_if_wide(); mov(rn, T1); return;
      }
      if (op == 1) {   // SMULW / SMLAW: bit 5 set = SMULW
        half(T2, r, y); e(0x9B207C00u | (T2 << 16) | (rm << 5) | T1); e(0x93400000u | (16u << 16) | (47u << 10) | (T1 << 5) | T1);   // sbfx x16, x16, #16, #32
        if (!x) { add_sx(rd); q_if_wide(); }
        mov(rn, T1);
        return;
      }
      half(T1, rm, x); half(T2, r, y);   // SMLALxy: hi = rn, lo = rd
      alu(ORR | X, T3, rd, rn, LSL, 32);
      e(0x9B200000u | (T2 << 16) | (T3 << 10) | (T1 << 5) | T1);
      alu(ORR, rd, ZR, T1); lsrX(rn, T1, 32); return;
    }
    stop(pc, w, "misc");
  }

  void sync() {   // LDREX STREX family, SWP
    const u32 op = (w >> 20) & 15, rn = (w >> 16) & 15, rd = (w >> 12) & 15, rt = w & 15;
    const u32 sz[4] = {0x80000000u, 0, 0, 0x40000000u};
    if (op < 8) stop(pc, w, "SWP");
    const u32 k = (op >> 1) & 3;
    if ((w & 0xF00) != 0xF00 || ((op & 1) && rt != 15)) stop(pc, w, "exclusive form");
    if (k == 1) {
      if ((op & 1 ? rd : rt) & 1) stop(pc, w, "dual odd register");
      if (op & 1) e(0x887F0000u | ((rd + 1) << 10) | (rn << 5) | rd);
      else e(0x88200000u | (rd << 16) | ((rt + 1) << 10) | (rn << 5) | rt);
      return;
    }
    if (op & 1) e(0x085F7C00u | sz[k] | (rn << 5) | rd);
    else if (rd == rn || rd == rt) stop(pc, w, "STREX form");
    else e(0x08007C00u | sz[k] | (rd << 16) | (rn << 5) | rt);
  }

  void media() {
    const u32 op1 = (w >> 20) & 31, op2 = (w >> 5) & 7, rn = (w >> 16) & 15, rd = (w >> 12) & 15, rm = w & 15;
    if ((op1 & 0x18) == 8 && op2 == 3) {   // extends
      const u32 rot = ((w >> 10) & 3) * 8, k = op1 & 7;
      u32 m = rm;
      if (k == 0 || k == 4) {   // SXTB16 UXTB16
        if (rot) { alu(ORR, T1, ZR, rm, ROR, rot); m = T1; }
        if (k == 4) { e(0x12000000u | (0x00u << 16) | (0x27u << 10) | (m << 5) | T1); }   // and #0x00ff00ff
        else { sbfx(T2, m, 16, 8); sbfx(T1, m, 0, 8); bfi(T1, T2, 16, 16); }
        if (rn != 15) { alu(ADD, T2, rn, T1); ubfx(T3, rn, 16, 16); alu(ADD, T3, T3, T1, LSR, 16); bfi(T2, T3, 16, 16); mov(rd, T2); }
        else mov(rd, T1);
        return;
      }
      const u32 n = (k & 1) ? 16 : 8; const bool sgn = k < 4;
      u32 lsb = rot;
      if (rot + n > 32) { alu(ORR, T1, ZR, rm, ROR, rot); m = T1; lsb = 0; }
      const u32 to = rn == 15 ? rd : u32(T1);
      if (sgn) sbfx(to, m, lsb, n); else ubfx(to, m, lsb, n);
      if (rn != 15) alu(ADD, rd, rn, T1);
      return;
    }
    if (op1 == 0x0B && op2 == 1) { e(0x5AC00800u | (rm << 5) | rd); return; }   // REV
    if (op1 == 0x0B && op2 == 5) { e(0x5AC00400u | (rm << 5) | rd); return; }   // REV16
    if (op1 == 0x0F && op2 == 5) { e(0x5AC00400u | (rm << 5) | T1); sbfx(rd, T1, 0, 16); return; }
    if (op1 == 0x08 && !(op2 & 1)) {   // PKH
      const u32 am = (w >> 7) & 31;
      if (w & 0x40) { alu(ORR, T1, ZR, rm, ASR, am ? am : 31); mov(T2, rn); bfi(T2, T1, 0, 16); }
      else { alu(ORR, T1, ZR, rm, LSL, am); ubfx(T1, T1, 16, 16); mov(T2, rn); bfi(T2, T1, 16, 16); }
      mov(rd, T2); return;
    }
    if (((op1 & 0x1E) == 0x0A || (op1 & 0x1E) == 0x0E) && !(op2 & 1)) {   // SSAT USAT
      const bool u = op1 & 4; const u32 sat = (w >> 16) & 31, am = (w >> 7) & 31;
      if (w & 0x40) sbfx(T1, rm, am ? am : 31, am ? 32 - am : 1); else alu(ORR, T1, ZR, rm, LSL, am);
      mrsN(T4); mov(T3, T1);
      const u32 hi = u ? (sat ? (0xFFFFFFFFu >> (32 - sat)) : 0) : (0x7FFFFFFFu >> (31 - sat));
      const u32 lo = u ? 0 : ~hi;
      imm(T2, hi); alu(SUBS, ZR, T1, T2); e(0x1A800000u | (T2 << 16) | (13u << 12) | (T1 << 5) | T1);  // csel le
      imm(T2, lo); alu(SUBS, ZR, T1, T2); e(0x1A800000u | (T2 << 16) | (10u << 12) | (T1 << 5) | T1);  // csel ge
      msrN(T4);
      alu(EOR, T2, T1, T3); { u32* h = hole(); set_q(); cbz_to(h, T2, g_p); }
      mov(rd, T1); return;
    }
    if (op1 == 0x10 && (op2 == 0 || op2 == 1 || op2 == 2 || op2 == 3)) {   // SMLAD SMLSD SMUAD SMUSD
      const u32 res = rn, acc = rd, r = (w >> 8) & 15; const bool x = op2 & 1, sub = op2 & 2;
      half(T1, rm, false); half(T2, r, x); e(0x9B207C00u | (T2 << 16) | (T1 << 5) | T1);
      half(T3, rm, true); half(T2, r, !x);
      e((sub ? 0x9B208000u : 0x9B200000u) | (T2 << 16) | (T1 << 10) | (T3 << 5) | T1);
      if (acc != 15) add_sx(acc);
      if (acc != 15 || !sub) q_if_wide();
      mov(res, T1);
      return;
    }
    if (op1 == 0x15 && (op2 == 0 || op2 == 1 || op2 == 6 || op2 == 7)) {   // SMMUL SMMLA SMMLS
      const u32 res = rn, acc = rd, r = (w >> 8) & 15;
      e(0x9B207C00u | (r << 16) | (rm << 5) | T1);
      if (acc != 15) { lslX(T2, acc, 32); alu((op2 & 4 ? SUB : ADD) | X, T1, T2, T1); }
      if (op2 & 1) { imm(T2, 0x80000000u); alu(ADD | X, T1, T1, T2); }
      lsrX(res, T1, 32); return;
    }
    if (op1 == 0x18 && op2 == 0) {   // USAD8 USADA8
      const u32 res = rn, acc = rd, r = (w >> 8) & 15;
      mrsN(T4); mov(T3, ZR);
      for (u32 i = 0; i < 4; ++i) {
        ubfx(T1, rm, 8 * i, 8); ubfx(T2, r, 8 * i, 8); alu(SUBS, T1, T1, T2);
        e(0x5A800400u | (T1 << 16) | (10u << 12) | (T1 << 5) | T1);   // cneg if lt: csneg w,w,w,ge
        alu(ADD, T3, T3, T1);
      }
      msrN(T4);
      if (acc != 15) alu(ADD, res, T3, acc); else mov(res, T3);
      return;
    }
    if (op1 < 8 && (op1 & 3) && (op2 == 0 || op2 == 3 || op2 == 4 || op2 == 7)) {   // parallel add and subtract
      const bool u = op1 & 4, sub = op2 & 3, b = op2 & 4; const u32 k = op1 & 3;
      const u32 q = (u ? 0x20000000u : 0) | (b ? 0 : 1u << 22);
      e(0x1E270000u | (rn << 5) | V0); e(0x1E270000u | (rm << 5) | V1);
      auto v3 = [&](u32 o, u32 d, u32 n, u32 m) { e(o | (m << 16) | (n << 5) | d); };
      if (k != 1) {
        v3((k == 2 ? 0x0E200C00u : 0x0E200400u) | (sub ? 0x2000u : 0) | q, V0, V0, V1);
        e(0x1E260000u | (V0 << 5) | rd); return;
      }
      // the result from the general registers' copies, then GE
      const u32 sz = b ? 0 : 1u << 22;
      v3((sub ? 0x2E208400u : 0x0E208400u) | sz, V0, V0, V1);
      e(0x1E260000u | (V0 << 5) | T1);
      e(0x1E270000u | (rn << 5) | V0);
      if (!u) { v3(0x0E200400u | (sub ? 0x2000u : 0) | sz, V0, V0, V1); e(0x2E208800u | sz | (V0 << 5) | V0); }   // cmge #0
      else if (sub) v3(0x2E203C00u | sz, V0, V0, V1);       // cmhs rn, rm
      else { e(0x1E270000u | (T1 << 5) | V1); v3(0x2E203400u | sz, V0, V0, V1); }   // cmhi rn, result
      e(0x1E260000u | (V0 << 5) | T2);
      mov(rd, T1);
      imm(T1, 0x08040201u); alu(AND, T2, T2, T1);
      alu(ORR, T2, T2, T2, LSR, 16); alu(ORR, T2, T2, T2, LSR, 8);
      ldst(2, 1, T1, CPU, oCPSR); bfi(T1, T2, 16, 4); ldst(2, 0, T1, CPU, oCPSR);
      return;
    }
    if (op1 == 8 && op2 == 5) {   // SEL
      ldst(2, 1, T1, CPU, oCPSR); ubfx(T1, T1, 16, 4);
      imm(T2, 0x01010101u); e(0x1B007C00u | (T2 << 16) | (T1 << 5) | T1);
      imm(T2, 0x08040201u); alu(AND, T1, T1, T2);
      e(0x1E270000u | (T1 << 5) | V0); e(0x0E208C00u | (V0 << 16) | (V0 << 5) | V0);   // cmtst
      e(0x1E260000u | (V0 << 5) | T2);
      alu(AND, T1, rn, T2); alu(BIC, T3, rm, T2); alu(ORR, rd, T1, T3);
      return;
    }
    stop(pc, w, "media");
  }

  // --- VFP ---
  u32 fs(u32 s, u32 scr) { if (s < 30) return s; ldst(2, 1, scr, CPU, int32_t(oD + 4 * s), true); return scr; }
  void fput(u32 s, u32 v) {
    if (s >= 30) ldst(2, 0, v, CPU, int32_t(oD + 4 * s), true);
    else if (s != v) e(0x1E204000u | (v << 5) | s);
  }
  u32 fdst(u32 s) { return s < 30 ? s : u32(V0); }
  void fd(u32 d, u32 v) {   // v = d<d>
    if (d == 15) { e(0xFD400000u | ((oD + 120) / 8 << 10) | (CPU << 5) | v); return; }
    e(0x1E204000u | ((2 * d) << 5) | v);
    e(0x6E0C0400u | ((2 * d + 1) << 5) | v);   // ins v.s[1], vn.s[0]
  }
  void fdput(u32 d, u32 v) {
    if (d == 15) { e(0xFD000000u | ((oD + 120) / 8 << 10) | (CPU << 5) | v); return; }
    e(0x5E0C0400u | (v << 5) | (2 * d + 1));   // mov s, v.s[1]
    e(0x1E204000u | (v << 5) | (2 * d));
  }

  void vfp_op(u32 live, u32* skip) {
    const bool dbl = w & 0x100;
    const u32 op = ((w >> 20) & 0xB) | ((w >> 4) & 4);   // p . q r with bit 6 in place of D
    const u32 Dd = (w >> 12) & 15, Nn = (w >> 16) & 15, Mm = w & 15;
    const u32 sd = Dd * 2 + ((w >> 22) & 1), sn = Nn * 2 + ((w >> 7) & 1), sm = Mm * 2 + ((w >> 5) & 1);
    if (dbl && op != 15 && ((w >> 22) & 1 || (w >> 7) & 1 || (w >> 5) & 1)) stop(pc, w, "d16-d31");
    const u32 F = dbl ? 0x00400000u : 0;
    // op bits: 8 = bit 23, 4 = bit 6, 2 = bit 21, 1 = bit 20
    if (op != (8 | 2 | 1) && op != 15) {
      u32 n, m;
      if (dbl) { fd(Nn, V0); fd(Mm, V1); n = V0; m = V1; } else { n = fs(sn, V0); m = fs(sm, V1); }
      auto bin = [&](u32 o, u32 d, u32 a, u32 b) { e(o | F | (b << 16) | (a << 5) | d); };
      const u32 FMUL = 0x1E200800, FADDo = 0x1E202800, FSUBo = 0x1E203800, FDIVo = 0x1E201800, FNMULo = 0x1E208800, FNEGo = 0x1E214000;
      u32 r = dbl ? u32(V0) : fdst(sd);
      switch (op) {
        case 0: case 4: case 1: case 5: {
          // The manual negates the product and the accumulator as values and then adds, with the
          // accumulator first: a NaN's sign and which of two NaNs comes out depend on it.
          bin(op & 4 ? FNMULo : FMUL, V0, n, m);   // VMLS, VNMLA: -(n * m)
          u32 d; if (dbl) { fd(Dd, V1); d = V1; } else d = fs(sd, V1);
          if (op & 1) { e(FNEGo | F | (d << 5) | V1); d = V1; }   // VNMLS, VNMLA: -d
          bin(FADDo, r, d, V0);
          break;
        }
        case 2: bin(FMUL, r, n, m); break;
        case 6: bin(FNMULo, r, n, m); break;
        case 3: bin(FADDo, r, n, m); break;
        case 7: bin(FSUBo, r, n, m); break;
        case 8: bin(FDIVo, r, n, m); break;
        default: stop(pc, w, "vfp op");
      }
      if (dbl) fdput(Dd, V0); else fput(sd, r);
      return;
    }
    if (op != 15) stop(pc, w, "vmov immediate");
    const bool b7 = w & 0x80;
    const u32 x = Nn;
    // Which of the two registers is a double: d16-d31 have the bit that a single's number uses.
    const bool dd = x == 7 ? !dbl : x < 12 && dbl, dm = x == 8 ? false : dbl;
    if ((dd && (w >> 22) & 1) || (dm && x != 5 && (w >> 5) & 1)) stop(pc, w, "d16-d31");
    auto src = [&](u32 scr) -> u32 { if (dbl) { fd(Mm, scr); return scr; } return fs(sm, scr); };
    auto un = [&](u32 o) { const u32 m = src(V1); const u32 r = dbl ? u32(V0) : fdst(sd); e(o | F | (m << 5) | r); if (dbl) fdput(Dd, V0); else fput(sd, r); };
    switch (x) {
      case 0: un(b7 ? 0x1E20C000u : 0x1E204000u); return;
      case 1: un(b7 ? 0x1E21C000u : 0x1E214000u); return;
      case 4: case 5: {
        const bool fuse = (w >> 28) == 14 && pc + 8 <= g_exec_hi && rdw(pc + 4) == 0xEEF1FA10u;
        const u32 lv = fuse ? 0 : live;
        u32 d, m = 0;
        if (dbl) { fd(Dd, V0); d = V0; if (x == 4) { fd(Mm, V1); m = V1; } }
        else { d = fs(sd, V0); if (x == 4) m = fs(sm, V1); }
        if (lv) mrsN(T4);
        e(0x1E202000u | F | (m << 16) | (d << 5) | (b7 ? 0x10 : 0) | (x == 5 ? 8 : 0));
        mrsN(FL);
        if (fuse) *skip = 1; else if (lv) msrN(T4);
        return;
      }
      case 7: {   // VCVT between sizes: dbl = the source's size
        if (dbl) { fd(Mm, V1); e(0x1E624000u | (V1 << 5) | V0); fput(sd, V0); }
        else { const u32 m = fs(sm, V1); e(0x1E22C000u | (m << 5) | V0); fdput(Dd, V0); }
        return;
      }
      case 8: {
        const u32 m = fs(sm, V1);
        if (dbl) { e(0x1E260000u | (m << 5) | T1); e((b7 ? 0x1E620000u : 0x1E630000u) | (T1 << 5) | V0); fdput(Dd, V0); }
        else { const u32 r = fdst(sd); e((b7 ? 0x5E21D800u : 0x7E21D800u) | (m << 5) | r); fput(sd, r); }
        return;
      }
      case 12: case 13: {
        u32 m = src(V1);
        // VCVTR: rounded first (frintx tells inexact), then converted; an invalid conversion is
        // told alone, so the exception bits of the two are taken apart from those before.
        if (!b7) {
          read_fpsr(T4, T1); e(0xD51B4420u | ZR);
          e(0x1E274000u | F | (m << 5) | V1); m = V1;
        }
        if (dbl) { e((x == 13 ? 0x1E780000u : 0x1E790000u) | (m << 5) | T1); e(0x1E270000u | (T1 << 5) | V0); fput(sd, V0); }
        else { const u32 r = fdst(sd); e((x == 13 ? 0x5EA1B800u : 0x7EA1B800u) | (m << 5) | r); fput(sd, r); }
        if (!b7) {
          read_fpsr(T2, T1); alu(BIC, T2, T2, T2, LSL, 4);   // IOC (bit 0) takes IXC (bit 4) away
          alu(ORR, T2, T2, T4); e(0xD51B4420u | T2);
        }
        return;
      }
      default: stop(pc, w, "vfp extension op");
    }
  }

  void vfp_mem() {
    const bool dbl = w & 0x100, P = w & (1u << 24), U = w & (1u << 23), W = w & (1u << 21), L = w & (1u << 20);
    const u32 rn = (w >> 16) & 15, i8 = w & 0xFF, Dd = (w >> 12) & 15, D = (w >> 22) & 1;
    if (!P && !U && !W) {   // VMOV two core registers
      if (!D || (w & 0xD0) != 0x10 || (dbl && (w & 0x20))) stop(pc, w, "coprocessor transfer");
      const u32 rt = Dd, rt2 = rn, m = w & 15, M = (w >> 5) & 1;
      const u32 s0 = dbl ? 2 * m : 2 * m + M;
      for (u32 i = 0; i < 2; ++i) {
        const u32 r = i ? rt2 : rt;
        if (L) { const u32 v = fs(s0 + i, V0); e(0x1E260000u | (v << 5) | r); }
        else { const u32 v = fdst(s0 + i); e(0x1E270000u | (r << 5) | v); fput(s0 + i, v); }
      }
      return;
    }
    if (dbl && D) stop(pc, w, "d16-d31");
    const u32 first = dbl ? 2 * Dd : 2 * Dd + D;
    if (P && !W) {
      const int32_t off = int32_t(i8 * 4) * (U ? 1 : -1);
      const u32 a = pc + 8 + u32(off), words = dbl ? 2 : 1;
      if (rn == 15 && L && (a & 3) == 0 && a >= g_exec_lo && a + 4 * words <= g_exec_hi) {   // a literal
        for (u32 i = 0; i < (dbl ? 2u : 1u); ++i) {
          const u32 v = fdst(first + i), k = rdw(a + 4 * i);
          if (k) { imm(T1, k); e(0x1E270000u | (T1 << 5) | v); } else e(0x1E270000u | (ZR << 5) | v);
          fput(first + i, v);
        }
        return;
      }
      const u32 N = rs(rn, T3);
      for (u32 i = 0; i < (dbl ? 2u : 1u); ++i) {
        if (L) { const u32 v = fdst(first + i); ldst(2, 1, v, N, off + int32_t(4 * i), true); fput(first + i, v); }
        else { const u32 v = fs(first + i, V0); ldst(2, 0, v, N, off + int32_t(4 * i), true); }
      }
      return;
    }
    const u32 n = dbl ? (i8 & ~1u) : i8;
    if (rn == 15) stop(pc, w, "vldm pc");
    if (P == U) stop(pc, w, "vldm form");
    if (P) addi(SUB, T3, rn, i8 * 4); else mov(T3, rn);
    if (P && W && L) mov(rn, T3);
    for (u32 i = 0; i < n;) {
      const u32 s = first + i; const int32_t o = int32_t(4 * i);
      if (s > 31) stop(pc, w, "vldm list");
      if (i + 1 < n && s + 1 < 30) { ldstp(L, s, s + 1, T3, o, true); i += 2; continue; }
      if (L) { const u32 v = fdst(s); ldst(2, 1, v, T3, o, true); fput(s, v); } else ldst(2, 0, fs(s, V0), T3, o, true);
      ++i;
    }
    if (W) { if (P) { if (!L) mov(rn, T3); } else addi(ADD, rn, rn, i8 * 4); }
  }

  void vfp_core() {   // MCR/MRC cp10 cp11
    const bool L = w & (1u << 20), dbl = w & 0x100; const u32 op = (w >> 21) & 7, rt = (w >> 12) & 15, n = (w >> 16) & 15;
    if (op == 7 && !dbl) {
      if (n != 1) stop(pc, w, "vmrs register");
      if (L) {
        if (rt == 15) { msrN(FL); return; }
        ldst(2, 1, T1, CPU, oFPSCR); alu(ORR, T1, T1, FL); read_fpsr(T2, T3); alu(ORR, rt, T1, T2); return;
      }
      // Vectors (LEN, STRIDE) and exception traps are not built; the game writes 0x03000000 once.
      imm(T2, 0x00379F00u); alu(AND, T2, T2, rt);
      { u32* h = hole(); mov(T3, rt); imm(0, pc); mov(1, T3);
        call(reinterpret_cast<const void*>(&jit_stop_fpscr)); cbz_to(h, T2, g_p); }
      e(0x12000000u | (4u << 16) | (3u << 10) | (rt << 5) | FL);   // and w21, rt, #0xf0000000
      mov(T1, rt); put_fpscr();
      return;
    }
    u32 s;
    if (!dbl) { if (op) stop(pc, w, "vmov core"); s = 2 * n + ((w >> 7) & 1); }
    else { if (op > 1 || (w & 0xE0)) stop(pc, w, "vmov core d"); s = 2 * n + op; }
    if (L) { const u32 v = fs(s, V0); e(0x1E260000u | (v << 5) | rt); }
    else { const u32 v = fdst(s); e(0x1E270000u | (rt << 5) | v); fput(s, v); }
  }

  // emits the word without its condition; returns through `ended` when nothing follows
  void body(u32 live, u32* skip) {
    if (pc == kStubBase) { b_off(g_trap); ended = true; return; }
    if ((w >> 28) == 15) {
      if (w == 0xF57FF01Fu) { e(0xD5033F5Fu); return; }
      if ((w & 0x0D70F000u) == 0x0550F000u) return;   // PLD
      if ((w & 0x0E000000u) == 0x0A000000u) stop(pc, w, "BLX to Thumb");
      stop(pc, w, "unconditional space");
    }
    switch ((w >> 25) & 7) {
      case 0:
        if ((w & 0x90) == 0x90) {
          if ((w & 0x60) == 0) {
            if (w & (1u << 24)) sync(); else mul(live);
          } else extra();
        } else if ((w & 0x01900000u) == 0x01000000u) misc();
        else data(live);
        return;
      case 1:
        if ((w & 0x01900000u) == 0x01000000u) {
          if ((w & 0x0FFFFF00u) == 0x0320F000u) return;   // hints
          stop(pc, w, "MSR immediate");
        }
        data(live); return;
      case 3: if (w & 0x10) { media(); return; } [[fallthrough]];
      case 2: single(); return;
      case 4: multiple(); return;
      case 5: {
        const u32 t = pc + 8 + u32(int32_t(w << 8) >> 6);
        if (w & (1u << 24)) imm(14, pc + 4);
        jump(t); ended = true; return;
      }
      case 6: if (((w >> 9) & 7) == 5) { vfp_mem(); return; } stop(pc, w, "coprocessor transfer");
      case 7:
        if (w & (1u << 24)) {
          // A call in the stub area followed by a branch (main.cpp, the poll yield) stands for the
          // game's word before the branch's target, as the 32-bit stub reports it: a savestate
          // takes a thread's pc only inside the game's code.
          u32 site = pc;
          if (pc >= kStubBase && pc < kStubBase + kStubSize && (rdw(pc + 4) >> 24) == 0xEA)
            site = pc + 4 + 8 + u32(int32_t(rdw(pc + 4) << 8) >> 6) - 4;
          imm(T0, site); imm(T1, w & 0xFFFFFF); bl_off(g_svc); return;
        }
        if (((w >> 9) & 7) == 5) { if (w & 0x10) vfp_core(); else vfp_op(live, skip); return; }
        if ((w & 0x0FFF0FFFu) == 0x0E1D0F70u) { ldst(2, 1, (w >> 12) & 15, CPU, oTLS); return; }
        if ((w & 0x0FFF0FDFu) == 0x0E070F9Au || (w & 0x0FFF0FFFu) == 0x0E070F95u) { e(0xD5033BBFu); return; }
        stop(pc, w, "coprocessor");
    }
  }
};

void translate_block(u32 start) {
  if (size_t(g_p - g_code) * 4 + (256u << 10) > kCodeSize) stop(start, 0, "code cache full");
  if (start & 1) stop(start, 0, "Thumb code");
  if ((start & 3) || !((start >= g_exec_lo && start < g_exec_hi) || (start >= kStubBase && start < kStubBase + kStubSize)))
    stop(start, 0, "branch outside the code");
  u32* const at = g_p;
  g_table[start / 4] = u32((g_p - g_code) * 4);
  const u32 end = start >= kStubBase && start < kStubBase + kStubSize ? kStubBase + kStubSize : g_exec_hi;
  // What the way back from stop() reads again: volatile, as longjmp wants it.
  volatile u32 pc = start, n = 0, origins = 0;
  u32* volatile word = g_p;
  if (setjmp(g_before_word) != 0) {
    g_not_first = false;
    g_p = word; g_origins = origins;
    jump(pc);
  } else {
    for (;;) {
      if (pc >= end || n >= 200) { jump(pc); break; }
      word = g_p; origins = g_origins; g_not_first = n != 0;
      Tr t; t.pc = pc; t.w = rdw(pc);
      const u32 c = pc == kStubBase ? 14 : t.w >> 28;
      const bool sets = c != 15 && (((t.w >> 25) & 7) <= 1 || ((t.w >> 25) & 7) == 7);
      const u32 live = sets ? live_at(pc + 4, fAll, 2) : 0;
      u32 skip = 0;
      g_origin[g_origins++] = {u32(g_p - g_code), pc};
      u32* h = c < 14 ? hole() : nullptr;
      t.body(live, &skip);
      g_not_first = false;
      if (h) bcond_to(h, c ^ 1, g_p);
      n = n + 1;
      pc = pc + 4 + 4 * skip;
      if (t.ended && !h) break;
    }
  }
  auto it = g_links.find(start);
  if (it != g_links.end()) {
    for (u32* l : it->second) { b_to(l, at); __builtin___clear_cache((char*)l, (char*)(l + 1)); }
    g_links.erase(it);
  }
  __builtin___clear_cache((char*)at, (char*)g_p);
}

extern "C" u64 jit_translate(u32 pc) {
  if (g_table[pc / 4] == 0) translate_block(pc);
  return u64(g_code) + g_table[pc / 4];
}
extern "C" void guest_thread_returned(uint32_t entry);
thread_local u32 t_entry = 0;
extern "C" [[noreturn]] void jit_trap(u32 pc) {
  if (pc & 1) stop(pc, 0, "Thumb code");
  guest_thread_returned(t_entry);
  exit(3);
}

void spill() {   // everything of the guest that a C++ call may destroy
  for (u32 i = 0; i < 14; i += 2) ldstp(false, i, i + 1, CPU, int32_t(4 * i));
  ldst(2, 0, 14, CPU, 0x38);
  ldst(2, 1, T2, CPU, oCPSR); mrsN(T4); lsrX(T4, T4, 28); bfi(T2, T4, 28, 4); ldst(2, 0, T2, CPU, oCPSR);
  read_fpsr(T2, T4); ldst(2, 1, T4, CPU, oFPSCR); alu(ORR, T2, T2, T4); alu(ORR, T2, T2, FL); ldst(2, 0, T2, CPU, oFPSCR);
  for (u32 i = 0; i < 30; i += 2) ldstp(false, i, i + 1, CPU, int32_t(oD + 4 * i), true);
}
void fill() {   // NZCV of the FPSCR (w21) is not the call's to change
  ldst(2, 1, T1, CPU, oFPSCR); put_fpscr();
  for (u32 i = 0; i < 30; i += 2) ldstp(true, i, i + 1, CPU, int32_t(oD + 4 * i), true);
  ldst(2, 1, T2, CPU, oCPSR); msrN(T2);
  for (u32 i = 0; i < 14; i += 2) ldstp(true, i, i + 1, CPU, int32_t(4 * i));
  ldst(2, 1, 14, CPU, 0x38);
}
void call(const void* fn) {
  const u64 a = u64(fn);
  for (u32 i = 0; i < 4; ++i) e((i ? 0xF2800000u : 0xD2800000u) | (i << 21) | (u32(a >> (16 * i)) & 0xFFFF) << 5 | T1);
  e(0xD63F0000u | (T1 << 5));
}
void entry_code(void (**enter)(u64 pc, void* cpu, void* tab, void* code)) {
  // offset 0: "this address has no block yet"; w15 = the guest address
  spill();
  mov(0, T0); ldst(2, 0, T0, CPU, 0x3C);
  call(reinterpret_cast<const void*>(&jit_translate));
  e(0xAA0003E0u | T3);          // mov x22, x0
  fill();
  e(0xD61F0000u | (T3 << 5));
  g_dispatch = u64(g_p - g_code) * 4;
  g_inline_dispatch();
  g_trap = u64(g_p - g_code) * 4;
  mov(0, T0);
  call(reinterpret_cast<const void*>(&jit_trap));
  g_svc = u64(g_p - g_code) * 4;   // w15 = the site, w16 = the number, x30 = where to go on
  e(0xA9BF7BFDu);                  // stp x29, x30, [sp, #-16]!
  ldst(2, 0, T1, CPU, offsetof(GuestCpu, svc)); ldst(2, 0, T0, CPU, offsetof(GuestCpu, svc_site));
  addi(ADD, T0, T0, 4); ldst(2, 0, T0, CPU, offsetof(GuestCpu, pc));
  spill();
  e(0xAA1303E0u);                  // mov x0, x19
  call(reinterpret_cast<const void*>(&svc_dispatch));
  e(0xD5033FDFu);   // isb: another thread, on another core, may have translated meanwhile
  fill();
  e(0xA8C17BFDu);                  // ldp x29, x30, [sp], #16
  e(0xD65F03C0u);
  *enter = reinterpret_cast<void (*)(u64, void*, void*, void*)>(g_p);
  alu(ORR | X, T0, ZR, 0); alu(ORR | X, CPU, ZR, 1); alu(ORR | X, TAB, ZR, 2); alu(ORR | X, CB, ZR, 3);
  // g_cpu.fpscr is whole here (0, or as g_svc left it for a savestate): split as in vmsr
  ldst(2, 1, T1, CPU, oFPSCR);
  e(0x12000000u | (4u << 16) | (3u << 10) | (T1 << 5) | FL);
  fill();
  e(0xD5033FDFu);   // isb: as after a service call
  g_inline_dispatch();
}
void (*g_enter)(u64, void*, void*, void*) = nullptr;

void jit_init(u32 exec_lo, u32 exec_hi) {
  g_exec_lo = exec_lo; g_exec_hi = exec_hi;
  g_table = static_cast<u32*>(mmap(nullptr, kTableSpan, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  g_code = static_cast<u32*>(mmap(nullptr, kCodeSize, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  g_origin = static_cast<Origin*>(mmap(nullptr, kCodeSize / 4 * sizeof(Origin), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (g_table == MAP_FAILED || g_code == MAP_FAILED || g_origin == MAP_FAILED) { perror("guest: FAIL jit: mmap"); exit(2); }
  g_p = g_code;
  entry_code(&g_enter);
  __builtin___clear_cache((char*)g_code, (char*)g_p);
}
}  // namespace

extern "C" [[noreturn]] void guest_enter(uint32_t entry, uint32_t sp, uint32_t arg) {
  t_entry = entry;
  if (entry & 1) stop(entry, 0, "Thumb code");
  if (entry & 2) stop(entry, 0, "branch outside the code");
  const u32 tls = g_cpu.guest_tls;
  memset(&g_cpu, 0, offsetof(GuestCpu, host_sp));
  g_cpu.guest_tls = tls;
  g_cpu.r[0] = arg; g_cpu.sp = sp; g_cpu.lr = kStubBase;
  *reinterpret_cast<u32*>(u64(sp - 4)) = entry;
  g_enter(entry, &g_cpu, g_table, g_code);
  abort();
}
// A thread of a loaded savestate goes on after the call it was parked in: g_cpu holds everything.
extern "C" [[noreturn]] void guest_resume(uint32_t entry) {
  t_entry = entry;
  g_enter(g_cpu.pc, &g_cpu, g_table, g_code);
  abort();
}
extern "C" void svc_common() { abort(); }
bool install_svc_net() { return false; }
uint32_t svc_net_inside() { return 0; }
uint32_t svc_net_sites(uint32_t*) { return 0; }
void svc_net_sites_set(const uint32_t*, uint32_t) {}

// The last word whose code starts at or before host_pc. The stubs before the first block are no
// word's.
uint32_t translated_pc(uint64_t host_pc) {
  if (g_code == nullptr || g_origins == 0 || host_pc < u64(g_code) || host_pc >= u64(g_p)) return 0;
  const u32 at = u32((host_pc - u64(g_code)) / 4);
  const Origin* const o = std::upper_bound(g_origin, g_origin + g_origins, at,
                                           [](u32 v, const Origin& x) { return v < x.code; });
  return o == g_origin ? 0 : o[-1].guest;
}

// Nothing is patched: calls, the thread register and the barriers are translated. The stub area
// is mapped for the levers' and the poll yield's stubs (main.cpp).
bool apply_patches(const Image& image, PatchStats* out, const char** why) {
  if ((getauxval(AT_HWCAP) & HWCAP_FLAGM) == 0) {
    *why = "this CPU has no FlagM (ARMv8.4), which the translator needs";
    return false;
  }
  void* base = mmap(reinterpret_cast<void*>(u64(kStubBase)), kStubSize, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  if (base != reinterpret_cast<void*>(u64(kStubBase))) { *why = "cannot map the stub area"; return false; }
  *out = PatchStats{};
  out->stub_bytes = 8;
  jit_init(image.exec_addr, image.exec_addr + image.exec_size);
  return true;
}
