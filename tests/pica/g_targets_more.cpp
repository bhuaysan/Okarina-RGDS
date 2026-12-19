// Round 088: checks that g_targets leaves open (review 180; docs/findings.md, round 081): what
// the render targets owe memory and where they must pay it. Each block pins one place of
// runtime/pica/replay/targets.cpp that a mutation could remove without any other test failing:
//   (1) finish() writes the transfer outputs still held in GL;
//   (2) a fifth pair of buffers evicts the oldest and writes back what its flush left, at once;
//   (3) a ninth transfer output takes the oldest slot and writes that output to memory first;
//   (4) transfer() syncs its destination as a writer: an owed output that part of it covers
//       reaches memory before the new output is made;
//   (5) screen_texture() of memory that an owed output only partly covers syncs it first;
//   (7) a TextureCopy of a colour buffer held in GL (texture_copy()): what it takes and refuses,
//       the texture it goes into (sync_texture(), textures::Cache::bind), and memory afterwards;
//   (8) a TextureCopy's gaps keep what GL holds of them;
//   (9) a reader of the colour buffer leaves the depth buffer owed;
//   (10) the copy of a buffer held at 2x is the 1x pixels of its write-back.
// A sixth place (6), transfer()'s refusal of a source under an owed output, cannot be reached (see
// the end of this file).
// Every block uses only the order bind, draws, FLUSH and then readers or writers of memory, and
// never draws into a pair again after its FLUSH before the reader meets it, so it holds in the
// model where a FLUSH copies the changed buffers (round 081) and in the one where it only marks
// them as owed to memory (round 086).
#include <GLES3/gl32.h>

#include "egl.h"
#include "pica_test.h"
#include "targets.h"
#include "texture.h"
#include "textures.h"
#include "transfer.h"

