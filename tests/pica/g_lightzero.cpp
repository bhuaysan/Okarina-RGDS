// A291's colour channels narrowed by pica::zero_factor (runtime/pica/combiner.h,
// replay/pipeline.cpp): with lighting off, stage 0 RGB Modulate(source 1, texture 0) and stages
// 1-5 passing Previous on, a draw whose fragments all meet a texel of RGB 0 has the colour 0
// whatever the lighting's output, and is drawn; one fragment on a texel above 0 stops it by
// name, and so do a combine but Modulate and a later stage that changes the RGB. The setup is
// g_textures' (a quad over a 16x16 RGBA8 target, texcoords 0..1 from the colour attribute, an
// 8x8 RGBA8 texture, nearest, so every texel is sampled) with textures we wrote.
#include <GLES3/gl32.h>

#include "egl.h"
#include "pipeline.h"
#include "targets.h"
#include "texture.h"
#include "vsh_test.h"

using namespace vt;

namespace {

uint8_t vram[pica::kVramBytes];
uint8_t fcram[pipeline::Pipeline::kFcramBytes];

uint8_t* mem(uint32_t pa) { return vram + (pa - pica::kVramPhysical); }

// The textures: every texel R, G, B, A; `odd` 1 puts R = 1 into texel (5, 2) alone.
constexpr uint32_t kRamp = 0x18040000, kBlack = 0x18041000, kSpeck = 0x18042000,
                   kWhite = 0x18043000, kSpeckBlue = 0x18044000;
void fill(uint32_t pa, uint8_t r, uint8_t g, uint8_t b, uint8_t a, bool odd) {
  for (uint32_t y = 0; y < 8; ++y)
    for (uint32_t x = 0; x < 8; ++x) {
      uint8_t* p = mem(pa) + 4 * pica::tiled_index(x, y, 8);
      p[0] = a, p[1] = b, p[2] = g, p[3] = uint8_t(odd && x == 5 && y == 2 ? 1 : r);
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

// The registers set, the draw not yet kicked off: stage 0 Replace of texture `tex` (lit false),
// or with lighting off (LIGHTING_ENABLE0 0, ENABLE1 1) RGB Modulate(source 1, texture 0) and
// alpha Replace of texture 0 (lit true); stages 1-5 Previous.
void setup(pica::Gpu& g, pipeline::Pipeline& p, uint32_t tex, bool lit) {
  g.set_renderer(&p);
  for (const auto& r : kSetup) put(g, r[0], r[1]);
  put(g, 0x085, tex >> 3);
  put(g, 0x0C0, lit ? 0x0EE30E31u : 0x00030003u);
  put(g, 0x0C2, lit ? 1u : 0u);
  for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
  put(g, 0x08F, lit ? 0u : 1u);
  put(g, 0x1C6, lit ? 1u : 0u);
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
  fill(kRamp, 0x40, 0x50, 0x60, 0x70, false);
  fill(kBlack, 0, 0, 0, 0x80, false);
  fill(kSpeck, 0, 0, 0, 0x80, true);
  fill(kWhite, 0xFF, 0xFF, 0xFF, 0x90, false);
  fill(kSpeckBlue, 0, 0, 0, 0x80, false);
  mem(kSpeckBlue)[4 * pica::tiled_index(5, 2, 8) + 1] = 1;  // B = 1 in texel (5, 2) alone
  targets::Targets tg(vram);
  pipeline::Pipeline p(tg, vram, fcram);
  const char kStage0[] = "pica: STOP TEXENV0_SOURCE (0x0C0) frame 0";
  const char kCase[] = "TEXENV0_SOURCE (0x0C0) with lighting off reaches a colour";
  // The buffer filled with the plain texture first: what a draw that is not done leaves.
  auto plain = [&p]() {
    pica::Gpu g;
    setup(g, p, kRamp, false);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && all(0x40, 0x50, 0x60, 0x70));
  };
  auto stopped = [&p, &kStage0, &kCase](pica::Gpu& g) {
    const bool ok = line_is(g.status(), kStage0) && p.stop_case() != nullptr &&
                    strcmp(p.stop_case(), kCase) == 0;
    if (!ok) printf("not stopped: %s\n", p.stop_case() ? p.stop_case() : "-");
    return ok && all(0x40, 0x50, 0x60, 0x70);  // nothing written
  };

  // Texture RGB 0 under every fragment: drawn, 0 x value = 0 in R, G, B, the texture's alpha.
  plain();
  {
    pica::Gpu g;
    setup(g, p, kBlack, true);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && p.stop_case() == nullptr);
    CHECK(all(0, 0, 0, 0x80));
  }
  // The arguments the other way round: Modulate(texture 0, source 1).
  plain();
  {
    pica::Gpu g;
    setup(g, p, kBlack, true);
    put(g, 0x0C0, 0x0EE30E13);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && all(0, 0, 0, 0x80));
  }
  // The operand applied first: One minus source color of a white texture is 0.
  plain();
  {
    pica::Gpu g;
    setup(g, p, kWhite, true);
    put(g, 0x0C1, 0x10);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && all(0, 0, 0, 0x90));
  }
  // The game's blend (RGB Source alpha, One minus source alpha; alpha One, Zero) over the
  // plain texture: alpha 0x80 of colour 0 over 0x40, 0x50, 0x60.
  plain();
  {
    pica::Gpu g;
    setup(g, p, kBlack, true);
    put(g, 0x101, 0x01760000);
    go(g);
    CHECK(g.status().stop == pica::Stop::kNone && p.stop_case() == nullptr);
    uint8_t px[4];
    glReadPixels(3, 3, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    // 0x40 x (1 - 128/255) = 31.87, 0x50 x ... = 39.84, 0x60 x ... = 47.81 (GL rounds, A154).
    if (!(px[0] >= 31 && px[0] <= 32 && px[1] >= 39 && px[1] <= 40 && px[2] >= 47 &&
          px[2] <= 48 && px[3] == 0x80))
      printf("blend: %02X %02X %02X %02X\n", px[0], px[1], px[2], px[3]);
    CHECK(px[0] >= 31 && px[0] <= 32 && px[1] >= 39 && px[1] <= 40 && px[2] >= 47 &&
          px[2] <= 48 && px[3] == 0x80);
  }

  // What still stops, the buffer as the plain draw left it.
  const struct {
    uint32_t tex, reg, value;
    const char* what;
  } cases[] = {
      {kSpeck, 0, 0, "one texel with R = 1"},
      {kBlack, 0x0C1, 0x10, "One minus source color of black: 1"},
      {kBlack, 0x0C2, 2, "Add(source 1, texture 0)"},
      {kBlack, 0x0C2, 8, "Multiply then add"},
      {kBlack, 0x0CA, 2, "stage 1 RGB Add(previous, constant)"},
      {kBlack, 0x0CC, 1, "stage 1 RGB scale 2x"},
      {kBlack, 0x0F9, 1, "stage 5 RGB operand One minus source color"},
      {kBlack, 0x0C0, 0x0EE30E11, "Modulate(source 1, source 1)"},
      {kBlack, 0x0C0, 0x0EE10E31, "the alpha from source 1 too (Replace of it)"},
  };
  for (const auto& k : cases) {
    plain();
    pica::Gpu g;
    setup(g, p, k.tex, true);
    if (k.reg == 0x0CA) put(g, 0x0C8, 0x0FFF0FEF);  // stage 1 RGB: previous, constant
    if (k.reg != 0) put(g, k.reg, k.value);
    go(g);
    const bool ok = stopped(g);
    if (!ok) printf("case: %s\n", k.what);
    CHECK(ok);
  }

  // Falsifier, round 192: where zero_factor()'s other checks are, and where its count looks.
  // A later stage whose RGB is Replace of source 1 itself (not of Previous): the colour is the
  // lighting's value, so a texture of RGB 0 under stage 0 must not let it through.
  plain();
  {
    pica::Gpu g;
    setup(g, p, kBlack, true);
    put(g, 0x0C8, 0x0FFF0FF1);  // stage 1 RGB Replace(source 1)
    go(g);
    const bool ok = stopped(g);
    if (!ok) printf("case: stage 1 RGB Replace(source 1)\n");
    CHECK(ok);
  }
  // Stage 0 RGB Replace(source 1), stage 1 RGB Modulate(source 1, previous): the first stage
  // that reads source 1 is no Modulate, and the product is value x value.
  plain();
  {
    pica::Gpu g;
    setup(g, p, kBlack, true);
    put(g, 0x0C0, 0x0EE30EE1);
    put(g, 0x0C2, 0);
    put(g, 0x0C8, 0x0FFF0FF1);
    put(g, 0x0CA, 1);
    go(g);
    const bool ok = stopped(g);
    if (!ok) printf("case: stage 0 Replace(source 1), stage 1 Modulate(source 1, previous)\n");
    CHECK(ok);
  }
  // One texel with B = 1 (R and G 0): counted, so it stops.
  plain();
  {
    pica::Gpu g;
    setup(g, p, kSpeckBlue, true);
    go(g);
    const bool ok = stopped(g);
    if (!ok) printf("case: one texel with B = 1\n");
    CHECK(ok);
  }
  // The Modulate in stage 1 (stage 0 reads no source 1 or 2): its own other argument is tested,
  // not stage 0's. Stage 0 RGB Modulate(texture 0, constant 0) has an argument of 0; stage 1
  // RGB Modulate(source 1, texture 0) over the ramp has not: it stops, at stage 1.
  plain();
  {
    pica::Gpu g;
    setup(g, p, kRamp, true);
    put(g, 0x0C0, 0x0EE30EE3);
    put(g, 0x0C2, 1);
    put(g, 0x0C3, 0);
    put(g, 0x0C8, 0x0FFF0F31);
    put(g, 0x0CA, 1);
    go(g);
    const bool ok = line_is(g.status(), "pica: STOP TEXENV1_SOURCE (0x0C8) frame 0") &&
                    p.stop_case() != nullptr &&
                    strcmp(p.stop_case(),
                           "TEXENV1_SOURCE (0x0C8) with lighting off reaches a colour") == 0 &&
                    all(0x40, 0x50, 0x60, 0x70);
    if (!ok) printf("case: stage 1 Modulate(source 1, ramp) after a zero stage 0\n");
    CHECK(ok);
  }
  // And drawn when stage 1's own other argument is 0: stage 0 Replace(texture 0) of black,
  // stage 1 RGB Modulate(source 1, previous).
  plain();
  {
    pica::Gpu g;
    setup(g, p, kBlack, true);
    put(g, 0x0C0, 0x0EE30EE3);
    put(g, 0x0C2, 0);
    put(g, 0x0C8, 0x0FFF0FF1);
    put(g, 0x0CA, 1);
    go(g);
    const bool ok = g.status().stop == pica::Stop::kNone && p.stop_case() == nullptr;
    if (!ok) printf("case: stage 1 Modulate(source 1, previous of black)\n");
    CHECK(ok && all(0, 0, 0, 0x80));
  }
  // Both counts in one draw: a zero_factor draw whose blend reads the destination alpha over a
  // buffer whose alpha a lit draw left unknown. The zero count passes (texture RGB 0); the count
  // of round 118 must still run its own program (the record) and stop the draw.
  plain();
  {
    pica::Gpu u;  // the alpha from source 1, the colour the ramp's: the buffer listed, recorded
    setup(u, p, kRamp, false);
    put(u, 0x08F, 0);
    put(u, 0x1C6, 1);
    put(u, 0x0C0, 0x0EE10EE3);
    put(u, 0x0C2, 0);
    go(u);
    CHECK(u.status().stop == pica::Stop::kNone && p.stop_case() == nullptr);
    CHECK(all(0x40, 0x50, 0x60, 0x70));
    pica::Gpu g;
    setup(g, p, kBlack, true);
    put(g, 0x101, 0x01860000);  // RGB: source alpha, destination alpha
    go(g);
    const bool ok = line_is(g.status(), "pica: STOP BLEND_FUNC (0x101) frame 0") &&
                    p.stop_case() != nullptr &&
                    strcmp(p.stop_case(),
                           "BLEND_FUNC (0x101) reads a colour buffer's alpha left unknown by "
                           "lighting off") == 0 &&
                    all(0x40, 0x50, 0x60, 0x70);
    if (!ok) printf("case: zero_factor draw blending the destination alpha over the record\n");
    CHECK(ok);
  }
  CHECK(glGetError() == GL_NO_ERROR);
  return pass("lightzero");
}
