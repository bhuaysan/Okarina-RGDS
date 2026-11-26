// The vertex shader: configuration, GLSL ES translation and the reference interpreter (vsh.h).
#include "vsh.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace pica {
namespace {

// "Instructions" (GPU_Shader Instruction Set - 3dbrew.html): the 64 opcodes, nullptr where the
// page lists "???"; 0x2E-0x2F are both CMP, 0x30-0x37 MADI, 0x38-0x3F MAD.
const char* const kOpNames[64] = {
    "ADD",   "DP3",  "DP4",  "DPH",    "DST",  "EX2",   "LG2",   "LITP",    "MUL",  "SGE",
    "SLT",   "FLR",  "MAX",  "MIN",    "RCP",  "RSQ",   nullptr, nullptr,   "MOVA", "MOV",
    nullptr, nullptr, nullptr, nullptr, "DPHI", "DSTI", "SGEI",  "SLTI",    nullptr, nullptr,
    nullptr, nullptr, "BREAK", "NOP",  "END",  "BREAKC", "CALL", "CALLC",  "CALLU", "IFU",
    "IFC",   "LOOP", "EMIT", "SETEMIT", "JMPC", "JMPU", "CMP",   "CMP",     "MADI", "MADI",
    "MADI",  "MADI", "MADI", "MADI",   "MADI", "MADI",  "MAD",   "MAD",     "MAD",  "MAD",
    "MAD",   "MAD",  "MAD",  "MAD"};

// The opcodes runtime/pica implements (all that the game's one program uses but the flow
// control, S12 "Shaders"); every other one stops by name.
constexpr uint32_t kAdd = 0x00, kDp3 = 0x01, kDp4 = 0x02, kMul = 0x08, kMax = 0x0C, kRcp = 0x0E,
                   kRsq = 0x0F, kMova = 0x12, kMov = 0x13, kNop = 0x21, kEnd = 0x22, kMad = 0x38;

// One instruction, decoded ("Instruction formats", "Operand descriptors"):
//   format 1 (ADD, DP3, DP4, MUL, MAX) and 1u (RCP, RSQ, MOVA, MOV, no SRC2): bits 0-6 the
//     descriptor, 7-11 SRC2, 12-18 SRC1, 19-20 IDX_1, 21-25 DST, 26-31 the opcode;
//   format 5 (MAD, opcodes 0x38-0x3F): bits 0-4 the descriptor, 5-9 SRC3, 10-16 SRC2, 17-21
//     SRC1, 22-23 IDX_2, 24-28 DST;
//   the descriptor: bits 0-3 the destination mask (bit 3 x, 2 y, 1 z, 0 w), 4 SRC1's negation,
//     5-12 its component selector, 13 and 14-21 SRC2's, 22 and 23-30 SRC3's; a selector holds
//     component 0's source in bits 6-7, 1's in 4-5, 2's in 2-3, 3's in 0-1 (0 x, 1 y, 2 z, 3 w).
// A source is v0-v15 (0x00-0x0F), r0-r15 (0x10-0x1F) or c0-c95 (0x20-0x7F); a destination o0-o15
// (0x00-0x0F) or r0-r15 (0x10-0x1F). `rel` is the source that the address register IDX
// (0 none, 1 a0.x, 2 a0.y, 3 aL) applies to: the one with 7 bits.
struct Ins {
  uint32_t op, dst, mask, n, rel, idx;
  uint32_t src[3], swz[3];
  bool neg[3];
};

bool decode(const ShaderMemory& m, uint32_t pc, Ins* i) {
  const uint32_t w = m.code[pc];
  memset(i, 0, sizeof *i);
  i->op = w >> 26 >= kMad ? kMad : w >> 26;
  uint32_t desc;
  switch (i->op) {
    case kAdd: case kDp3: case kDp4: case kMul: case kMax:
    case kRcp: case kRsq: case kMova: case kMov:
      desc = m.opdesc[w & 0x7F];
      i->n = i->op >= kRcp ? 1 : 2;
      i->src[0] = w >> 12 & 0x7F;
      i->src[1] = w >> 7 & 0x1F;
      i->idx = w >> 19 & 3;
      i->dst = w >> 21 & 0x1F;
      break;
    case kMad:
      desc = m.opdesc[w & 0x1F];
      i->n = 3;
      i->src[0] = w >> 17 & 0x1F;
      i->src[1] = w >> 10 & 0x7F;
      i->src[2] = w >> 5 & 0x1F;
      i->idx = w >> 22 & 3;
      i->rel = 1;
      i->dst = w >> 24 & 0x1F;
      break;
    case kNop: case kEnd:
      return true;
    default:
      return false;
  }
  i->mask = desc & 0xF;
  for (uint32_t s = 0; s < 3; ++s) {
    i->neg[s] = (desc >> (4 + 9 * s) & 1) != 0;
    i->swz[s] = desc >> (5 + 9 * s) & 0xFF;
  }
  // "It is only possible to use address registers on constant registers, attempting to use them
  // on input attribute or temporary registers results in the address register being ignored".
  if (i->src[i->rel] < 0x20) i->idx = 0;
  return true;
}

// Why an instruction stops although its opcode is implemented: aL, which only LOOP sets ("aL can
// only be set indirectly by the LOOP instruction"; runtime/pica has no LOOP), names a constant.
bool runnable(const Ins& i) { return i.idx != 3; }

// A growing text, for the GLSL source. A host without the memory for it ends the process.
struct Text {
  char* p = nullptr;
  size_t n = 0, cap = 0;
  ~Text() { free(p); }
};

__attribute__((format(printf, 2, 3))) void put(Text& t, const char* format, ...) {
  for (;;) {
    va_list args;
    va_start(args, format);
    const int k = vsnprintf(t.p ? t.p + t.n : nullptr, t.p ? t.cap - t.n : 0, format, args);
    va_end(args);
    if (k < 0) abort();
    if (t.p && t.n + size_t(k) < t.cap) {
      t.n += size_t(k);
      return;
    }
    t.cap = (t.cap + size_t(k) + 1) * 2;
    t.p = static_cast<char*>(realloc(t.p, t.cap));
    if (t.p == nullptr) abort();
  }
}

const char kXyzw[] = "xyzw";

// Source `s` of `i` in GLSL: register, swizzle, negation. The address register's offset goes
// through crel() (the page's "Relative addressing" rules, in the header below).
void source(Text& t, const Ins& i, uint32_t s, uint32_t* inputs) {
  const uint32_t raw = i.src[s];
  put(t, "%s", i.neg[s] ? "-" : "");
  if (raw < 0x10) {
    put(t, "v%u", raw);
    *inputs |= 1u << raw;
  } else if (raw < 0x20) {
    put(t, "r[%u]", raw - 0x10);
  } else if (s == i.rel && i.idx != 0) {
    put(t, "crel(%u, a0.%c)", raw - 0x20, i.idx == 1 ? 'x' : 'y');
  } else {
    put(t, "c[%u]", raw - 0x20);
  }
  put(t, ".%c%c%c%c", kXyzw[i.swz[s] >> 6 & 3], kXyzw[i.swz[s] >> 4 & 3],
      kXyzw[i.swz[s] >> 2 & 3], kXyzw[i.swz[s] & 3]);
}

// One arithmetic instruction as a GLSL statement: the value as a vec4, its masked components
// written. Semantics per "Instructions": DP3/DP4 write the dot product to every component, RCP
// and RSQ use SRC1's first component, MAX is "max violates IEEE but match GLSL spec" (the
// page's results: max(0, NaN) = NaN, max(NaN, 0) = 0, i.e. SRC1 > SRC2 ? SRC1 : SRC2), MAD is
// SRC1 * SRC2 + SRC3, MOVA "Casts the float value given by SRC1 to an integer (truncating the
// fractional part) and assigns the result to (a0.x, a0.y, _, _), respecting the destination
// component mask".
void statement(Text& t, const Ins& i, uint32_t* inputs) {
  if (i.op == kMova) {  // SRC1 is read once, before a0.x changes: it may be indexed by a0.x
    if (!(i.mask & 0xC)) return;
    put(t, "  {\n    vec4 s = ");
    source(t, i, 0, inputs);
    put(t, ";\n");
    for (uint32_t c = 0; c < 2; ++c)
      if (i.mask >> (3 - c) & 1) put(t, "    a0.%c = mova(s.%c);\n", kXyzw[c], kXyzw[c]);
    put(t, "  }\n");
    return;
  }
  if (i.mask == 0) return;
  char mask[5] = {}, *m = mask;
  for (uint32_t c = 0; c < 4; ++c)
    if (i.mask >> (3 - c) & 1) *m++ = kXyzw[c];
  put(t, "  %s[%u].%s = (", i.dst < 0x10 ? "o" : "r", i.dst & 0xF, mask);
  // The value: text, a source, text, a source, ... as each opcode puts them.
  const char* const* parts;
  static const char* const kAddParts[] = {"(", ") + (", ")"};
  static const char* const kDp3Parts[] = {"vec4(dot((", ").xyz, (", ").xyz))"};
  static const char* const kDp4Parts[] = {"vec4(dot(", ", ", "))"};
  static const char* const kMulParts[] = {"(", ") * (", ")"};
  static const char* const kMaxParts[] = {"vmax(", ", ", ")"};
  static const char* const kRcpParts[] = {"vec4(1.0 / (", ").x)"};
  static const char* const kRsqParts[] = {"vec4(inversesqrt((", ").x))"};
  static const char* const kMovParts[] = {"", ""};
  static const char* const kMadParts[] = {"(", ") * (", ") + (", ")"};
  switch (i.op) {
    case kAdd: parts = kAddParts; break;
    case kDp3: parts = kDp3Parts; break;
    case kDp4: parts = kDp4Parts; break;
    case kMul: parts = kMulParts; break;
    case kMax: parts = kMaxParts; break;
    case kRcp: parts = kRcpParts; break;
    case kRsq: parts = kRsqParts; break;
    case kMov: parts = kMovParts; break;
    default: parts = kMadParts; break;
  }
  for (uint32_t s = 0; s < i.n; ++s) {
    put(t, "%s", parts[s]);
    source(t, i, s, inputs);
  }
  put(t, "%s).%s;\n", parts[i.n], mask);
}

// The state of one vertex in the interpreter: temporaries, outputs, the address registers.
struct State {
  float r[16][4], o[16][4];
  int32_t a0[2];
};

// "Relative addressing": "If the offset is out of byte bounds (less than -128 or greater than
// 127), the offset is not applied (treated as 0). The offset is added to the constant register
// index and masked by 0x7F. If the resulting index is greater than 95, the result is (1, 1, 1,
// 1). Otherwise, the result is the value at the indexed constant register."
void read(const State& st, const VshConfig& v, const float in[16][4], const Ins& i, uint32_t s,
          float out[4]) {
  const uint32_t raw = i.src[s];
  const float* p;
  static const float kOnes[4] = {1, 1, 1, 1};
  if (raw < 0x10) {
    p = in[raw];
  } else if (raw < 0x20) {
    p = st.r[raw - 0x10];
  } else {
    int32_t a = s == i.rel && i.idx != 0 ? st.a0[i.idx - 1] : 0;
    if (a < -128 || a > 127) a = 0;
    const uint32_t k = uint32_t(int32_t(raw - 0x20) + a) & 0x7F;
    p = k > 95 ? kOnes : v.c[k];
  }
  for (uint32_t c = 0; c < 4; ++c) {
    const float x = p[i.swz[s] >> (6 - 2 * c) & 3];
    out[c] = i.neg[s] ? -x : x;
  }
}

// MOVA's float to integer, truncated; values beyond +-32768 (any offset there is out of byte
// bounds anyway) are clamped, NaN is 0, as the GLSL mova() below (ledger A134).
int32_t mova(float f) {
  if (!(f == f)) return 0;
  const float t = truncf(f);
  return int32_t(t < -32768.0f ? -32768.0f : t > 32767.0f ? 32767.0f : t);
}

void execute(State& st, const VshConfig& v, const float in[16][4], const Ins& i) {
  float a[4], b[4] = {}, c[4] = {}, r[4];
  read(st, v, in, i, 0, a);
  if (i.n > 1) read(st, v, in, i, 1, b);
  if (i.n > 2) read(st, v, in, i, 2, c);
  switch (i.op) {
    case kMova:
      for (uint32_t k = 0; k < 2; ++k)
        if (i.mask >> (3 - k) & 1) st.a0[k] = mova(a[k]);
      return;
    case kDp3: case kDp4: {
      float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
      if (i.op == kDp4) d += a[3] * b[3];
      for (float& x : r) x = d;
      break;
    }
    case kRcp: case kRsq:
      for (float& x : r) x = i.op == kRcp ? 1.0f / a[0] : 1.0f / sqrtf(a[0]);
      break;
    default:
      for (uint32_t k = 0; k < 4; ++k)
        r[k] = i.op == kAdd   ? a[k] + b[k]
               : i.op == kMul ? a[k] * b[k]
               : i.op == kMax ? (a[k] > b[k] ? a[k] : b[k])
               : i.op == kMad ? a[k] * b[k] + c[k]
                              : a[k];
  }
  float* d = i.dst < 0x10 ? st.o[i.dst] : st.r[i.dst - 0x10];
  for (uint32_t k = 0; k < 4; ++k)
    if (i.mask >> (3 - k) & 1) d[k] = r[k];
}

}  // namespace

