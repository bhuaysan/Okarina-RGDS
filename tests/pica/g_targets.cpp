// The colour and depth buffers as GL targets (cards 067-a, 068-a; runtime/pica/replay/targets.h)
// on register values and VRAM bytes we wrote, in a headless GLES 3.2 context: pica::framebuffer()
// and each register it stops at, the load from VRAM's 8x8 tiles, the lazy write-back of what
// FRAMEBUFFER_FLUSH left (at a reader or writer of VRAM, a bind to other buffers, an INVALIDATE
// after draws, the end), and what FLUSH and INVALIDATE leave alone. The tile layout is checked
// against gbatek's own "Swizzled texture, 1 tile" table, not against pica::tiled_index.
#include <GLES3/gl32.h>

#include "egl.h"
#include "pica_test.h"
#include "targets.h"

namespace {

uint8_t vram[pica::kVramBytes];
constexpr uint32_t kW = 16, kH = 16, kColour = 0x18001000, kDepth = 0x18003000;
constexpr uint32_t kBytes = kW * kH * 4, kOther = 0x18005000;

// "3DS Video Texture Swizzling", "Swizzled texture, 1 tile" (3DS GPU - gbatek.html): memory
// position i of a tile holds the pixel y * 8 + x given here.
constexpr uint8_t kTile[64] = {
    0x00, 0x01, 0x08, 0x09, 0x02, 0x03, 0x0A, 0x0B, 0x10, 0x11, 0x18, 0x19, 0x12, 0x13, 0x1A, 0x1B,
    0x04, 0x05, 0x0C, 0x0D, 0x06, 0x07, 0x0E, 0x0F, 0x14, 0x15, 0x1C, 0x1D, 0x16, 0x17, 0x1E, 0x1F,
    0x20, 0x21, 0x28, 0x29, 0x22, 0x23, 0x2A, 0x2B, 0x30, 0x31, 0x38, 0x39, 0x32, 0x33, 0x3A, 0x3B,
    0x24, 0x25, 0x2C, 0x2D, 0x26, 0x27, 0x2E, 0x2F, 0x34, 0x35, 0x3C, 0x3D, 0x36, 0x37, 0x3E, 0x3F};

// The VRAM bytes of pixel (x, y) of the buffer at physical `pa`: tiles along x, then rows of tiles.
uint8_t* at(uint32_t pa, uint32_t x, uint32_t y) {
  uint32_t i = 0;
  while (kTile[i] != (y % 8) * 8 + x % 8) ++i;
  return vram + (pa - pica::kVramPhysical) + 4 * (((y / 8) * (kW / 8) + x / 8) * 64 + i);
}

void put(pica::Gpu& g, uint32_t id, uint32_t value, uint32_t mask = 0xF) {
  const uint32_t w[] = {value, hdr(id, mask, 0, false)};
  g.submit(w, 2);
}

// A 16x16 RGBA8 colour buffer and a D24S8 depth buffer, both written by draws.
void setup(pica::Gpu& g) {
  const uint32_t dim = 1u << 24 | (kH - 1) << 12 | kW;
  const uint32_t regs[][2] = {{0x117, 0x2},         {0x116, 0x3},          {0x11B, 0},
                              {0x11E, dim},         {0x06E, dim},          {0x11D, kColour >> 3},
                              {0x11C, kDepth >> 3}, {0x112, 0xF}, {0x113, 0xF}, {0x114, 3}, {0x115, 3}};
  for (const auto& r : regs) put(g, r[0], r[1]);
}

uint32_t word(const uint8_t* p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return v;
}

// A "draw" that changes only the colour buffer: a clear to R, G, B, A (0-255 each).
void paint(uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
  glClearColor(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
  glClear(GL_COLOR_BUFFER_BIT);
}

// The pattern: pixel n = y * 16 + x is R n, G 255 - n, B n ^ 0x5A, A 0x80 (VRAM bytes A, B, G,
// R), depth n * 0x10101 and stencil n (depth in bits 0-23 of the VRAM word, A124).
void fill() {
  for (uint32_t y = 0; y < kH; ++y)
    for (uint32_t x = 0; x < kW; ++x) {
      const uint8_t n = uint8_t(y * kW + x), c[4] = {0x80, uint8_t(n ^ 0x5A), uint8_t(255 - n), n};
      memcpy(at(kColour, x, y), c, 4);
      const uint32_t d = uint32_t(n) << 24 | ((n * 0x10101u) & 0xFFFFFF);
      memcpy(at(kDepth, x, y), &d, 4);
    }
}

}  // namespace

int main() {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  printf("GL_RENDERER %s\n", headless::renderer());

  // Decoding, and every register that stops it.
  {
    pica::Gpu g;
    setup(g);
    pica::Framebuffer fb;
    CHECK(pica::framebuffer(g, &fb) == pica::kNumRegs);
    CHECK(fb.colour_addr == kColour && fb.depth_addr == kDepth && fb.width == 16 && fb.height == 16);
    CHECK(fb.colour_write && fb.depth_write && fb.stencil_write);
    const uint32_t bad[][3] = {
        {0x117, 0x3, 0x117},        {0x117, 0x10002, 0x117},          {0x116, 0x2, 0x116},
        {0x11B, 0x1, 0x11B},        {0x11E, 0x0000F010, 0x11E},       {0x11E, 0x0100F00C, 0x11E},
        {0x11E, 0x0100F810, 0x11E}, {0x11E, 0x0300F010, 0x11E},       {0x06E, 0x0100F018, 0x06E},
        {0x11D, 0x20000000 >> 3, 0x11D}, {0x11D, 0x185FFF00 >> 3, 0x11D}, {0x11D, (kColour >> 3) | 1, 0x11D},
        {0x11C, 0x17FFFF00 >> 3, 0x11C}, {0x112, 0x1, 0x112},           {0x113, 0x7, 0x113},
        {0x114, 0x4, 0x114},        {0x115, 0x8, 0x115}};
    for (const auto& b : bad) {
      pica::Gpu h;
      setup(h);
      put(h, b[0], b[1]);
      CHECK(pica::framebuffer(h, &fb) == b[2]);
    }
  }

  pica::Gpu g;
  targets::Targets t(vram);
  g.set_renderer(&t);
  // As in the game's frame 0: FLUSH and INVALIDATE with nothing held and no buffer set act on
  // nothing and do not stop.
  put(g, 0x111, 1);
  put(g, 0x110, 1);
  CHECK(g.status().stop == pica::Stop::kNone);

  // Bind loads both buffers from VRAM, untiled: GL row y (window y) is the buffer's memory row
  // kH - 1 - y, the rows counted from the end as a texture's (card 077, A162).
  setup(g);
  fill();
  CHECK(t.bind(g) == pica::kNumRegs);
  static uint32_t got[kW * kH];
  auto gl = [](uint32_t n) { return (kH - 1 - n / kW) * kW + n % kW; };  // memory pixel n in GL
  glReadPixels(0, 0, kW, kH, GL_RGBA, GL_UNSIGNED_BYTE, got);
  for (uint32_t n = 0; n < kW * kH; ++n)
    CHECK(got[gl(n)] == (0x80u << 24 | (n ^ 0x5A) << 16 | (255 - n) << 8 | n));
  glReadPixels(0, 0, kW, kH, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, got);
  CHECK(glGetError() == GL_NO_ERROR);
  for (uint32_t n = 0; n < kW * kH; ++n) CHECK(got[gl(n)] == (((n * 0x10101u) & 0xFFFFFF) << 8 | n));

  // A "draw" (a clear, then one pixel at GL's x 9, y 2: memory row 13) and FLUSH, then a reader
  // of one colour byte:
  // both buffers are written back in tiles at the reader, not at the flush (A126).
  glClearColor(0x33 / 255.0f, 0x66 / 255.0f, 0x99 / 255.0f, 0xCC / 255.0f);
  glClearDepthf(1.0f);
  glClearStencil(0x5A);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  glEnable(GL_SCISSOR_TEST);
  glScissor(9, 2, 1, 1);
  glClearColor(1.0f, 0.0f, 0.0f, 1.0f);
  glClearDepthf(0.0f);
  glClearStencil(0x01);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  glDisable(GL_SCISSOR_TEST);
  const uint32_t after = kDepth + kW * kH * 4, sentinel = 0xA5A5A5A5;
  memcpy(vram + (after - pica::kVramPhysical), &sentinel, 4);
  put(g, 0x111, 1);
  CHECK(g.status().stop == pica::Stop::kNone);
  CHECK(word(at(kColour, 0, 0)) == 0x00FF5A80u && word(at(kDepth, 0, 0)) == 0x00000000u);
  CHECK(t.sync(after, 4, false));  // a reader next to the buffers: nothing is written
  CHECK(word(at(kColour, 0, 0)) == 0x00FF5A80u && word(at(kDepth, 0, 0)) == 0x00000000u);
  CHECK(t.sync(kColour + kBytes - 1, 1, false));
  for (uint32_t y = 0; y < kH; ++y)
    for (uint32_t x = 0; x < kW; ++x) {
      const bool one = x == 9 && y == kH - 1 - 2;
      CHECK(word(at(kColour, x, y)) == (one ? 0xFF0000FFu : 0x336699CCu));
      CHECK(word(at(kDepth, x, y)) == (one ? 0x01000000u : 0x5AFFFFFFu));
    }
  CHECK(word(vram + (after - pica::kVramPhysical)) == sentinel);

  // Nothing changed since that flush: a second FLUSH writes nothing. A writer of VRAM in the
  // buffers (here the test's own fill) syncs first; the next bind loads what it wrote.
  CHECK(t.sync(kDepth, kBytes, true));
  fill();
  put(g, 0x111, 1);
  CHECK(word(at(kColour, 0, 0)) == 0x00FF5A80u && g.status().stop == pica::Stop::kNone);

  // INVALIDATE drops what was not flushed; the next bind loads VRAM again (memory pixel 0 is GL's
  // top row, A162).
  CHECK(t.bind(g) == pica::kNumRegs);
  glReadPixels(0, kH - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, got);
  CHECK(got[0] == 0x805AFF00u);
  paint(0x10, 0x20, 0x30, 0x40);
  put(g, 0x110, 1);
  put(g, 0x111, 1);
  CHECK(word(at(kColour, 0, 0)) == 0x00FF5A80u);
  CHECK(t.bind(g) == pica::kNumRegs);
  glReadPixels(0, kH - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, got);
  CHECK(got[0] == 0x805AFF00u);

  // The game's pattern: a draw, FLUSH, INVALIDATE, the next bind. Nothing is written and
  // nothing is loaded: GL keeps what it holds, and VRAM gets it at the end (finish).
  paint(0x11, 0x22, 0x33, 0x44);
  put(g, 0x111, 1);
  put(g, 0x110, 1);
  CHECK(t.bind(g) == pica::kNumRegs);
  glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, got);
  CHECK(got[0] == 0x44332211u && word(at(kColour, 0, 0)) == 0x00FF5A80u);
  CHECK(t.finish());
  CHECK(word(at(kColour, 0, 0)) == 0x11223344u && word(at(kColour, 15, 15)) == 0x11223344u);

