// Fragment lighting through the renderer (runtime/pica/lighting.h, replay/pipeline.cpp; ROADMAP
// item 136): a draw with lighting on whose stage 0 reads source 1 (the fragment primary colour)
// is drawn with source 1 the global plus the enabled lights' ambient colours, clamped, alpha 1;
// the pixels are pinned by hand and equal combiner_run()'s colour. What is not implemented stops
// by name with its reason in the STOP line, and writes nothing. The setup is g_lightzero's
// (a quad over a 16x16 RGBA8 target, texcoords 0..1 from the colour attribute, an 8x8 RGBA8
// texture we wrote, nearest), with lighting on: lights 0 and 1, ambient only.
#include <GLES3/gl32.h>

#include "egl.h"
#include "lighting.h"
#include "pipeline.h"
#include "targets.h"
#include "texture.h"
#include "vsh_test.h"

using namespace vt;

namespace {

uint8_t vram[pica::kVramBytes];
uint8_t fcram[pipeline::Pipeline::kFcramBytes];

uint8_t* mem(uint32_t pa) { return vram + (pa - pica::kVramPhysical); }

constexpr uint32_t kRamp = 0x18040000, kBlack = 0x18041000;
void fill(uint32_t pa, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  for (uint32_t y = 0; y < 8; ++y)
    for (uint32_t x = 0; x < 8; ++x) {
      uint8_t* p = mem(pa) + 4 * pica::tiled_index(x, y, 8);
      p[0] = a, p[1] = b, p[2] = g, p[3] = r;
    }
}

const uint32_t kSetup[][2] = {
    {0x117, 0x2}, {0x116, 0x3}, {0x11B, 0}, {0x11E, 1u << 24 | 15 << 12 | 16},
    {0x06E, 1u << 24 | 15 << 12 | 16}, {0x11D, 0x18020000 >> 3}, {0x11C, 0x18030000 >> 3},
    {0x112, 0xF}, {0x113, 0xF}, {0x114, 0x2}, {0x115, 0x2},
    {0x25E, 0x306}, {0x229, 0x100}, {0x253, 0x100}, {0x227, 0x80000100}, {0x228, 6},
    {0x200, 0x18010000 >> 3}, {0x201, 0xFF}, {0x202, 0x10000000}, {0x242, 1}, {0x2B9, 0xA0000001},
    {0x203, 0x200}, {0x204, 0x10}, {0x205, 0x20200000}, {0x2BB, 0x10},
    {0x041, 0x420000}, {0x043, 0x420000}, {0x04C, 0}, {0x06D, 1}, {0x107, 0x0F00},
    {0x100, 0x00E40100}, {0x101, 0x01010000},
    {0x080, 0x00011001}, {0x064, 1}, {0x082, 8u << 16 | 8}, {0x083, 0},
    {0x084, 0}, {0x08E, pica::kTexRGBA8}};

// The registers set, the draw not yet kicked off. `lit`: lighting on, lights 0 and 1
// (NUM_LIGHTS 1, PERMUTATION 0x10), directional, diffuse 0, CONFIG0 0x80000400, CONFIG1
// 0xFF7FFFFF; stage 0 RGB Modulate(source 1, texture 0), alpha Replace of texture 0. Else
// lighting off and stage 0 Replace of texture 0. Stages 1-5 pass it on.
void setup(pica::Gpu& g, pipeline::Pipeline& p, bool lit) {
  g.set_renderer(&p);
  for (const auto& r : kSetup) put(g, r[0], r[1]);
  put(g, 0x085, kRamp >> 3);
  put(g, 0x0C0, lit ? 0x0EE30E31u : 0x00030003u);
  put(g, 0x0C2, lit ? 1u : 0u);
  for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
  put(g, 0x08F, lit ? 1u : 0u);
  put(g, 0x1C6, lit ? 0u : 1u);
  put(g, 0x1C0, 0);
  put(g, 0x1C2, 1);
  put(g, 0x1D9, 0x10);
  put(g, 0x1C3, 0x80000400);
  put(g, 0x1C4, 0xFF7FFFFF);
  for (uint32_t id = 0; id < 2; ++id) {
    put(g, pica::light_reg(id), 0x0FF3FCFF);
    put(g, pica::light_reg(id) + 3, 0x05A2208D);
    put(g, pica::light_reg(id) + 9, 1);
  }
  const uint32_t code[] = {f1(kMov, o(0), v(0), 0, 0), f1(kMov, o(1), v(1), 0, 0),
                           f1(kMov, o(2), v(1), 0, 0), kEnd};
  const uint32_t d = desc(kAll);
  load(g, code, 4, &d, 1);
  config(g, 0, 0, 3, kMap);
}

void go(pica::Gpu& g) {
  put(g, 0x25F, 1);
  put(g, 0x22F, 1);
}

// Every pixel of the bound 16x16 colour buffer exactly R, G, B, A.
bool all(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  uint8_t px[16 * 16 * 4];
  glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
  for (uint32_t i = 0; i < 16 * 16; ++i)
    if (px[4 * i] != r || px[4 * i + 1] != g || px[4 * i + 2] != b || px[4 * i + 3] != a) {
      printf("pixel %u: %02X %02X %02X %02X\n", i, px[4 * i], px[4 * i + 1], px[4 * i + 2],
             px[4 * i + 3]);
      return false;
    }
  return true;
}

}  // namespace