const char* vsh_opcode_name(uint32_t opcode) { return opcode < 64 ? kOpNames[opcode] : nullptr; }

// GPUREG_SH_ENTRYPOINT (0x2BA) bits 0-15 "Code entry point offset, in 32-bit words", 16-31
// "0x7FFF"; GPUREG_SH_BOOLUNIFORM (0x2B0) bits 0-15 b0-b15, 16-31 "0x7FFF"; GPUREG_SH_OUTMAP_TOTAL
// (0x04F) bits 0-2 "Number of following attributes"; GPUREG_SH_OUTMAP_Oi (0x050-0x056) bits 0-4,
// 8-12, 16-20, 24-28 the semantic of the register's x, y, z, w; GPUREG_VSH_OUTMAP_MASK (0x2BD)
// bit i "Output register oi enabled" (3dbrew). Output k is the k-th enabled register (gbatek:
// the map registers "map components of the corresponding vertex shader output register (o0..o6)";
// the game enables o0-o6 and maps seven). Semantics: 0x00-0x03 position x-w, 0x04-0x07 normquat,
// 0x08-0x0B colour, 0x0C-0x0D texcoord0 u, v, 0x0E-0x0F texcoord1, 0x10 texcoord0 w, 0x12-0x14
// view, 0x16-0x17 texcoord2, 0x1F "Unused component" (gbatek, 3dbrew). What stops (A133): a
// value the pages do not give in the reserved bits, an entry point past the code, a count other
// than the enabled registers, a register past o6 enabled, a semantic not listed or named twice,
// a position component not mapped.
uint32_t vsh_config(const Gpu& g, VshConfig* v) {
  memset(v, 0, sizeof *v);
  const uint32_t entry = g.reg(0x2BA), bools = g.reg(0x2B0), mask = g.reg(0x2BD);
  if (entry >> 16 != 0x7FFF || (entry & 0xFFFF) >= kShaderCodeWords) return 0x2BA;
  if (bools >> 16 != 0x7FFF) return 0x2B0;
  v->entry = entry & 0xFFFF;
  v->bools = bools & 0xFFFF;
  v->outputs = g.reg(0x04F);
  if (v->outputs == 0 || v->outputs > kShaderOutputs) return 0x04F;
  if ((mask & ~0x7Fu) != 0 || uint32_t(__builtin_popcount(mask)) != v->outputs) return 0x2BD;
  uint32_t seen = 0, k = 0;
  for (uint32_t o = 0; o < kShaderOutputs; ++o)
    if (mask >> o & 1) v->out_reg[k++] = uint8_t(o);
  for (k = 0; k < v->outputs; ++k) {
    const uint32_t map = g.reg(0x050 + k);
    if ((map & 0xE0E0E0E0) != 0) return 0x050 + k;
    for (uint32_t c = 0; c < 4; ++c) {
      const uint32_t sem = map >> (8 * c) & 0x1F;
      if (sem == 0x1F) continue;
      if (sem == 0x11 || sem == 0x15 || sem > 0x17 || (seen >> sem & 1)) return 0x050 + k;
      seen |= 1u << sem;
      if (sem < 4) v->position[sem] = uint8_t(4 * k + c);
    }
  }
  if ((seen & 0xF) != 0xF) return 0x050;
  for (uint32_t i = 0; i < kFloatUniforms; ++i) {
    const FloatUniform& f = g.vsh().f[i];
    const uint32_t w[4] = {f.x, f.y, f.z, f.w};
    for (uint32_t c = 0; c < 4; ++c) {
      if (f.f32)
        memcpy(&v->c[i][c], &w[c], 4);
      else
        v->c[i][c] = f24(w[c]);
    }
  }
  return kNumRegs;
}