  // After a FLUSH, more draws and an INVALIDATE: the flushed bytes reach VRAM, the rest is lost,
  // and the next bind loads the flushed bytes.
  CHECK(t.bind(g) == pica::kNumRegs);
  paint(0x55, 0x66, 0x77, 0x88);
  put(g, 0x111, 1);
  CHECK(t.bind(g) == pica::kNumRegs);
  paint(0x99, 0xAA, 0xBB, 0xCC);
  put(g, 0x110, 1);
  CHECK(word(at(kColour, 0, 0)) == 0x55667788u);
  CHECK(t.bind(g) == pica::kNumRegs);
  glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, got);
  CHECK(got[0] == 0x88776655u);

  // A writer of VRAM over a buffer with draws not flushed cannot go on: false, nothing changes.
  CHECK(!t.sync(kDepth + 8, 4, true));
  put(g, 0x111, 1);

  // Draws that move to other buffers: what a flush left of the old ones is written back first.
  CHECK(t.bind(g) == pica::kNumRegs);
  paint(0x01, 0x02, 0x03, 0x04);
  put(g, 0x111, 1);
  put(g, 0x110, 1);
  put(g, 0x11D, kOther >> 3);
  CHECK(t.bind(g) == pica::kNumRegs);
  CHECK(word(at(kColour, 0, 0)) == 0x01020304u);
  put(g, 0x110, 1);
  put(g, 0x11D, kColour >> 3);

  // With COLORBUFFER_WRITE and DEPTHBUFFER_WRITE off, a bind marks nothing changed.
  put(g, 0x110, 1);
  put(g, 0x113, 0);
  put(g, 0x115, 0);
  CHECK(t.bind(g) == pica::kNumRegs);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  put(g, 0x111, 1);
  CHECK(t.finish());
  CHECK(word(at(kColour, 0, 0)) == 0x01020304u && word(at(kDepth, 0, 0)) == 0x00000000u);

  // A changed buffer that the registers move away from before a flush stops, naming the register.
  put(g, 0x113, 0xF);
  CHECK(t.bind(g) == pica::kNumRegs);
  put(g, 0x11D, (kColour + 0x2000) >> 3);
  CHECK(t.bind(g) == 0x11D);
  put(g, 0x111, 1);
  CHECK(line_is(g.status(), "pica: STOP COLORBUFFER_LOC (0x11D) frame 0"));

  // Review 146: a writer that meets one buffer (here the depth buffer) while the other owes a
  // flush's bytes writes both back first. A reader of the colour buffer then sees the flushed
  // colour, and a later write there is not overwritten at the end.
  {
    pica::Gpu h;
    targets::Targets u(vram);
    h.set_renderer(&u);
    setup(h);
    put(h, 0x114, 0);
    put(h, 0x115, 0);
    fill();
    CHECK(u.bind(h) == pica::kNumRegs);
    paint(0x11, 0x22, 0x33, 0x44);
    put(h, 0x111, 1);
    put(h, 0x110, 1);
    CHECK(u.sync(kDepth, 4, true));
    CHECK(u.sync(kColour, 4, false));
    CHECK(word(at(kColour, 0, 0)) == 0x11223344u);
    CHECK(u.sync(kColour, 4, true));
    const uint32_t beef = 0xDEADBEEF;
    memcpy(at(kColour, 0, 0), &beef, 4);
    CHECK(u.finish());
    CHECK(word(at(kColour, 0, 0)) == 0xDEADBEEFu && h.status().stop == pica::Stop::kNone);
  }

  // Round 079: the depth/stencil read-back's shader pass gives every loaded value back exactly.
  // The pattern's 256 depths n * 0x10101 (0 to 0xFFFFFF) and stencils n are loaded, flushed
  // unchanged and written back: VRAM holds the same words, depth and colour; the GL state the
  // pass uses (program, vertex array, viewport, colour mask, scissor test) is as it was.
  {
    pica::Gpu h;
    targets::Targets u(vram);
    h.set_renderer(&u);
    setup(h);
    fill();
    static uint8_t before[kBytes];
    memcpy(before, at(kDepth, 0, 0), kBytes);
    CHECK(u.bind(h) == pica::kNumRegs);
    put(h, 0x111, 1);
    glViewport(1, 2, 3, 4);
    glColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
    glEnable(GL_SCISSOR_TEST);
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    CHECK(u.sync(kDepth, 4, false));
    CHECK(u.gl_failure() == nullptr);
    for (uint32_t n = 0; n < kW * kH; ++n) {
      if (memcmp(before + 4 * n, at(kDepth, 0, 0) + 4 * n, 4) != 0)
        printf("depth word %u: 0x%08X came back as 0x%08X\n", n, word(before + 4 * n),
               word(at(kDepth, 0, 0) + 4 * n));
      CHECK(memcmp(before + 4 * n, at(kDepth, 0, 0) + 4 * n, 4) == 0);
    }
    GLint vp[4], bound = 0;
    GLboolean mask[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetBooleanv(GL_COLOR_WRITEMASK, mask);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &bound);
    CHECK(vp[0] == 1 && vp[1] == 2 && vp[2] == 3 && vp[3] == 4);
    CHECK(mask[0] && !mask[1] && mask[2] && !mask[3] && glIsEnabled(GL_SCISSOR_TEST));
    CHECK(GLuint(bound) == vao);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    CHECK(glGetError() == GL_NO_ERROR);
    // Every one of the 2^24 depths (each with a stencil byte), in 16 textures of 1024x1024. One
    // value cannot come back: llvmpipe's sampler gives n x fl(1 / (2^24 - 1)), which is 1.0 for
    // both 0xFFFFFE and 0xFFFFFF (the only two depths it does not tell apart, review 179), so
    // 0xFFFFFE is read as 0xFFFFFF. That one difference is pinned here (ledger A167).
    for (uint32_t part = 0; part < 16; ++part) {
      const bool exact = u.depth_check(part << 20, 1u << 20, 1);
      if (!exact) printf("%s\n", u.gl_failure());
      if (part < 15) CHECK(exact);
      else
        CHECK(!exact && strcmp(u.gl_failure(),
                               "the depth/stencil read-back is not exact on this GPU: 1 of 1048576 "
                               "values came back changed, the first depth 0xFFFFFE stencil 0x01 "
                               "as 0xFFFFFF 0x01") == 0);
    }
  }

  // A value other than 1, or a mask other than 0xF, stops (A88, A123).
  pica::Gpu v;
  v.set_renderer(&t);
  v.begin_frame(4);
  put(v, 0x111, 0);
  CHECK(line_is(v.status(), "pica: STOP FRAMEBUFFER_FLUSH (0x111) frame 4"));
  pica::Gpu m;
  m.set_renderer(&t);
  put(m, 0x110, 1, 0x1);
  CHECK(line_is(m.status(), "pica: STOP FRAMEBUFFER_INVALIDATE (0x110) frame 0"));
  return pass("targets");
}