int main() {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  const uint16_t quad_index[6] = {0, 1, 2, 0, 2, 3};
  memcpy(mem(0x18010100), quad_index, sizeof quad_index);
  const float quad[4][8] = {{-1, -1, -0.5f, 1, 0, 0, 0, 1}, {1, -1, -0.5f, 1, 1, 0, 0, 1},
                            {1, 1, -0.5f, 1, 1, 1, 0, 1}, {-1, 1, -0.5f, 1, 0, 1, 0, 1}};
  memcpy(mem(0x18010200), quad, sizeof quad);
  fill(kRamp, 0x40, 0x50, 0x60, 0x70);
  fill(kBlack, 0, 0, 0, 0x80);
  targets::Targets tg(vram);
  pipeline::Pipeline p(tg, vram, fcram);
  // The buffer filled with the plain texture first: what a draw that is not done leaves.
  auto plain = [&p]() {
    pica::Gpu g;
    setup(g, p, false);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && all(0x40, 0x50, 0x60, 0x70));
  };
  // A stop: the register's line, the case with its reason, nothing written.
  auto stopped = [&p](pica::Gpu& g, const char* line, const char* stop_case) {
    const bool ok = line_is(g.status(), line) && p.stop_case() != nullptr &&
                    strcmp(p.stop_case(), stop_case) == 0;
    if (!ok) printf("not stopped as %s: %s\n", stop_case, p.stop_case() ? p.stop_case() : "-");
    return ok && all(0x40, 0x50, 0x60, 0x70);
  };

  // A light with a diffuse colour: the light's register, by name and reason.
  plain();
  {
    pica::Gpu g;
    setup(g, p, true);
    put(g, pica::light_reg(1) + 2, 0x00100000);
    go(g);
    CHECK(stopped(g, "pica: STOP LIGHT1_DIFFUSE (0x152) frame 0",
                  "LIGHT1_DIFFUSE (0x152) is not 0: diffuse lighting not implemented"));
  }
  // A lookup table enabled.
  plain();
  {
    pica::Gpu g;
    setup(g, p, true);
    put(g, 0x1C4, 0xFF7EFFFF);
    go(g);
    CHECK(stopped(g, "pica: STOP LIGHTING_CONFIG1 (0x1C4) frame 0",
                  "LIGHTING_CONFIG1 (0x1C4) enables a lookup table: not implemented"));
  }
  // Source 2 (the secondary colour): stage 0.
  plain();
  {
    pica::Gpu g;
    setup(g, p, true);
    put(g, 0x0C0, 0x0EE30E32);
    go(g);
    CHECK(stopped(g, "pica: STOP TEXENV0_SOURCE (0x0C0) frame 0",
                  "TEXENV0_SOURCE (0x0C0) reads the lighting's secondary colour: not "
                  "implemented"));
  }
  // Drawn. Each case: registers over the setup, the pixel every fragment writes (by hand: the
  // 8-bit colour sums, clamped at 0xFF, times the texel 0x40, 0x50, 0x60 of alpha 0x70, the GL
  // write rounding to nearest), checked also against combiner_run() on the decoded combiner.
  const struct {
    const char* what;
    uint32_t regs[6][2];  // {0, 0}: none
    uint8_t want[4];
  } drawn[] = {
      // Two lights 0, 1 (the setup), ambient 0x5A, 0x88, 0x8D each, the global 0: R 0xB4; G
      // 0x110 and B 0x11A saturate. 0xB4 x 0x40 / 0xFF = 45.2; G, B the texel's.
      {"two lights, G and B saturating", {}, {45, 0x50, 0x60, 0x70}},
      // One light (NUM_LIGHTS 0), the global 0x10 each: 0x6A, 0x98, 0x9D; x 0x40, 0x50, 0x60 /
      // 0xFF = 26.6, 47.7, 59.1.
      {"one light over the global", {{0x1C2, 0}, {0x1C0, 0x01004010}}, {27, 48, 59, 0x70}},
      // Three lights in the order 7, 2, 4 (PERMUTATION 0x427), their ambients R 0x20 B 0x10;
      // R 0x10 G 0x30; 0x08 each; light 0 (0x5A, 0x88, 0x8D) not enabled: 0x38, 0x38, 0x18;
      // 14.05, 17.6, 9.04.
      {"three lights by the permutation",
       {{0x1C2, 2}, {0x1D9, 0x427}, {0x1B3, 0x02000010}, {0x163, 0x0100C000},
        {0x183, 0x00802008}},
       {14, 18, 9, 0x70}},
      // The global ambient alone counts (0x80, 0x40, 0x20; both lights' ambients 0): 32.1,
      // 20.1, 12.05.
      {"the global ambient, lights at 0", {{0x1C0, 0x08010020}, {0x143, 0}, {0x153, 0}},
       {32, 20, 12, 0x70}},
      // The alpha from source 1 too (stage 0 alpha Modulate(source 1, texture 0)): 1.0 x 0x70.
      {"alpha Modulate(source 1, texture 0)", {{0x0C0, 0x0E310E31}, {0x0C2, 0x00010001}},
       {45, 0x50, 0x60, 0x70}},
  };
  for (const auto& k : drawn) {
    plain();
    pica::Gpu g;
    setup(g, p, true);
    for (const auto& r : k.regs)
      if (r[0] != 0) put(g, r[0], r[1]);
    // The reference: combiner_run() on the decoded combiner, the texel and the vertex colour
    // (texcoords, unread by stage 0), rounded as GL writes it.
    pica::Combiner c;
    CHECK(pica::combiner_config(g, &c) == pica::kNumRegs && c.lit);
    const float texel[3][4] = {{0x40 / 255.0f, 0x50 / 255.0f, 0x60 / 255.0f, 0x70 / 255.0f}};
    const float primary[4] = {0, 0, 0, 1};
    float ref[4];
    pica::combiner_run(c, primary, texel, ref);
    bool same = true;
    for (uint32_t n = 0; n < 4; ++n) same &= uint8_t(ref[n] * 255.0f + 0.5f) == k.want[n];
    if (!same) printf("%s: combiner_run %f %f %f %f\n", k.what, ref[0], ref[1], ref[2], ref[3]);
    CHECK(same);
    go(g);
    const bool ok = g.status().stop == pica::Stop::kNone && p.stop_case() == nullptr &&
                    all(k.want[0], k.want[1], k.want[2], k.want[3]);
    if (!ok) printf("case: %s\n", k.what);
    CHECK(ok);
  }
  // The same stages with lighting off first (A291's stand-in for source 1, drawn because the
  // texture's RGB is 0: g_lightzero), then lit: the two programs differ (the lit one reads
  // pica_lit), so the second must not reuse the first's (fshader::Cache's key). A pipeline of
  // its own, so that the lighting-off draw's program is made first.
  {
    targets::Targets tg2(vram);
    pipeline::Pipeline p2(tg2, vram, fcram);
    pica::Gpu u;
    setup(u, p2, true);
    put(u, 0x085, kBlack >> 3);
    put(u, 0x08F, 0);
    put(u, 0x1C6, 1);
    go(u);
    CHECK(u.status().stop == pica::Stop::kNone && p2.stop_case() == nullptr &&
          all(0, 0, 0, 0x80));
    pica::Gpu g;
    setup(g, p2, true);
    go(g);
    const bool ok = g.status().stop == pica::Stop::kNone && all(45, 0x50, 0x60, 0x70);
    if (!ok) printf("case: lit after the same stages with lighting off\n");
    CHECK(ok);
  }
  CHECK(glGetError() == GL_NO_ERROR);
  return pass("lighting_draw");
}
