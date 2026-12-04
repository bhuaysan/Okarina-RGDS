// Fragment lighting through the renderer (runtime/pica/lighting.h, replay/pipeline.cpp; ROADMAP
// item 136): a draw with lighting on whose stage 0 reads source 1 (the fragment primary colour)
// stops by name with its reason in the STOP line, and writes nothing. The setup is g_lightzero's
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

constexpr uint32_t kRamp = 0x18040000;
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
  // Ambient only: let through by the lighting, stopped at stage 0 (no primary colour yet).
  plain();
  {
    pica::Gpu g;
    setup(g, p, true);
    go(g);
    CHECK(stopped(g, "pica: STOP TEXENV0_SOURCE (0x0C0) frame 0",
                  "TEXENV0_SOURCE (0x0C0) reads the lighting's primary colour: not implemented"));
  }
  CHECK(glGetError() == GL_NO_ERROR);
  return pass("lighting_draw");
}