namespace {

uint8_t vram[pica::kVramBytes];
uint8_t fcram[targets::kFcramBytes];

void put(pica::Gpu& g, uint32_t id, uint32_t value, uint32_t mask = 0xF) {
  const uint32_t w[] = {value, hdr(id, mask, 0, false)};
  g.submit(w, 2);
}

// A w x h RGBA8 colour buffer and a D24S8 depth buffer.
void setup_at(pica::Gpu& g, uint32_t w, uint32_t h, uint32_t colour, uint32_t depth) {
  const uint32_t dim = 1u << 24 | (h - 1) << 12 | w;
  const uint32_t regs[][2] = {{0x117, 0x2},        {0x116, 0x3},          {0x11B, 0},
                              {0x11E, dim},        {0x06E, dim},          {0x11D, colour >> 3},
                              {0x11C, depth >> 3}, {0x112, 0xF}, {0x113, 0xF}, {0x114, 3}, {0x115, 3}};
  for (const auto& r : regs) put(g, r[0], r[1]);
}

uint32_t word(const uint8_t* p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return v;
}

// The first word of a 16 x 16 buffer in VRAM (memory pixel (0, 0): a full clear gives every pixel
// the same word, R in the top byte).
uint32_t first_word(uint32_t pa) { return word(vram + (pa - pica::kVramPhysical)); }

void paint(uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
  glClearColor(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
  glClear(GL_COLOR_BUFFER_BIT);
}

// A Targets with a pair of 128 x 16 buffers bound, its colour buffer filled with pseudo-random
// bytes in VRAM and then FLUSHed: the source of a DisplayTransfer in GL (the plain kind).
constexpr uint32_t kBig = 0x18010000, kBigDepth = 0x18014000;
const pica::Transfer kPlain = {128, 16, 128, 16, 0x1000};
constexpr uint32_t kFcram = 0x20100000;  // physical; step 0x2000 is clear of the 6144-byte output

struct Source {
  pica::Gpu gpu;
  targets::Targets u;
  uint32_t in_bytes = 0, out_bytes = 0;
  uint8_t ref[128 * 16 * 3];
  Source() : u(vram, fcram) {
    gpu.set_renderer(&u);
    setup_at(gpu, 128, 16, kBig, kBigDepth);
    CHECK(pica::transfer_sizes(kPlain, &in_bytes, &out_bytes));
    uint8_t* in = vram + (kBig - pica::kVramPhysical);
    uint32_t seed = 4242;
    for (uint32_t i = 0; i < in_bytes; ++i) in[i] = uint8_t((seed = seed * 1103515245u + 12345u) >> 16);
    pica::display_transfer(kPlain, in, ref);
    CHECK(u.bind(gpu) == pica::kNumRegs);
    put(gpu, 0x111, 1);
    CHECK(gpu.status().stop == pica::Stop::kNone);
  }
  uint8_t* out(uint32_t k) { return fcram + (kFcram + k * 0x2000 - targets::kFcramPhysical); }
  // The transfer into the heap at kFcram + k * 0x2000 + `extra`, in GL: must be done.
  void run(uint32_t k, uint32_t extra = 0) {
    bool done = false;
    CHECK(u.transfer(kPlain, kBig, in_bytes, kFcram + k * 0x2000 + extra, out_bytes, &done) && done);
  }
};

// A TextureCopy of Source's 128 x 16 buffer into a 256 x 32 RGBA8 texture at kTex, 16 pixels from
// its left edge and one row of tiles from its first: lines of 128 x 8 pixels (0x100 units of 16
// bytes), 128 pixels between them.
constexpr uint32_t kTex = 0x18300000, kTexBytes = 256 * 32 * 4, kInto = kTex + (32 + 2) * 256;
const pica::TextureCopy kGap = {128 * 16 * 4, 0x100, 0x100 << 16 | 0x100, 0xC};
uint8_t* at(uint32_t pa) { return vram + (pa - pica::kVramPhysical); }

bool copy_to(targets::Targets& u, const pica::TextureCopy& c, uint32_t src, uint32_t dst) {
  uint32_t in = 0, out = 0;
  bool done = false;
  CHECK(pica::texture_copy_sizes(c, &in, &out));
  CHECK(u.texture_copy(c, src, in, dst, out, &done) && u.gl_failure() == nullptr);
  return done;
}

pica::TexUnit rgba8(uint32_t addr, uint32_t w, uint32_t h) {
  pica::TexUnit t = {};
  t.addr = addr, t.format = pica::kTexRGBA8, t.width = w, t.height = h, t.levels = 1;
  t.bytes = w * h * 4;
  return t;
}

// The texture bound to unit 0 holds what texture_decode() makes of `ref`.
void same_texels(const uint8_t* ref, uint32_t w, uint32_t h) {
  static uint8_t want[256 * 512 * 4], got[256 * 512 * 4];
  CHECK(pica::texture_decode(pica::kTexRGBA8, w, h, ref, w * h * 4, want, true) ==
        pica::TexResult::kOk);
  GLint texture = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
  GLuint fbo = 0;
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, GLuint(texture), 0);
  glReadPixels(0, 0, GLsizei(w), GLsizei(h), GL_RGBA, GL_UNSIGNED_BYTE, got);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDeleteFramebuffers(1, &fbo);
  CHECK(memcmp(want, got, w * h * 4) == 0);
}

}  // namespace

