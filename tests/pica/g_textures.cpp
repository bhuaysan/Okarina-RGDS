// The replay's texture cache (card 074-b; runtime/pica/replay/textures.h) in a headless GLES 3.2
// context, on textures we wrote: the rows uploaded so that GL's t = 0 is the last row in memory
// (A151), every mipmap level from the bytes after the one before, the sampler of a unit's
// registers, a texture decoded once and reused, dropped by a write to any of its bytes and by the
// render targets' write-back to VRAM (A153), an ETC1 block the decoder refuses; and through the
// pipeline the stops of a texture read in their order.
#include <GLES3/gl32.h>

#include <utility>
#include <sys/wait.h>
#include <unistd.h>

#include "cache_alloc.h"
#include "egl.h"
#include "profile.h"
#include "pipeline.h"
#include "targets.h"
#include "texture.h"
#include "textures.h"
#include "vsh_test.h"

using namespace vt;

namespace {

uint8_t vram[pica::kVramBytes];
uint8_t fcram[pipeline::Pipeline::kFcramBytes];

uint8_t* mem(uint32_t pa) { return vram + (pa - pica::kVramPhysical); }

// Level `level` of GL texture `texture`, read back through a framebuffer: GL's rows from t = 0.
void read_level(GLuint texture, uint32_t level, uint32_t w, uint32_t h, uint8_t* out) {
  GLuint fbo;
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture,
                         GLint(level));
  CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
  glReadPixels(0, 0, GLsizei(w), GLsizei(h), GL_RGBA, GL_UNSIGNED_BYTE, out);
  glDeleteFramebuffers(1, &fbo);
}

GLuint bound(uint32_t unit) {
  GLint t = 0;
  glActiveTexture(GL_TEXTURE0 + unit);
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &t);
  glActiveTexture(GL_TEXTURE0);
  return GLuint(t);
}

// An 8x8 RGBA8 texture at `pa`: texel (x, y), y the row in memory, is R = 16x + y, G = 32y,
// B = 7, A = 0xFF, stored as the bytes A, B, G, R at the tiled index.
void rgba8(uint32_t pa) {
  for (uint32_t y = 0; y < 8; ++y)
    for (uint32_t x = 0; x < 8; ++x) {
      uint8_t* p = mem(pa) + 4 * pica::tiled_index(x, y, 8);
      p[0] = 0xFF, p[1] = 7, p[2] = uint8_t(32 * y), p[3] = uint8_t(16 * x + y);
    }
}

pica::TexUnit unit(uint32_t addr, uint32_t format, uint32_t w, uint32_t h, uint32_t levels) {
  pica::TexUnit t = {};
  t.addr = addr, t.format = format, t.width = w, t.height = h, t.levels = levels;
  for (uint32_t l = 0; l < levels; ++l)
    t.bytes += uint32_t(pica::texture_bytes(format, w >> l, h >> l));
  return t;
}

// The draw of g_fragment (a quad over a 16x16 target, o0 the position, o1 the colour) with the
// game's output map, so texcoord0 is o2.xy, and stage 0 replacing with texture 0.
const uint32_t kSetup[][2] = {
    {0x117, 0x2}, {0x116, 0x3}, {0x11B, 0}, {0x11E, 1u << 24 | 15 << 12 | 16},
    {0x06E, 1u << 24 | 15 << 12 | 16}, {0x11D, 0x18020000 >> 3}, {0x11C, 0x18030000 >> 3},
    {0x112, 0xF}, {0x113, 0xF}, {0x114, 0x2}, {0x115, 0x2},
    {0x25E, 0x306}, {0x229, 0x100}, {0x253, 0x100}, {0x227, 0x80000100}, {0x228, 6},
    {0x200, 0x18010000 >> 3}, {0x201, 0xFF}, {0x202, 0x10000000}, {0x242, 1}, {0x2B9, 0xA0000001},
    {0x203, 0x200}, {0x204, 0x10}, {0x205, 0x20200000}, {0x2BB, 0x10},
    {0x041, 0x420000}, {0x043, 0x420000}, {0x04C, 0}, {0x06D, 1}, {0x107, 0x0F00},
    {0x100, 0x00E40100}, {0x101, 0x01010000},
    {0x0C0, 0x00030003}, {0x080, 0x00011001}, {0x064, 1}, {0x082, 8u << 16 | 8}, {0x083, 0},
    {0x084, 0}, {0x085, 0x18040000 >> 3}, {0x08E, pica::kTexRGBA8}};