// The translation: the instructions from the entry point to the END, in order, each a statement
// of main() over the registers as GLSL variables; the END writes the outputs (pica_end()) and
// returns. The registers start as zeros (ledger A134).
uint32_t vsh_glsl(const Gpu& g, const VshConfig& v, char** source, uint32_t* inputs) {
  *source = nullptr;
  *inputs = 0;
  Text body;
  for (uint32_t pc = v.entry;; ++pc) {
    if (pc >= kShaderCodeWords) return vsh_stop(kShaderCodeWords, 0);
    Ins i;
    if (!decode(g.vsh(), pc, &i) || !runnable(i)) return vsh_stop(pc, g.vsh().code[pc] >> 26);
    if (i.op == kEnd) break;
    if (i.op != kNop) statement(body, i, inputs);
  }
  Text t;
  put(t,
      "#version 300 es\n"
      "// The PICA200 vertex shader, translated by runtime/pica/vsh.cpp.\n"
      "precision highp float;\n"
      "precision highp int;\n"
      "uniform vec4 c[96];\n"
      "uniform vec2 pica_depth;\n");
  for (uint32_t n = 0; n < 16; ++n)
    if (*inputs >> n & 1) put(t, "layout(location = %u) in vec4 v%u;\n", n, n);
  for (uint32_t k = 0; k < v.outputs; ++k) put(t, "out vec4 pica_o%u;\n", k);
  put(t,
      "vec4 r[16];\n"
      "vec4 o[16];\n"
      "ivec2 a0;\n"
      "vec4 crel(int i, int a) {\n"
      "  int k = (i + (a < -128 || a > 127 ? 0 : a)) & 127;\n"
      "  return k > 95 ? vec4(1.0) : c[k];\n"
      "}\n"
      "vec4 vmax(vec4 a, vec4 b) { return mix(b, a, greaterThan(a, b)); }\n"
      "int mova(float f) { return isnan(f) ? 0 : int(clamp(trunc(f), -32768.0, 32767.0)); }\n"
      "void pica_end() {\n");
  for (uint32_t k = 0; k < v.outputs; ++k) put(t, "  pica_o%u = o[%u];\n", k, v.out_reg[k]);
  // The depth map (GPUREG_DEPTHMAP_*, 3dbrew): depth = scale * z / w + offset, where the PICA
  // keeps -w <= z <= 0 ("Z should be -1.0..+0.0 to pass near/far clipping", gbatek). GL's depth
  // is (z' / w + 1) / 2 with -w <= z' <= w, so z' = 2 * scale * z + (2 * offset - 1) * w gives
  // GL the same depth, clipped where it leaves 0..1 (ledger A135).
  put(t, "  vec4 p = vec4(");
  for (uint32_t c = 0; c < 4; ++c)
    put(t, "%spica_o%u.%c", c ? ", " : "", v.position[c] / 4, kXyzw[v.position[c] % 4]);
  put(t,
      ");\n"
      "  gl_Position = vec4(p.xy, 2.0 * pica_depth.x * p.z + (2.0 * pica_depth.y - 1.0) * p.w,"
      " p.w);\n"
      "}\n"
      "void main() {\n"
      "  for (int i = 0; i < 16; ++i) {\n"
      "    r[i] = vec4(0.0);\n"
      "    o[i] = vec4(0.0);\n"
      "  }\n"
      "  a0 = ivec2(0);\n"
      "%s"
      "  pica_end();\n"
      "}\n",
      body.p ? body.p : "");
  *source = t.p;
  t.p = nullptr;
  return kNumRegs;
}

uint32_t vsh_run(const Gpu& g, const VshConfig& v, const float in[16][4], float out[16][4]) {
  State st;
  memset(&st, 0, sizeof st);
  for (uint32_t pc = v.entry;; ++pc) {
    if (pc >= kShaderCodeWords) return vsh_stop(kShaderCodeWords, 0);
    Ins i;
    if (!decode(g.vsh(), pc, &i) || !runnable(i)) return vsh_stop(pc, g.vsh().code[pc] >> 26);
    if (i.op == kEnd) break;
    if (i.op != kNop) execute(st, v, in, i);
  }
  memcpy(out, st.o, sizeof st.o);
  return kNumRegs;
}

}  // namespace pica
