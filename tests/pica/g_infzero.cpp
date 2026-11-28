// The vertex shader's products of 0 and an infinity (round 123; runtime/pica/vsh.cpp,
// statement()): GPU_Shader Instruction Set - 3dbrew.html, "Floating-Point Behavior", gives
// "inf * 0" = "0", "Including inside MUL, MAD, DP4, etc.", and "NaN * 0" = "NaN". One program
// with each of MUL, MAD, DP4, DP3 and the game's own sequence (RCP of 0, then MUL by 0), run by the
// reference interpreter vsh_run() and by GL on the translation, each output checked against the
// values worked out by hand from the page; IEEE products would give NaN in each of them.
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
const uint32_t kCode[] = {f1(kMov, o(0), v(1), 0, 0),     f1(kMul, o(1), c(0), v(0), 0),
                          mad(o(2), v(0), c(1), v(1), 0), f1(kDp4, o(3), c(0), v(2), 0),
                          f1(kDp3, o(4), c(0), v(2), 0),  f1(kRcp, r(0), c(2), 0, 0),
                          f1(kMul, o(5), c(2), r(0), 0),  f1(kMul, o(6), c(2), v(3), 0),
                          kEnd};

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

}  // namespace

int main() {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  pica::Gpu g;
  const uint32_t d = desc(kAll);
  load(g, kCode, sizeof kCode / 4, &d, 1);
  uniform(g, 0, 0, kInf, 0, 2);
  uniform(g, 1, 0, kInf, 3, 0);
  uniform(g, 2, 0, 0, 0, 0);
  config(g, 0, 0, 7, kMap);
  pica::VshConfig cfg;
  CHECK(pica::vsh_config(g, &cfg) == pica::kNumRegs);
  float in[1][16][4] = {};
  const float v0[4] = {kInf, 0, NAN, 5}, v1[4] = {1, 2, 3, 4}, v2[4] = {kInf, 0, 7, 5};
  const float v3[4] = {NAN, NAN, NAN, NAN};
  memcpy(in[0][0], v0, 16), memcpy(in[0][1], v1, 16), memcpy(in[0][2], v2, 16);
  memcpy(in[0][3], v3, 16);

  // The interpreter.
  float out[16][4] = {};
  CHECK(pica::vsh_run(g, cfg, in[0], out) == pica::kNumRegs);
  CHECK(is(out[1], 0, 0, NAN, 10));
  CHECK(is(out[2], 1, 2, NAN, 4));
  CHECK(is(out[3], 10, 10, 10, 10));
  CHECK(is(out[4], 0, 0, 0, 0));
  CHECK(is(out[5], 0, 0, 0, 0));
  CHECK(is(out[6], NAN, NAN, NAN, NAN));

  // GL on the translation: the same values (pica_o1-o6).
  vshader::Cache cache;
  uint32_t shader, inputs;
  CHECK(cache.get(g, cfg, &shader, &inputs) == pica::kNumRegs && inputs == 15);
  float got[1][8][4];
  run_gl(shader, cfg, -1, 0, 1, in, got);
  CHECK(is(got[0][1], 0, 0, NAN, 10));
  CHECK(is(got[0][2], 1, 2, NAN, 4));
  CHECK(is(got[0][3], 10, 10, 10, 10));
  CHECK(is(got[0][4], 0, 0, 0, 0));
  CHECK(is(got[0][5], 0, 0, 0, 0));
  CHECK(is(got[0][6], NAN, NAN, NAN, NAN));
  CHECK(matches(g, cfg, -1, 0, 1, in, got));
  return pass("infzero");
}