int main() {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);

  // (1) finish() writes a transfer output that nothing read or wrote in memory.
  {
    Source s;
    memset(s.out(0), 0xA5, s.out_bytes);
    s.run(0);
    CHECK(s.out(0)[0] == 0xA5 && s.out(0)[s.out_bytes - 1] == 0xA5);  // held in GL
    CHECK(s.u.finish());
    CHECK(memcmp(s.out(0), s.ref, s.out_bytes) == 0);
  }

  // (2) Five pairs that share no byte: the fifth bind evicts the pair bound longest ago, and the
  // bytes its FLUSH left are in VRAM when the bind returns, not only at the end. The others are
  // still held, not written. Only colour is drawn (depth reads and writes off, as g_targets'
  // review-146 block).
  {
    pica::Gpu h;
    targets::Targets u(vram);
    h.set_renderer(&u);
    uint32_t colour[5], depth[5];
    for (uint32_t k = 0; k < 5; ++k) {
      colour[k] = 0x18100000 + k * 0x2000, depth[k] = colour[k] + 0x1000;
      memset(vram + (colour[k] - pica::kVramPhysical), 0, 16 * 16 * 4);
    }
    setup_at(h, 16, 16, colour[0], depth[0]);
    put(h, 0x114, 0);
    put(h, 0x115, 0);
    for (uint32_t k = 0; k < 4; ++k) {
      put(h, 0x11D, colour[k] >> 3);
      put(h, 0x11C, depth[k] >> 3);
      CHECK(u.bind(h) == pica::kNumRegs);
      paint(0x10 + k, 0x20, 0x30, 0x40);
      put(h, 0x111, 1);
    }
    CHECK(h.status().stop == pica::Stop::kNone);
    for (uint32_t k = 0; k < 4; ++k) CHECK(first_word(colour[k]) == 0);  // none paid yet
    put(h, 0x11D, colour[4] >> 3);
    put(h, 0x11C, depth[4] >> 3);
    CHECK(u.bind(h) == pica::kNumRegs);
    CHECK(first_word(colour[0]) == 0x10203040u);  // the evicted pair paid at the bind
    for (uint32_t k = 1; k < 5; ++k) CHECK(first_word(colour[k]) == 0);
    paint(0x14, 0x20, 0x30, 0x40);
    put(h, 0x111, 1);
    CHECK(u.finish());
    for (uint32_t k = 0; k < 5; ++k) CHECK(first_word(colour[k]) == (((0x10u + k) << 24) | 0x203040u));
    CHECK(h.status().stop == pica::Stop::kNone);
  }

  // (3) Nine outputs owed to nine destinations: the ninth takes the slot of the one made first,
  // and that one is in memory when the transfer returns; the other eight are still held in GL.
  {
    Source s;
    for (uint32_t k = 0; k < 9; ++k) memset(s.out(k), 0xA5, s.out_bytes);
    for (uint32_t k = 0; k < 8; ++k) s.run(k);
    for (uint32_t k = 0; k < 8; ++k) CHECK(s.out(k)[0] == 0xA5);
    s.run(8);
    CHECK(memcmp(s.out(0), s.ref, s.out_bytes) == 0);
    for (uint32_t k = 1; k < 9; ++k) CHECK(s.out(k)[0] == 0xA5 && s.out(k)[s.out_bytes - 1] == 0xA5);
    CHECK(s.u.finish());
    for (uint32_t k = 0; k < 9; ++k) CHECK(memcmp(s.out(k), s.ref, s.out_bytes) == 0);
  }

  // (4) A transfer whose destination covers part of an owed output makes that output memory's
  // first, so the new bytes win there. Output slot 1 holds A; slot 0 is free again (its output
  // was read), so the new output B takes slot 0 and finish() writes slot 0 before slot 1: without
  // the destination's sync, A's stale bytes would overwrite B's where they meet.
  {
    Source s;
    memset(s.out(0), 0xA5, 0x4000);
    memset(s.out(1), 0xA5, 0x4000);
    s.run(0);  // slot 0 owed
    s.run(1);  // A in slot 1, at out(1)
    CHECK(s.u.sync(kFcram, 1, false));  // reads slot 0's output: written, slot 0 free
    CHECK(memcmp(s.out(0), s.ref, s.out_bytes) == 0 && s.out(1)[0] == 0xA5);
    const uint32_t half = 3 * 128 * 8;  // 8 of the 16 rows
    s.run(1, half);                     // B: out(1) + half, covers A's second half
    // With the sync A is in memory now (all of it, B's range included); without it, still 0xA5.
    CHECK(memcmp(s.out(1), s.ref, half) == 0);
    CHECK(s.u.finish());
    // Memory: A's first half, then B whole from out(1) + half (B's bytes win over A's second half).
    CHECK(memcmp(s.out(1), s.ref, half) == 0);
    CHECK(memcmp(s.out(1) + half, s.ref, s.out_bytes) == 0);
  }

  // (5) screen_texture() of 8 rows where a 16-row output is owed: not the output's own texture,
  // so the screen is loaded from memory, after the output was written there. A screen is 240
  // pixels wide, so this block makes a 240 x 16 transfer of its own.
  {
    const pica::Transfer tr = {240, 16, 240, 16, 0x1000};
    const uint32_t src = 0x18020000, src_depth = 0x18024000, dst = 0x20200000;
    uint32_t in_bytes = 0, out_bytes = 0;
    CHECK(pica::transfer_sizes(tr, &in_bytes, &out_bytes));
    pica::Gpu h;
    targets::Targets u(vram, fcram);
    h.set_renderer(&u);
    setup_at(h, 240, 16, src, src_depth);
    uint8_t* in = vram + (src - pica::kVramPhysical);
    for (uint32_t i = 0; i < in_bytes; ++i) in[i] = uint8_t(i * 5 + (i >> 7) + 1);
    static uint8_t ref[240 * 16 * 3];
    pica::display_transfer(tr, in, ref);
    uint8_t* out = fcram + (dst - targets::kFcramPhysical);
    memset(out, 0xA5, out_bytes);
    CHECK(u.bind(h) == pica::kNumRegs);
    put(h, 0x111, 1);
    bool done = false;
    CHECK(u.transfer(tr, src, in_bytes, dst, out_bytes, &done) && done && out[0] == 0xA5);
    const GLuint texture = u.screen_texture(dst, 8, 0);  // the output's first 8 rows
    CHECK(texture != 0 && u.gl_failure() == nullptr);
    CHECK(memcmp(out, ref, out_bytes) == 0);  // the output was written to memory first
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    static uint8_t texels[240 * 8 * 4];
    glReadPixels(0, 0, 240, 8, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    for (uint32_t n = 0; n < 240 * 8; ++n)
      CHECK(texels[4 * n] == ref[3 * n + 2] && texels[4 * n + 1] == ref[3 * n + 1] &&
            texels[4 * n + 2] == ref[3 * n] && texels[4 * n + 3] == 255);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    CHECK(glGetError() == GL_NO_ERROR);
  }

  // (6) transfer()'s refusal of a source that an owed output covers is not tested: it cannot be
  // reached, so the mutation that removes it is equivalent. The source must be exactly the colour
  // buffer of a held pair. An output made while that pair is held is refused earlier (its
  // destination meets a held buffer, another loop of transfer()); a pair bound while an output
  // is owed over its bytes reads them in bind() (sync), which writes the output to memory and
  // ends its debt.

  // (7) A TextureCopy of a whole held colour buffer, with the textures stored as GL_RGBA8 and
  // through a view (textures.h, Storage; the RG DS Plus's way).
  const textures::Storage ways[] = {textures::Storage::kRgba8, textures::Storage::kView};
  for (const textures::Storage storage : ways) {
    textures::storage = storage;
    // The texture made from memory through a view is made anew, plain, for the first patch.
    const uint32_t decodes = textures::through_view() ? 2 : 1;
    Source s;
    textures::Cache cache;
    s.u.watch(&cache);
    static uint8_t before[kTexBytes], ref[kTexBytes];
    for (uint32_t i = 0; i < kTexBytes; ++i) before[i] = uint8_t(i * 7 + (i >> 8));
    memcpy(at(kTex), before, kTexBytes);
    const pica::TexUnit t = rgba8(kTex, 256, 32);
    targets::Patch patch;
    CHECK(s.u.sync_texture(t, &patch) && patch.fbo == 0);
    CHECK(cache.bind(0, t, at(kTex), calls::direct(), &patch) == pica::kNumRegs);
    same_texels(before, 256, 32);

    memcpy(ref, before, kTexBytes);
    pica::texture_copy(kGap, at(kBig), ref + (kInto - kTex));
    CHECK(copy_to(s.u, kGap, kBig, kInto));
    CHECK(memcmp(at(kTex), before, kTexBytes) == 0);  // in GL alone
    CHECK(s.u.sync_texture(t, &patch) && patch.fbo != 0);
    CHECK(patch.x == 16 && patch.y == 8 && patch.w == 128 && patch.h == 16);
    CHECK(memcmp(at(kTex), before, kTexBytes) == 0);
    CHECK(cache.bind(0, t, at(kTex), calls::direct(), &patch) == pica::kNumRegs);
    CHECK(cache.decodes() == decodes);
    same_texels(ref, 256, 32);

    // Drawn into and copied again: another patch over the same texture, and none of the copy
    // before in memory.
    CHECK(s.u.bind(s.gpu) == pica::kNumRegs);
    paint(0x12, 0x34, 0x56, 0x78);
    CHECK(!copy_to(s.u, kGap, kBig, kInto));  // not flushed: the caller's, whose sync() stops it
    put(s.gpu, 0x111, 1);
    const uint64_t made = patch.made;
    CHECK(copy_to(s.u, kGap, kBig, kInto));
    CHECK(memcmp(at(kTex), before, kTexBytes) == 0);
    CHECK(s.u.sync_texture(t, &patch) && patch.fbo != 0 && patch.made != made);
    CHECK(cache.bind(0, t, at(kTex), calls::direct(), &patch) == pica::kNumRegs);
    CHECK(cache.decodes() == decodes);  // the same texture object, its pixels from GL
    static uint8_t flat[128 * 16 * 4];
    for (uint32_t i = 0; i < sizeof flat; i += 4) flat[i] = 0x78, flat[i + 1] = 0x56, flat[i + 2] = 0x34, flat[i + 3] = 0x12;
    memcpy(ref, before, kTexBytes);
    pica::texture_copy(kGap, flat, ref + (kInto - kTex));
    same_texels(ref, 256, 32);

    // Textures that the copy is not a rectangle of - another format, another width, one that ends
    // inside it - read memory: the copy is there, its gaps as they were, and the texture made from
    // those bytes is dropped.
    const uint32_t other[][3] = {{kTex, 128, 64}, {kTex, 512, 16}, {kTex, 256, 16}, {kInto + 256, 256, 8}};
    for (const auto& o : other) {
      memcpy(at(kTex), before, kTexBytes);
      cache.written(kTex, kTexBytes);
      CHECK(s.u.bind(s.gpu) == pica::kNumRegs);
      put(s.gpu, 0x111, 1);
      CHECK(copy_to(s.u, kGap, kBig, kInto));
      CHECK(s.u.sync_texture(rgba8(o[0], o[1], o[2]), &patch) && patch.fbo == 0);
      CHECK(memcmp(at(kTex), ref, kTexBytes) == 0);
      CHECK(!cache.made_from(kTex, kTexBytes));
    }
    pica::TexUnit ia8 = rgba8(kTex, 256, 64);
    ia8.format = pica::kTexIA8;
    memcpy(at(kTex), before, kTexBytes);
    CHECK(s.u.bind(s.gpu) == pica::kNumRegs);
    put(s.gpu, 0x111, 1);
    CHECK(copy_to(s.u, kGap, kBig, kInto));
    CHECK(s.u.sync_texture(ia8, &patch) && patch.fbo == 0 && memcmp(at(kTex), ref, kTexBytes) == 0);

    // A writer of part of it: the copy reaches memory first. Of all of it: it is nothing.
    memcpy(at(kTex), before, kTexBytes);
    CHECK(s.u.bind(s.gpu) == pica::kNumRegs);
    put(s.gpu, 0x111, 1);
    CHECK(copy_to(s.u, kGap, kBig, kInto));
    CHECK(s.u.sync(kInto + 64, 16, true) && memcmp(at(kTex), ref, kTexBytes) == 0);
    memcpy(at(kTex), before, kTexBytes);
    CHECK(s.u.bind(s.gpu) == pica::kNumRegs);
    put(s.gpu, 0x111, 1);
    CHECK(copy_to(s.u, kGap, kBig, kInto));
    CHECK(s.u.sync(kTex, kTexBytes, true) && memcmp(at(kTex), before, kTexBytes) == 0);
    CHECK(s.u.finish() && memcmp(at(kTex), before, kTexBytes) == 0);

    // What texture_copy() leaves to the caller: the colour buffer VRAM holds already (after
    // finish()); lines that are not a row of tiles; a gap of half a tile; a part of the buffer;
    // an output over a held buffer.
    CHECK(!copy_to(s.u, kGap, kBig, kInto));
    CHECK(s.u.bind(s.gpu) == pica::kNumRegs);
    put(s.gpu, 0x111, 1);
    CHECK(!copy_to(s.u, {kGap.size, 0x80, 0x100 << 16 | 0x80, 0xC}, kBig, kInto));
    CHECK(!copy_to(s.u, {kGap.size, 0x100, 0x100 << 16 | 0x80, 0xC}, kBig, kInto));
    CHECK(!copy_to(s.u, {kGap.size, 0x100, 8 << 16 | 0x100, 0xC}, kBig, kInto));
    CHECK(!copy_to(s.u, {kGap.size / 2, 0x100, 0x100 << 16 | 0x100, 0xC}, kBig, kInto));
    CHECK(!copy_to(s.u, {kGap.size, 0, 0, 0x8}, kBig, kBigDepth));
    // Without gaps it is an image of the buffer's own width; finish() writes it.
    memset(at(kTex), 0xA5, kTexBytes);
    CHECK(copy_to(s.u, {kGap.size, 0, 0, 0x8}, kBig, kTex));
    CHECK(s.u.sync_texture(rgba8(kTex, 128, 32), &patch) && patch.fbo != 0 && patch.x == 0 && patch.y == 16);
    CHECK(at(kTex)[0] == 0xA5);
    CHECK(s.u.finish() && memcmp(at(kTex), at(kBig), kGap.size) == 0 && at(kTex)[kGap.size] == 0xA5);
    s.u.watch(nullptr);
    textures::storage = textures::Storage::kAuto;
  }

  // (8) A second copy, whose gaps hold the first one's pixels: the first is in memory, not lost,
  // although the second's span covers it.
  {
    const uint32_t small = 0x18030000, small_depth = 0x18031000, into = kTex + 20 * 256;
    Source s;
    put(s.gpu, 0x11E, 1u << 24 | 7u << 12 | 64);
    put(s.gpu, 0x06E, 1u << 24 | 7u << 12 | 64);
    put(s.gpu, 0x11D, small >> 3);
    put(s.gpu, 0x11C, small_depth >> 3);
    CHECK(s.u.bind(s.gpu) == pica::kNumRegs);
    paint(1, 2, 3, 4);
    put(s.gpu, 0x111, 1);
    memset(at(kTex), 0xA5, kTexBytes);
    CHECK(copy_to(s.u, {64 * 8 * 4, 0, 0, 0x8}, small, into) && at(into)[0] == 0xA5);
    CHECK(copy_to(s.u, kGap, kBig, kTex));
    CHECK(word(at(into)) == 0x01020304u && at(kTex)[0] == 0xA5);
    CHECK(s.u.finish());
    static uint8_t ref[kTexBytes];
    memset(ref, 0xA5, kTexBytes);
    for (uint32_t i = 0; i < 64 * 8; ++i) memcpy(ref + (into - kTex) + 4 * i, at(into), 4);
    pica::texture_copy(kGap, at(kBig), ref);
    CHECK(memcmp(at(kTex), ref, kTexBytes) == 0);
  }

  // (9) Drawn into both buffers: a read of the colour buffer writes colour alone; the depth
  // buffer's bytes are there once something reads them.
  {
    Source s;
    memset(at(kBigDepth), 0, s.in_bytes);
    CHECK(s.u.bind(s.gpu) == pica::kNumRegs);
    paint(9, 8, 7, 6);
    glDepthMask(GL_TRUE);
    glClearDepthf(1.0f);
    glClear(GL_DEPTH_BUFFER_BIT);
    put(s.gpu, 0x111, 1);
    CHECK(s.u.sync(kBig, s.in_bytes, false));
    CHECK(word(at(kBig)) == 0x09080706u && word(at(kBigDepth)) == 0);
    CHECK(s.u.sync(kBigDepth, 4, false) && (word(at(kBigDepth)) & 0xFFFFFF) == 0xFFFFFF);
  }

  // (10) At 2x (native_screens, twice_screens): a 240 x 320 buffer of made-up bytes, held at 480 x
  // 640, copied into a 256 x 512 texture.
  {
    targets::native_screens = targets::twice_screens = true;
    const uint32_t src = 0x18100000, src_depth = 0x18180000, size = 240 * 320 * 4;
    const pica::TextureCopy c = {size, 0x1E0, 0x20 << 16 | 0x1E0, 0xC};
    pica::Gpu h;
    targets::Targets u(vram, fcram);
    h.set_renderer(&u);
    setup_at(h, 240, 320, src, src_depth);
    uint32_t seed = 99;
    for (uint32_t i = 0; i < size; ++i) at(src)[i] = uint8_t((seed = seed * 1103515245u + 12345u) >> 16);
    static uint8_t ref[256 * 512 * 4];
    memset(at(kTex), 0x5A, sizeof ref);
    memset(ref, 0x5A, sizeof ref);
    pica::texture_copy(c, at(src), ref + 256);
    CHECK(u.bind(h) == pica::kNumRegs && u.bound_gl_width() == 480);
    put(h, 0x111, 1);
    CHECK(copy_to(u, c, src, kTex + 256));
    targets::Patch patch;
    textures::Cache cache;
    const pica::TexUnit t = rgba8(kTex, 256, 512);
    CHECK(u.sync_texture(t, &patch) && patch.x == 8 && patch.y == 192 && patch.w == 240 && patch.h == 320);
    CHECK(cache.bind(0, t, at(kTex), calls::direct(), &patch) == pica::kNumRegs);
    same_texels(ref, 256, 512);
    CHECK(u.finish() && memcmp(at(kTex), ref, sizeof ref) == 0);
    targets::native_screens = targets::twice_screens = false;
  }
  CHECK(glGetError() == GL_NO_ERROR);
  glFinish();
  return pass("targets_more");
}
