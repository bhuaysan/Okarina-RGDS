// The vertex shader's products of 0 and an infinity (round 123; runtime/pica/vsh.cpp,
// statement(), may_be_infinite()): GPU_Shader Instruction Set - 3dbrew.html, "Floating-Point
// Behavior", gives "inf * 0" = "0", "Including inside MUL, MAD, DP4, etc.", and "NaN * 0" =
// "NaN". Each output is checked against the values worked out by hand from the page.
//   Program A, the reference interpreter vsh_run(): MUL, MAD, DP4, DP3 with infinite inputs and
//     uniforms, RCP of 0 then MUL by 0 (the game's sequence), NaN * 0.
//   Program B, vsh_run() and GL on the translation: the infinities made inside the program, as the
//     translation expects them (inputs and uniforms finite): RCP of 0, carried through a MOV with
//     a swizzle and a MAX into MUL, MAD, DP4 and DP3 by 0; IEEE products would give NaN.
//   Program E (round 131), vsh_run() and GL: RCP and RSQ of -0 and 0 give +inf, the page's
//     "rcp(-0)", "rsq(-0)" and "rcp(0)" (IEEE gives -inf for -0); of -2 and 4 their usual values.
//   Program C: a program with no RCP or RSQ translates every product to GL's own (no pmul call),
//     the cost the translation avoids on the RG DS (statement()).
#include "egl.h"
#include "glsl_test.h"

using namespace vt;