void draw(pica::Gpu& g, pipeline::Pipeline& p) {
  g.set_renderer(&p);
  for (const auto& r : kSetup) put(g, r[0], r[1]);
  for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
  const uint32_t code[] = {f1(kMov, o(0), v(0), 0, 0), f1(kMov, o(1), v(1), 0, 0),
                           f1(kMov, o(2), v(1), 0, 0), kEnd};
  const uint32_t d = desc(kAll);
  load(g, code, 4, &d, 1);
  config(g, 0, 0, 3, kMap);
  put(g, 0x25F, 1);
  put(g, 0x22F, 1);
}

// Every check, with the textures stored as textures::storage says.
void checks() {
  uint8_t px[32 * 16 * 4];

  // An 8x8 RGBA8 texture: GL's row r is the memory's row 7 - r; decoded once, then reused.
  {
    textures::Cache cache;
    rgba8(0x18040000);
    const pica::TexUnit t = unit(0x18040000, pica::kTexRGBA8, 8, 8, 1);
    CHECK(cache.bind(1, t, mem(t.addr)) == pica::kNumRegs);
    CHECK(cache.size() == 1 && cache.decodes() == 1 && bound(1) != 0);
    read_level(bound(1), 0, 8, 8, px);
    for (uint32_t r = 0; r < 8; ++r)
      for (uint32_t x = 0; x < 8; ++x) {
        const uint8_t* q = px + 4 * (8 * r + x);
        CHECK(q[0] == 16 * x + (7 - r) && q[1] == 32 * (7 - r) && q[2] == 7 && q[3] == 0xFF);
      }
    CHECK(cache.bind(1, t, mem(t.addr)) == pica::kNumRegs && cache.decodes() == 1);
    // Another size at the same address is another texture.
    const pica::TexUnit tall = unit(0x18040000, pica::kTexRGBA8, 8, 16, 1);
    CHECK(cache.bind(0, tall, mem(t.addr)) == pica::kNumRegs);
    CHECK(cache.size() == 2 && cache.decodes() == 2);
    // Writes next to the textures keep them; one inside the 8x16 only drops it; the 8x8's last
    // byte drops the 8x8; after a decode again, its first byte too.
    cache.written(0x18040000 - 4, 4);
    cache.written(0x18040000 + 8 * 16 * 4, 16);
    CHECK(cache.size() == 2);
    cache.written(0x18040000 + 300, 4);
    CHECK(cache.size() == 1);
    cache.written(0x18040000 + 8 * 8 * 4 - 1, 1);
    CHECK(cache.size() == 0);
    mem(0x18040000)[3] = 0x99;  // texel (0, 0)'s red: GL's row 7
    CHECK(cache.bind(1, t, mem(t.addr)) == pica::kNumRegs && cache.decodes() == 3);
    read_level(bound(1), 0, 8, 8, px);
    CHECK(px[4 * 56] == 0x99);
    cache.written(0x18040000, 1);
    CHECK(cache.size() == 0);

    // The sampler of the game's most common setup (linear, mipmaps linear, repeat, 3 levels of a
    // 32x16 RGB565), level 1 the 16x8 after level 0's bytes, level 2 the 8x4 ... too small: two.
    pica::TexUnit m = unit(0x20100000, pica::kTexRGB565, 32, 16, 2);
    m.mag_linear = m.min_linear = m.mip_linear = true;
    m.wrap_s = pica::kWrapRepeat, m.wrap_t = pica::kWrapMirror, m.min_level = 1;
    uint8_t* src = fcram + 0x100000;
    for (uint32_t i = 0; i < 32 * 16; ++i) src[2 * i] = 0x00, src[2 * i + 1] = 0xF8;  // red
    for (uint32_t i = 0; i < 16 * 8; ++i) src[1024 + 2 * i] = 0x1F, src[1024 + 2 * i + 1] = 0;
    CHECK(cache.bind(2, m, src) == pica::kNumRegs);
    read_level(bound(2), 1, 16, 8, px);
    CHECK(px[0] == 0 && px[1] == 0 && px[2] == 0xFF && px[4 * 127 + 2] == 0xFF);
    read_level(bound(2), 0, 32, 16, px);
    CHECK(px[0] == 0xFF && px[2] == 0);
    GLint s = 0, value = 0;
    glActiveTexture(GL_TEXTURE2);
    glGetIntegerv(GL_SAMPLER_BINDING, &s);
    glActiveTexture(GL_TEXTURE0);
    CHECK(s != 0);
    glGetSamplerParameteriv(GLuint(s), GL_TEXTURE_MIN_FILTER, &value);
    CHECK(value == GL_LINEAR_MIPMAP_LINEAR);
    glGetSamplerParameteriv(GLuint(s), GL_TEXTURE_MAG_FILTER, &value);
    CHECK(value == GL_LINEAR);
    glGetSamplerParameteriv(GLuint(s), GL_TEXTURE_WRAP_S, &value);
    CHECK(value == GL_REPEAT);
    glGetSamplerParameteriv(GLuint(s), GL_TEXTURE_WRAP_T, &value);
    CHECK(value == GL_MIRRORED_REPEAT);
    float lod[2];
    glGetSamplerParameterfv(GLuint(s), GL_TEXTURE_MIN_LOD, &lod[0]);
    glGetSamplerParameterfv(GLuint(s), GL_TEXTURE_MAX_LOD, &lod[1]);
    CHECK(lod[0] == 1.0f && lod[1] == 1.0f);
    glBindTexture(GL_TEXTURE_2D, bound(2));
    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, &value);
    CHECK(value == 1);
    // Nearest, nearest mipmaps, clamp to edge.
    m.mag_linear = m.min_linear = m.mip_linear = false;
    m.wrap_s = m.wrap_t = pica::kWrapEdge;
    CHECK(cache.bind(2, m, src) == pica::kNumRegs && cache.decodes() == 4);
    glGetSamplerParameteriv(GLuint(s), GL_TEXTURE_MIN_FILTER, &value);
    CHECK(value == GL_NEAREST_MIPMAP_NEAREST);
    glGetSamplerParameteriv(GLuint(s), GL_TEXTURE_WRAP_S, &value);
    CHECK(value == GL_CLAMP_TO_EDGE);

    // An ETC1 block in differential mode whose red leaves 0..31 (31 + 1): refused, not kept.
    uint8_t* e = fcram + 0x200000;
    memset(e, 0, 32);
    e[7] = 0xF9;  // red 31, delta +1
    e[4] = 0x02;  // the diff bit (bit 33)
    const uint32_t held = cache.size();
    CHECK(cache.bind(0, unit(0x20200000, pica::kTexETC1, 8, 8, 1), e) == 0x085);
    CHECK(cache.bind(1, unit(0x20200000, pica::kTexETC1, 8, 8, 1), e) == 0x095);
    CHECK(cache.size() == held && glGetError() == GL_NO_ERROR);
  }

  // The render targets' write-back drops a texture decoded from those bytes: a 16x16 colour
  // buffer cleared to green and flushed is what the texture shows once synced.
  {
    targets::Targets tg(vram);
    textures::Cache cache;
    tg.watch(&cache);
    memset(mem(0x18020000), 0, 16 * 16 * 4);
    const pica::TexUnit t = unit(0x18020000, pica::kTexRGBA8, 16, 16, 1);
    CHECK(cache.bind(0, t, mem(t.addr)) == pica::kNumRegs && cache.size() == 1);
    pica::Gpu g;
    for (uint32_t i = 0; i < 11; ++i) put(g, kSetup[i][0], kSetup[i][1]);
    CHECK(tg.bind(g) == pica::kNumRegs);
    glClearColor(0, 1, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    // One red pixel at window (3, 12): the buffer's rows and the texture's are counted alike
    // (card 077, A162 and A151), so the texture shows it at GL's (3, 12) too.
    glEnable(GL_SCISSOR_TEST);
    glScissor(3, 12, 1, 1);
    glClearColor(1, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    uint32_t stop = 0;
    CHECK(tg.flush(g, &stop));
    CHECK(cache.size() == 1);  // the flush writes nothing to VRAM yet (A126)
    CHECK(tg.sync(t.addr, t.bytes, false) && cache.size() == 0);
    CHECK(cache.bind(0, t, mem(t.addr)) == pica::kNumRegs && cache.decodes() == 2);
    read_level(bound(0), 0, 16, 16, px);
    for (uint32_t i = 0; i < 16 * 16; ++i) {
      const bool red = i == 12 * 16 + 3;
      const uint8_t* q = px + 4 * i;
      CHECK(q[0] == (red ? 0xFF : 0) && q[1] == (red ? 0 : 0xFF) && q[2] == 0 && q[3] == 0xFF);
    }
    tg.watch(nullptr);
  }

  // Through the pipeline: an 8x8 RGBA8 texture over the 16x16 quad (texcoords 0..1 from the
  // colour attribute's x, y), then each stop of a texture read in its order.
  {
    const uint16_t quad_index[6] = {0, 1, 2, 0, 2, 3};
    memcpy(mem(0x18010100), quad_index, sizeof quad_index);
    const float quad[4][8] = {{-1, -1, -0.5f, 1, 0, 0, 0, 1}, {1, -1, -0.5f, 1, 1, 0, 0, 1},
                              {1, 1, -0.5f, 1, 1, 1, 0, 1}, {-1, 1, -0.5f, 1, 0, 1, 0, 1}};
    memcpy(mem(0x18010200), quad, sizeof quad);
    rgba8(0x18040000);
    targets::Targets tg(vram);
    // Fail the first list of each kind. Pipeline must explain its register stop to the app.
    for (auto [size, reason] : {std::pair{8 * 32, "vertex shader cache"},
                                std::pair{16 * 48, "texture cache"},
                                std::pair{8 * 24, "shader cache"}}) {
      pipeline::Pipeline failed(tg, vram, fcram);
      pica::Gpu attempt;
      fault::growth(size);
      draw(attempt, failed);
      CHECK(!fault::remaining && attempt.status().stop == pica::Stop::kRegister);
      CHECK(failed.stop_case() && strstr(failed.stop_case(), reason));
    }
    pipeline::Pipeline p(tg, vram, fcram);
    pica::Gpu g;
    draw(g, p);
    CHECK(g.status().stop == pica::Stop::kNone && p.textures().decodes() == 1);
    // Pixel (x, y) of the buffer, GL row y, samples texel (x / 2, 7 - y / 2) of memory.
    glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
    for (uint32_t y = 0; y < 16; ++y)
      for (uint32_t x = 0; x < 16; ++x) {
        const uint8_t* q = px + 4 * (16 * y + x);
        CHECK(q[0] == 16 * (x / 2) + (7 - y / 2) && q[1] == 32 * (7 - y / 2) && q[2] == 7);
      }
    // Round 152: the texture units' GLSL is made again only when what it is made from changes,
    // and the program cache holds the last text's hash. A draw whose texcoord0 comes from o2.yx
    // instead of o2.xy (the same units, the same vertex shader) has its own text and program:
    // pixel (x, y) samples texel (y / 2, 7 - x / 2), the texture turned.
    {
      pica::Gpu h;
      const uint32_t made = p.programs().size();
      draw(h, p);
      CHECK(h.status().stop == pica::Stop::kNone && p.programs().size() == made);
      put(h, 0x052, 0x1F100C0D);  // o2: x texcoord0 v, y texcoord0 u
      put(h, 0x25F, 1);
      put(h, 0x22F, 1);
      CHECK(h.status().stop == pica::Stop::kNone && p.programs().size() == made + 1);
      glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
      for (uint32_t y = 0; y < 16; ++y)
        for (uint32_t x = 0; x < 16; ++x) {
          const uint8_t* q = px + 4 * (16 * y + x);
          CHECK(q[0] == 16 * (y / 2) + (7 - x / 2) && q[1] == 32 * (7 - x / 2) && q[2] == 7);
        }
      // And back: the first program again, no new one.
      put(h, 0x052, kMap[2]);
      put(h, 0x25F, 1);
      put(h, 0x22F, 1);
      CHECK(h.status().stop == pica::Stop::kNone && p.programs().size() == made + 1);
      glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
      CHECK(px[4 * (16 * 3 + 12)] == 16 * 6 + 6 && px[4 * (16 * 3 + 12) + 1] == 32 * 6);
    }
    // Wrap values 6 and 7 are repeat, each axis by its own field (ORACLE-NOTE:
    // docs/oracle/texture-wrap-and-dot3.md, section 2): texcoords -1..1 over the 16x16 quad, so
    // pixel (x, y) samples u = (x + 0.5) / 8 - 1, texel index floor(8u) = x - 8, which repeat
    // makes x mod 8. PARAM 0x00007700 (the game's, S = T = 7): pixel (x, y) shows texel
    // (x mod 8, 7 - y mod 8) of memory. PARAM 0x00006000 (S = 6, T = 0 clamp to edge): the rows
    // whose v is below 0 (GL rows 0-7) take v's texel row 0, memory row 7.
    {
      const float wide[4][8] = {{-1, -1, -0.5f, 1, -1, -1, 0, 1}, {1, -1, -0.5f, 1, 1, -1, 0, 1},
                                {1, 1, -0.5f, 1, 1, 1, 0, 1}, {-1, 1, -0.5f, 1, -1, 1, 0, 1}};
      memcpy(mem(0x18010200), wide, sizeof wide);
      const uint32_t params[2] = {0x00007700, 0x00006000};
      for (const uint32_t param : params) {
        pica::Gpu h;
        draw(h, p);
        put(h, 0x083, param);
        put(h, 0x25F, 1);
        put(h, 0x22F, 1);
        CHECK(h.status().stop == pica::Stop::kNone);
        glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
        uint32_t wrong = 0;
        for (uint32_t y = 0; y < 16; ++y)
          for (uint32_t x = 0; x < 16; ++x) {
            const uint8_t* q = px + 4 * (16 * y + x);
            const uint32_t tx = x % 8, ty = param == 0x00007700 || y >= 8 ? 7 - y % 8 : 7;
            wrong += q[0] != 16 * tx + ty || q[1] != 32 * ty || q[2] != 7;
          }
        if (wrong != 0) printf("PARAM 0x%08X: %u pixels wrong\n", param, wrong);
        CHECK(wrong == 0);
      }
      memcpy(mem(0x18010200), quad, sizeof quad);
    }
    // A MEMORY-like write through the pipeline drops it; the next draw decodes again.
    p.written(0x18040000 + 100, 4);
    CHECK(p.textures().size() == 0);

    struct Case {
      uint32_t reg, value;
      const char* line;
    };
    const Case cases[] = {
        // texture 3 on (round 238: a unit that is off stops nothing)
        {0x080, 0x00011401, "pica: STOP TEXUNIT_CONFIG (0x080) frame 0"},
        {0x08E, 14, "pica: STOP TEXUNIT0_TYPE (0x08E) frame 0"},
        {0x052, 0x1F101F0C, "pica: STOP SH_OUTMAP_O0 (0x050) frame 0"},
        {0x085, 0x18600000 >> 3, "pica: STOP TEXUNIT0_ADDR1 (0x085) frame 0"},
        {0x085, 0x27FFFF80 >> 3, "pica: STOP TEXUNIT0_ADDR1 (0x085) frame 0"},
        {0x101, 0x01010005, "pica: STOP BLEND_FUNC (0x101) frame 0"},  // equation 5
    };
    for (const Case& k : cases) {
      pica::Gpu h;
      draw(h, p);
      CHECK(h.status().stop == pica::Stop::kNone);
      put(h, k.reg, k.value);
      put(h, 0x25F, 1);
      put(h, 0x22F, 1);
      if (!line_is(h.status(), k.line)) printf("register 0x%03X\n", k.reg);
      CHECK(line_is(h.status(), k.line));
    }
  }
  // Round 118: a texture decoded for unit 1 leaves unit 0's binding as it was: unit 0 bound
  // first (a miss), then unit 1 a miss too, as a draw binds them in turn.
  {
    textures::Cache cache;
    memset(mem(0x18040000), 0x11, 8 * 8 * 4);
    memset(mem(0x18041000), 0x22, 8 * 8 * 4);
    const pica::TexUnit a = unit(0x18040000, pica::kTexRGBA8, 8, 8, 1);
    const pica::TexUnit b = unit(0x18041000, pica::kTexRGBA8, 8, 8, 1);
    GLint zero = 0, one = 0;
    CHECK(cache.bind(0, a, mem(a.addr)) == pica::kNumRegs);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &zero);
    CHECK(cache.bind(1, b, mem(b.addr)) == pica::kNumRegs && cache.decodes() == 2);
    GLint after = 0;
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &after);
    glActiveTexture(GL_TEXTURE1);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &one);
    glActiveTexture(GL_TEXTURE0);
    if (after != zero) printf("unit 0 holds texture %d, bound %d; unit 1 %d\n", after, zero, one);
    CHECK(zero != 0 && after == zero && one != 0 && one != zero);
  }
  // Writes are compared only with the textures of their pages (textures.h pages_), and find the same
  // as a comparison with every one (scan_all): two textures on one page, one across a page's end.
  for (int all = 0; all < 2; ++all) {
    textures::scan_all = all != 0;
    textures::Cache cache;
    CHECK(!cache.made_from(0x18050000, 64));
    const pica::TexUnit a = unit(0x18050000, pica::kTexRGBA8, 8, 8, 1);
    const pica::TexUnit b = unit(0x18050400, pica::kTexRGBA8, 8, 8, 1);
    const pica::TexUnit c = unit(0x18051F00, pica::kTexRGBA8, 16, 16, 1);  // 1 KiB, two pages
    const pica::TexUnit* const three[] = {&a, &b, &c};
    for (const pica::TexUnit* t : three) {
      rgba8(t->addr);
      CHECK(cache.bind(0, *t, mem(t->addr)) == pica::kNumRegs);
    }
    CHECK(cache.size() == 3 && !cache.made_from(0x18050100, 0x300) && cache.made_from(0x180500FF, 1));
    cache.written(0x18050800, 64);  // their page, neither's bytes
    CHECK(cache.size() == 3);
    cache.written(a.addr, 4);
    CHECK(cache.size() == 2 && !cache.made_from(a.addr, 4) && cache.made_from(b.addr, 4));
    CHECK(cache.made_from(0x180522FF, 1) && !cache.made_from(0x18052300, 0x1000));
    cache.written(0x18052000, 4);  // c's second page
    CHECK(cache.size() == 1 && !cache.made_from(c.addr, c.bytes));
    cache.written(0x18000000, 0x600000);  // more pages than are looked up
    CHECK(cache.size() == 0 && !cache.made_from(b.addr, 4));
  }
  textures::scan_all = false;
  // Spike S44 (profile.h, TexMiss): with tex_slow_ns 1 ns every miss is kept, with its texture,
  // its decode and GL parts within its whole, and the thread's rusage; a hit is not; with
  // tex_slow_ns 0 nothing is. The memory counters are read when /proc has them.
  {
    textures::Cache cache;
    rgba8(0x18050000);
    const pica::TexUnit a = unit(0x18050000, pica::kTexRGBA8, 8, 8, 1);
    const pica::TexUnit b = unit(0x18051000, pica::kTexRGBA8, 16, 16, 2);
    profile::tex_slow_ns = 0;
    profile::tex_slow_n = profile::tex_slow_lost = 0;
    CHECK(cache.bind(0, b, mem(b.addr)) == pica::kNumRegs && profile::tex_slow_n == 0);
    profile::tex_slow_ns = 1;
    profile::tex_mem_each = true;
    CHECK(cache.bind(0, a, mem(a.addr)) == pica::kNumRegs && profile::tex_slow_n == 1);
    CHECK(cache.bind(0, a, mem(a.addr)) == pica::kNumRegs && profile::tex_slow_n == 1);  // a hit
    cache.written(b.addr, 4);
    profile::tex_mem_each = false;
    profile::tex_mem_mark();
    CHECK(cache.bind(1, b, mem(b.addr)) == pica::kNumRegs && profile::tex_slow_n == 2);
    const profile::TexMiss& m = profile::tex_slow[0];
    const profile::TexMiss& k = profile::tex_slow[1];
    CHECK(m.addr == a.addr && m.format == pica::kTexRGBA8 && m.width == 8 && m.height == 8 &&
          m.levels == 1 && m.bytes == 256 && m.mem_each);
    CHECK(k.addr == b.addr && k.width == 16 && k.height == 16 && k.levels == 2 &&
          k.bytes == 16 * 16 * 4 + 8 * 8 * 4 && !k.mem_each);
    const profile::TexMiss* const both[] = {&m, &k};
    for (const profile::TexMiss* x : both) {
      CHECK(x->decode_ns > 0 && x->gl_ns > 0 && x->decode_ns + x->gl_ns <= x->total_ns);
      CHECK(x->storage_ns > 0 && x->storage_ns < x->gl_ns);
      CHECK(x->minflt >= 0 && x->majflt >= 0 && x->user_ms >= 0 && x->sys_ms >= 0);
    }
    profile::MemStat probe;
    profile::memstat_read(&probe);
    const bool proc = access("/proc/pressure/memory", R_OK) == 0;
    CHECK(probe.ok == proc && m.after.ok == proc && k.before.ok == proc);
    if (proc) CHECK(probe.fault >= m.after.fault && m.after.fault >= m.before.fault &&
                    probe.free_pages > 0);
    char line[700];
    profile::format_tex_miss(line, sizeof line, k);
    printf("%s\n", line);
    static const char kHead[] =
        "TEXMISS addr 0x18051000 format 0 16x16 levels 2 bytes 1280: ms total ";
    CHECK(strncmp(line, kHead, sizeof kHead - 1) == 0);
    CHECK(strstr(line, proc ? "; memory since the mark: psi some " : "; memory not read") !=
          nullptr);
    profile::tex_slow_ns = 0;
  }
  // Spares (textures.h): none without the view path. With it a frame's two misses of one size are
  // the stock of that size, made in idle(), used by the next misses - the texture then shows its
  // own texels, on every level - and made again; new_frame() starts the count anew, so a frame
  // with one miss does not raise the stock to three. Budget 0: one a call.
  {
    textures::Cache cache;
    rgba8(0x18050000);
    memcpy(mem(0x18052000), mem(0x18050000), 256);
    memset(mem(0x18060000), 0x44, 16 * 16 * 4);
    memset(mem(0x18060400), 0x55, 8 * 8 * 4);
    const pica::TexUnit a = unit(0x18050000, pica::kTexRGBA8, 8, 8, 1);
    const pica::TexUnit b = unit(0x18052000, pica::kTexRGBA8, 8, 8, 1);
    const pica::TexUnit two = unit(0x18060000, pica::kTexRGBA8, 16, 16, 2);
    const bool on = textures::through_view();
    cache.new_frame();
    CHECK(cache.bind(0, a, mem(a.addr)) == pica::kNumRegs);
    CHECK(cache.bind(0, b, mem(b.addr)) == pica::kNumRegs);
    CHECK(cache.bind(0, two, mem(two.addr)) == pica::kNumRegs);
    CHECK(cache.spares() == 0 && cache.spares_used() == 0);
    cache.idle(0);
    CHECK(cache.spares() == (on ? 1 : 0));
    for (int i = 0; i < 4; ++i) cache.idle(0);
    CHECK(cache.spares() == (on ? 3 : 0));
    cache.written(0x18050000, 0x20000);
    CHECK(cache.size() == 0);
    cache.new_frame();
    CHECK(cache.bind(1, a, mem(a.addr)) == pica::kNumRegs);
    CHECK(cache.spares_used() == (on ? 1 : 0));
    read_level(bound(1), 0, 8, 8, px);
    for (uint32_t r = 0; r < 8; ++r)
      for (uint32_t x = 0; x < 8; ++x) CHECK(px[4 * (8 * r + x)] == 16 * x + (7 - r));
    CHECK(cache.bind(1, two, mem(two.addr)) == pica::kNumRegs);
    CHECK(cache.spares_used() == (on ? 2 : 0) && cache.spares() == (on ? 1 : 0));
    read_level(bound(1), 0, 16, 16, px);
    CHECK(px[0] == 0x44 && px[16 * 16 * 4 - 1] == 0x44);
    read_level(bound(1), 1, 8, 8, px);
    CHECK(px[0] == 0x55 && px[8 * 8 * 4 - 1] == 0x55);
    cache.idle(1000000000);
    CHECK(cache.spares() == (on ? 3 : 0) && glGetError() == GL_NO_ERROR);
  }
  // One whole frame's misses on one line (profile.h, TexFrame).
  {
    profile::tex_frame = {};
    profile::tex_slow_ns = 1;
    textures::Cache cache;
    CHECK(cache.bind(0, unit(0x18050000, pica::kTexRGBA8, 8, 8, 1), mem(0x18050000)) == pica::kNumRegs);
    CHECK(cache.bind(0, unit(0x18051000, pica::kTexA8, 64, 32, 1), mem(0x18051000)) == pica::kNumRegs);
    profile::tex_slow_ns = 0;
    profile::tex_slow_n = profile::tex_slow_lost = 0;
    const profile::TexFrame& f = profile::tex_frame;
    CHECK(f.n == 2 && f.by_n[0] == 1 && f.by_n[8] == 1 && f.by_texels[8] == 2048);
    CHECK(f.total_ns >= f.decode_ns + f.gl_ns && f.gl_ns > f.storage_ns);
    char line[400];
    profile::format_tex_frame(line, sizeof line, f);
    CHECK(strncmp(line, "2 textures, 0 into spares: ms total ", 36) == 0);
    CHECK(strstr(line, "; format 0: 1 (0 K) format 8: 1 (2 K)") != nullptr);
  }
  CHECK(glGetError() == GL_NO_ERROR);
}

}  // namespace

// The checks run twice, each in a process and a context of its own (the second run in one context
// found GL state the first had left): off Panfrost Storage::kAuto is the plain RGBA8 storage, and
// through a view, as on the RG DS Plus (textures.h, Storage), where this driver has the extension.
int main() {
  fflush(stdout);
  const pid_t child = fork();
  CHECK(child >= 0);
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  if (child == 0) {
    CHECK(!textures::through_view());
    checks();
    fflush(stdout);
    _exit(0);
  }
  int status = 0;
  CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
  const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
  const bool has_view = strstr(ext, "GL_EXT_texture_view") != nullptr ||
                        strstr(ext, "GL_OES_texture_view") != nullptr;
  textures::storage = textures::Storage::kView;
  CHECK(textures::through_view() == has_view);
  printf("texture view extension: %s\n", has_view ? "yes" : "no");
  checks();
  return pass("textures");
}