namespace {

const float kInf = INFINITY;

//   0  MOV o0, v1           the position, so that GL keeps the vertex
//   1  MUL o1, c0, v0       (0, inf, 0, 2) * (inf, 0, NaN, 5) = (0, 0, NaN, 10)
//   2  MAD o2, v0, c1, v1   (inf, 0, NaN, 5) * (0, inf, 3, 0) + (1, 2, 3, 4) = (1, 2, NaN, 4)
//   3  DP4 o3, c0, v2       (0, inf, 0, 2) . (inf, 0, 7, 5) = 0 + 0 + 0 + 10 = 10
//   4  DP3 o4, c0, v2       0 + 0 + 0 = 0
//   5  RCP r0, c2           1 / 0 = inf in every component
//   6  MUL o5, c2, r0       0 * inf = 0 (the game's 2D path, b4: 0 * rcp(0))
//   7  MUL o6, c2, v3       0 * NaN = NaN in every component (the page's "NaN * 0")
//   8  END
const uint32_t kCodeA[] = {f1(kMov, o(0), v(1), 0, 0),     f1(kMul, o(1), c(0), v(0), 0),
                           mad(o(2), v(0), c(1), v(1), 0), f1(kDp4, o(3), c(0), v(2), 0),
                           f1(kDp3, o(4), c(0), v(2), 0),  f1(kRcp, r(0), c(2), 0, 0),
                           f1(kMul, o(5), c(2), r(0), 0),  f1(kMul, o(6), c(2), v(3), 0),
                           kEnd};

// c3 = (0, 2, 0, -1), c2 = 0. Descriptor 1 swizzles .yxwz.
//   0  MOV o0, v1           the position
//   1  RCP r0, c2           inf in every component
//   2  MOV r1, r0.yxwz      (inf, inf, inf, inf), through a swizzle
//   3  MAX r2, c2, r1       max(0, inf) = inf
//   4  MUL o1, c3, r2       (0, inf, 0, -inf)
//   5  MAD o2, r1, c3, v1   (0 + 1, inf, 0 + 3, -inf)
//   6  DP4 o3, c2, r2       0 + 0 + 0 + 0 = 0
//   7  DP3 o4, c2, r1       0
//   8  MUL o5, c2, r0       0
//   9  RCP r3.x, c2         (inf, 0, 0, 0): descriptor 2 writes x only
//  10  MOV r4, r3.yxwz      (0, inf, 0, 0): the infinity moved to y by the swizzle
//  11  MUL o6.y, c2, r4     0 * inf = 0 in y (descriptor 3 writes y only); o6 = (0, 0, 0, 0)
//  12  END
const uint32_t kCodeB[] = {f1(kMov, o(0), v(1), 0, 0),     f1(kRcp, r(0), c(2), 0, 0),
                           f1(kMov, r(1), r(0), 0, 1),     f1(kMax, r(2), c(2), r(1), 0),
                           f1(kMul, o(1), c(3), r(2), 0),  mad(o(2), r(1), c(3), v(1), 0),
                           f1(kDp4, o(3), c(2), r(2), 0),  f1(kDp3, o(4), c(2), r(1), 0),
                           f1(kMul, o(5), c(2), r(0), 0),  f1(kRcp, r(3), c(2), 0, 2),
                           f1(kMov, r(4), r(3), 0, 1),     f1(kMul, o(6), c(2), r(4), 3),
                           kEnd};

// MUL, MAD, DP4, DP3 of inputs and uniforms only.
const uint32_t kCodeC[] = {f1(kMov, o(0), v(1), 0, 0), f1(kMul, o(1), c(3), v(1), 0),
                           mad(o(2), v(1), c(3), v(1), 0), f1(kDp4, o(3), c(3), v(1), 0),
                           f1(kDp3, o(4), c(3), v(1), 0), kEnd};

// Falsifier of round 123: the taint's other ways. c2 = 0, c3 = (0, 2, 0, -1), c4 = (0, 1, 0, 0);
// descriptor 4 writes z only, 5 x and y, 6 z and w. Format 1's SRC2 has 5 bits (no constant), so
// the constants are SRC1. The infinities are made in a function placed after END (so a single
// pass over the code memory in address order would not see them before their readers), in r15
// (the last temporary), in r9.z and by RSQ; each reaches a product by 0 through another opcode.
//   0  MOV o0, v1           the position
//   1  CALL 15, 3           RCP r15, c2 (inf); RCP r9.z, c2: r9 = (0, 0, inf, 0); RSQ r10, c2
//                           (inf: the page's "rsq(rcp(-inf))" = "+inf", rcp(-inf) being 0)
//   2  ADD r5, c2, r15      inf (ADD carries it)
//   3  MUL o1, c2, r5       0
//   4  MUL r6, c3, r15      (0, inf, 0, -inf) (MUL carries it)
//   5  MUL o2, c2, r6       0
//   6  DP3 r7, c4, r15      0 + inf + 0 = inf (DP3 carries it)
//   7  MUL o3, c2, r7       0
//   8  MAD r8, v1, c2, r15  0 + inf = inf (MAD carries SRC3's)
//   9  MUL o4, c2, r8       0
//  10  MUL o5.xy, c2, r15   0 (r15 itself)
//  11  MUL o5.zw, c2, r10   0 (RSQ's)
//  12  DP3 o6, c2, r9       0 + 0 + 0 * inf = 0 (the infinity only in z, which DP3 reads)
//  13  END
const uint32_t kCodeD[] = {f1(kMov, o(0), v(1), 0, 0),    call(15, 3),
                           f1(kAdd, r(5), c(2), r(15), 0), f1(kMul, o(1), c(2), r(5), 0),
                           f1(kMul, r(6), c(3), r(15), 0), f1(kMul, o(2), c(2), r(6), 0),
                           f1(kDp3, r(7), c(4), r(15), 0), f1(kMul, o(3), c(2), r(7), 0),
                           mad(r(8), v(1), c(2), r(15), 0), f1(kMul, o(4), c(2), r(8), 0),
                           f1(kMul, o(5), c(2), r(15), 5), f1(kMul, o(5), c(2), r(10), 6),
                           f1(kDp3, o(6), c(2), r(9), 0),  kEnd,
                           kNop,                           f1(kRcp, r(15), c(2), 0, 0),
                           f1(kRcp, r(9), c(2), 0, 4),     f1(kRsq, r(10), c(2), 0, 0)};

// Round 131. c5 = (-0, 0, 0, 0), c2 = 0, c6 = (-2, 0, 0, 0), c7 = (4, 0, 0, 0).
//   0  MOV o0, v1           the position
//   1  RCP o1, c5           +inf in every component: the page's "rcp(-0)" = "+inf"
//   2  RSQ o2, c5           +inf: the page's "rsq(-0)" = "+inf"
//   3  RCP o3, c2           +inf: the page's "rcp(0)" = "+inf"
//   4  RSQ o4, c2           +inf (rsq(+0): IEEE's, vsh.cpp's ASSUMPTION)
//   5  RCP o5, c6           -0.5: a negative operand keeps its sign
//   6  RSQ o6, c7           0.5
//   7  END
const uint32_t kCodeE[] = {f1(kMov, o(0), v(1), 0, 0), f1(kRcp, o(1), c(5), 0, 0),
                           f1(kRsq, o(2), c(5), 0, 0), f1(kRcp, o(3), c(2), 0, 0),
                           f1(kRsq, o(4), c(2), 0, 0), f1(kRcp, o(5), c(6), 0, 0),
                           f1(kRsq, o(6), c(7), 0, 0), kEnd};

bool is(const float* got, float x, float y, float z, float w) {
  const float want[4] = {x, y, z, w};
  for (int c = 0; c < 4; ++c) {
    if (isnan(want[c]) ? !isnan(got[c]) : got[c] != want[c]) {
      printf("component %d: %.9g, the page's %.9g\n", c, got[c], want[c]);
      return false;
    }
  }
  return true;
}

void setup(pica::Gpu& g, const uint32_t* code, uint32_t n) {
  const uint32_t d[4] = {desc(kAll), desc(kAll, sel(1, 0, 3, 2)), desc(kX), desc(kY)};
  load(g, code, n, d, 4);
  uniform(g, 0, 0, kInf, 0, 2);
  uniform(g, 1, 0, kInf, 3, 0);
  uniform(g, 2, 0, 0, 0, 0);
  uniform(g, 3, 0, 2, 0, -1);
  config(g, 0, 0, 7, kMap);
}

void setup_d(pica::Gpu& g) {
  const uint32_t d[7] = {desc(kAll), desc(kAll, sel(1, 0, 3, 2)), desc(kX),    desc(kY),
                         desc(kZ),   desc(kX | kY),                desc(kZ | kW)};
  load(g, kCodeD, sizeof kCodeD / 4, d, 7);
  uniform(g, 2, 0, 0, 0, 0);
  uniform(g, 3, 0, 2, 0, -1);
  uniform(g, 4, 0, 1, 0, 0);
  config(g, 0, 0, 7, kMap);
}

}  // namespace

int main() {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  const float v0[4] = {kInf, 0, NAN, 5}, v1[4] = {1, 2, 3, 4}, v2[4] = {kInf, 0, 7, 5};
  const float v3[4] = {NAN, NAN, NAN, NAN};
  pica::VshConfig cfg;
  vshader::Cache cache;
  uint32_t shader, inputs;

  // Program A: the interpreter.
  pica::Gpu a;
  setup(a, kCodeA, sizeof kCodeA / 4);
  CHECK(pica::vsh_config(a, &cfg) == pica::kNumRegs);
  float in[1][16][4] = {};
  memcpy(in[0][0], v0, 16), memcpy(in[0][1], v1, 16), memcpy(in[0][2], v2, 16);
  memcpy(in[0][3], v3, 16);
  float out[16][4] = {};
  CHECK(pica::vsh_run(a, cfg, in[0], out) == pica::kNumRegs);
  CHECK(is(out[1], 0, 0, NAN, 10));
  CHECK(is(out[2], 1, 2, NAN, 4));
  CHECK(is(out[3], 10, 10, 10, 10));
  CHECK(is(out[4], 0, 0, 0, 0));
  CHECK(is(out[5], 0, 0, 0, 0));
  CHECK(is(out[6], NAN, NAN, NAN, NAN));

  // Program B: the interpreter and GL, finite inputs.
  pica::Gpu b;
  setup(b, kCodeB, sizeof kCodeB / 4);
  CHECK(pica::vsh_config(b, &cfg) == pica::kNumRegs);
  float fin[1][16][4] = {};
  memcpy(fin[0][1], v1, 16);
  CHECK(pica::vsh_run(b, cfg, fin[0], out) == pica::kNumRegs);
  CHECK(is(out[1], 0, kInf, 0, -kInf));
  CHECK(is(out[2], 1, kInf, 3, -kInf));
  CHECK(is(out[3], 0, 0, 0, 0) && is(out[4], 0, 0, 0, 0) && is(out[5], 0, 0, 0, 0));
  CHECK(is(out[6], 0, 0, 0, 0));
  CHECK(cache.get(b, cfg, &shader, &inputs) == pica::kNumRegs && inputs == 2);
  float got[1][8][4];
  run_gl(shader, cfg, -1, 0, 1, fin, got);
  CHECK(is(got[0][1], 0, kInf, 0, -kInf));
  CHECK(is(got[0][2], 1, kInf, 3, -kInf));
  CHECK(is(got[0][3], 0, 0, 0, 0));
  CHECK(is(got[0][4], 0, 0, 0, 0));
  CHECK(is(got[0][5], 0, 0, 0, 0));
  CHECK(is(got[0][6], 0, 0, 0, 0));
  CHECK(matches(b, cfg, -1, 0, 1, fin, got));

  // Program D (falsifier of round 123): the interpreter and GL, finite inputs.
  pica::Gpu dd;
  setup_d(dd);
  CHECK(pica::vsh_config(dd, &cfg) == pica::kNumRegs);
  CHECK(pica::vsh_run(dd, cfg, fin[0], out) == pica::kNumRegs);
  for (int k = 1; k <= 6; ++k) CHECK(is(out[k], 0, 0, 0, 0));
  vshader::Cache cache_d;
  const uint32_t rd = cache_d.get(dd, cfg, &shader, &inputs);
  if (rd != pica::kNumRegs || inputs != 2) printf("program D stop 0x%x inputs %u\n", rd, inputs);
  CHECK(rd == pica::kNumRegs && inputs == 2);
  run_gl(shader, cfg, -1, 0, 1, fin, got);
  for (int k = 1; k <= 6; ++k) {
    if (!is(got[0][k], 0, 0, 0, 0)) printf("program D output o%d\n", k);
    CHECK(is(got[0][k], 0, 0, 0, 0));
  }
  CHECK(matches(dd, cfg, -1, 0, 1, fin, got));

  // Program E (round 131): RCP and RSQ of -0, the interpreter and GL.
  pica::Gpu e;
  setup(e, kCodeE, sizeof kCodeE / 4);
  uniform(e, 5, -0.0f, 0, 0, 0);
  uniform(e, 6, -2, 0, 0, 0);
  uniform(e, 7, 4, 0, 0, 0);
  CHECK(pica::vsh_config(e, &cfg) == pica::kNumRegs);
  CHECK(signbit(cfg.c[5][0]));   // -0 reaches the shader as -0
  CHECK(pica::vsh_run(e, cfg, fin[0], out) == pica::kNumRegs);
  for (int k = 1; k <= 4; ++k) {
    if (!is(out[k], kInf, kInf, kInf, kInf)) printf("program E vsh_run o%d\n", k);
    CHECK(is(out[k], kInf, kInf, kInf, kInf));
  }
  CHECK(is(out[5], -0.5f, -0.5f, -0.5f, -0.5f) && is(out[6], 0.5f, 0.5f, 0.5f, 0.5f));
  vshader::Cache cache_e;
  CHECK(cache_e.get(e, cfg, &shader, &inputs) == pica::kNumRegs && inputs == 2);
  run_gl(shader, cfg, -1, 0, 1, fin, got);
  for (int k = 1; k <= 4; ++k) {
    if (!is(got[0][k], kInf, kInf, kInf, kInf)) printf("program E GL o%d\n", k);
    CHECK(is(got[0][k], kInf, kInf, kInf, kInf));
  }
  CHECK(is(got[0][5], -0.5f, -0.5f, -0.5f, -0.5f) && is(got[0][6], 0.5f, 0.5f, 0.5f, 0.5f));
  CHECK(matches(e, cfg, -1, 0, 1, fin, got));

  // Program C: no wrapped product in its translation.
  pica::Gpu c;
  setup(c, kCodeC, sizeof kCodeC / 4);
  CHECK(pica::vsh_config(c, &cfg) == pica::kNumRegs);
  char* src = nullptr;
  CHECK(pica::vsh_glsl(c, cfg, &src, &inputs) == pica::kNumRegs && src != nullptr);
  const char* body = strstr(src, "void main()");
  CHECK(body != nullptr && strstr(body, "pmul(") == nullptr && strstr(body, "pdot") == nullptr);
  CHECK(strstr(body, "dot(") != nullptr && strstr(body, ") * (") != nullptr);
  free(src);
  return pass("infzero");
}
