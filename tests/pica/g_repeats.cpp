// The renderer's repeats (runtime/pica/replay/pipeline.h, Pipeline::hold_repeats): draws that
// differ only in the vertex shader's float uniforms are held and drawn as the instances of one
// glDrawElementsInstanced, their c0-c95 from a uniform buffer ring. Each case draws the same
// sequence through a Pipeline that holds repeats and through one that does not (every draw
// drawn when it comes), and the two colour buffers must be equal pixel for pixel:
// - more repeats in a row than one instanced call holds (vshader::instance_slots): the held draw
//   goes out when full and the rest start a new one, no instance lost or read out of range;
// - more instanced calls in one frame than the 4 MiB uniform ring holds: the ring starts over
//   in a new store, no instance's uniforms overwritten before its draw ran;
// - the depth map (pica_depth) sent to the instanced variant, a program of its own;
// - a GL error at the held draw fails it (draw_held() false), never a silent picture;
// - a FRAMEBUFFER_FLUSH keeps the draws held, and a later read of the buffer's memory
//   (Targets::sync) draws them before it writes the buffer back;
// - vertices written anew in memory between draws of the same registers end the held draw
//   (Pipeline::written): no later draw joins it with the vertices it held;
// - with the top's 2D squash (kLeverHud, hud.h): quads of the same vertices that the uniform c20
//   puts into the upper and the lower half of a 240x400 top buffer are squashed each to its own
//   edge, as when drawn one by one: a top 2D draw is never held, and a draw whose c3 makes it 2D
//   is no repeat of a held 3D draw (one squash for all instances: 15200 pixels differed); the
//   same in a 480x400 top buffer (the size repeats() classifies with is the held draw's own);
// - a GL error the draw's setup raised fails that draw (stop 0x111), held or not: the check
//   before the hold must not clear it for the checks after;
// - under the deferral (the default; kLeverDirect set is the direct path): the ring case on both, and a GL error of a listed call fails
//   draw_held() and the next draw.
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <dlfcn.h>
#include <initializer_list>
#include <stdlib.h>
#include <string.h>

#include "egl.h"
#include "pipeline.h"
#include "vsh_test.h"
#include "vshader.h"

using namespace vt;

namespace {
bool g_fail_colour_mask;  // the next glColorMaski leaves GL_INVALID_ENUM pending (hook below)
}

// Test-only: the draw's setup calls glColorMaski after its checks of the targets and before the
// hold. This definition in the executable is the one the renderer's calls reach; it calls GL's.
extern "C" GL_APICALL void GL_APIENTRY glColorMaski(GLuint index, GLboolean r, GLboolean g,
                                                    GLboolean b, GLboolean a) {
  static void (*real)(GLuint, GLboolean, GLboolean, GLboolean, GLboolean);
  if (real == nullptr)
    real = reinterpret_cast<decltype(real)>(dlsym(RTLD_NEXT, "glColorMaski"));
  real(index, r, g, b, a);
  if (g_fail_colour_mask) {
    g_fail_colour_mask = false;
    glEnable(0x7FFF);  // GL_INVALID_ENUM
  }
}

// On an OpenGL ES 3.1 context (OKARINA_GL_ES31=1) the renderer's glColorMaski is the extension's,
// reached through eglGetProcAddress (runtime/pica/replay/glcompat.cpp): the same hook there.
extern "C" __eglMustCastToProperFunctionPointerType eglGetProcAddress(const char* name) {
  static __eglMustCastToProperFunctionPointerType (*real)(const char*);
  if (real == nullptr)
    real = reinterpret_cast<decltype(real)>(dlsym(RTLD_NEXT, "eglGetProcAddress"));
  if (strcmp(name, "glColorMaskiEXT") == 0 || strcmp(name, "glColorMaskiOES") == 0)
    return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(&glColorMaski);
  return real(name);
}

namespace {

uint8_t vram[pica::kVramBytes];
uint8_t fcram[pipeline::Pipeline::kFcramBytes];
constexpr uint32_t kColour = 0x18020000, kDepth = 0x18100000;

// A float as float24 (GPU_Internal Registers - 3dbrew.html): the viewport's half sizes.
uint32_t f24(float f) {
  uint32_t b;
  memcpy(&b, &f, 4);
  if ((b & 0x7FFFFFFF) == 0) return 0;
  return (b >> 31) << 23 | (((b >> 23) & 0xFF) - 127 + 63) << 16 | ((b >> 7) & 0xFFFF);
}

// g_hud's setup with the vertex program ADD o0, c20, v0; MOV o1, v1; END: one quad (6 indices at
// VRAM 0x10100, 4 vertices of position v0 and colour v1 at 0x10200), moved by c20; a w x h RGBA8
// colour buffer; blend One, Zero; no depth test or write; c3 as given.
void setup(pica::Gpu& g, pipeline::Pipeline& p, uint32_t w, uint32_t h, const float c3[4]) {
  const uint32_t regs[][2] = {
      {0x117, 0x2}, {0x116, 0x3}, {0x11B, 0}, {0x11E, 1u << 24 | (h - 1) << 12 | w},
      {0x06E, 1u << 24 | (h - 1) << 12 | w}, {0x11D, kColour >> 3}, {0x11C, kDepth >> 3},
      {0x112, 0xF}, {0x113, 0xF}, {0x114, 0x2}, {0x115, 0x2},
      {0x25E, 0x306}, {0x229, 0x100}, {0x253, 0x100}, {0x227, 0x80000100}, {0x228, 6},
      {0x200, 0x18010000 >> 3}, {0x201, 0xFF}, {0x202, 0x10000000}, {0x242, 1}, {0x2B9, 0xA0000001},
      {0x203, 0x200}, {0x204, 0x10}, {0x205, 0x20200000}, {0x2BB, 0x10},
      {0x041, f24(float(w) / 2)}, {0x043, f24(float(h) / 2)}, {0x04C, 0}, {0x06D, 1},
      {0x107, 0x0F00}, {0x100, 0x00E40100}, {0x101, 0x01010000}};
  g.set_renderer(&p);
  for (const auto& r : regs) put(g, r[0], r[1]);
  const uint32_t code[] = {f1(kAdd, o(0), c(20), v(0), 0), f1(kMov, o(1), v(1), 0, 0), kEnd};
  const uint32_t d = desc(kAll);
  load(g, code, 3, &d, 1);
  uniform(g, 3, c3[0], c3[1], c3[2], c3[3]);
  config(g, 0, 0, 2, kMap);
}

// The quad in clip x [x0, x1], y [y0, y1], w 1, red, into the memory.
void quad(float x0, float x1, float y0, float y1) {
  const uint16_t index[6] = {0, 1, 2, 0, 2, 3};
  const float xs[4] = {x0, x1, x1, x0}, ys[4] = {y0, y0, y1, y1};
  float vertex[4][8];
  for (uint32_t k = 0; k < 4; ++k) {
    const float vx[8] = {xs[k], ys[k], -0.5f, 1, 1, 0, 0, 1};
    memcpy(vertex[k], vx, sizeof vx);
  }
  memcpy(vram + (0x18010100 - pica::kVramPhysical), index, sizeof index);
  memcpy(vram + (0x18010200 - pica::kVramPhysical), vertex, sizeof vertex);
}

struct Result {
  uint8_t* px;  // w * h RGBA, malloc'd
  uint64_t joined, calls;
  bool ok;
  uint32_t vram_drawn;  // with read_back: the colour buffer's pixels in memory that are not 0
};

// `groups` runs of `per` draws of the quad, draw j of group k moved by c20 = moves[k * per + j];
// between groups BLEND_COLOR (0x103, unused by the blend One, Zero) changes, so a group's first
// draw is no repeat of the draw before. With `hold` the pipeline holds repeats (and draws what it
// holds at the end, as replay.cpp's frame loop does).
// `extra` (or nullptr) puts registers of its own after the setup; with `error` a GL error is left
// pending before the held draw is drawn; with `read_back` the buffer is flushed and read into
// memory after the draws (vram_drawn), the memory cleared again after; with `rewrite` the quad's
// vertices are written anew (the quad 24 pixels higher) before each draw but the first, and the
// pipeline told so (Pipeline::written), as replay.cpp does for a MEMORY record.
// With `c3s`, draw i's c3 is c3s[i] (the setup's c3 before the first).
Result run(bool hold, uint32_t w, uint32_t h, const float c3[4], uint32_t groups, uint32_t per,
           const float (*moves)[2], void (*extra)(pica::Gpu&) = nullptr, bool error = false,
           bool read_back = false, bool rewrite = false, const float (*c3s)[4] = nullptr) {
  targets::Targets tg(vram);
  pipeline::Pipeline p(tg, vram, fcram);
  if (hold) p.hold_repeats();
  pica::Gpu g;
  setup(g, p, w, h, c3);
  if (extra != nullptr) extra(g);
  Result r = {nullptr, 0, 0, true, 0};
  for (uint32_t k = 0; k < groups && r.ok; ++k) {
    put(g, 0x103, k & 1);
    for (uint32_t j = 0; j < per && r.ok; ++j) {
      const float* m = moves[k * per + j];
      uniform(g, 20, m[0], m[1], 0, 0);
      if (c3s != nullptr) {
        const float* q = c3s[k * per + j];
        uniform(g, 3, q[0], q[1], q[2], q[3]);
      }
      if (rewrite && k + j > 0) {
        const float y0 = -1.0f + (4.25f + 24.0f * float(k * per + j)) / 160.0f;
        quad(-1.0f + 4.25f / 120.0f, -1.0f + 12.25f / 120.0f, y0, y0 + 8.0f / 160.0f);
        p.written(0x18010100, 0x200);
      }
      put(g, 0x25F, 1);
      put(g, 0x22F, 1);
      r.ok = g.status().stop == pica::Stop::kNone;
    }
  }
  if (error) glEnable(0x7FFF);  // GL_INVALID_ENUM, pending until the held draw's check
  if (read_back) {
    // FRAMEBUFFER_FLUSH, then a reader of the colour buffer's memory (a TextureCopy's source,
    // replay.cpp): the write-back must hold the draws still held, so they are drawn first.
    put(g, 0x111, 1);
    r.ok = r.ok && g.status().stop == pica::Stop::kNone && tg.sync(kColour, w * h * 4, false);
    r.vram_drawn = 0;
    const uint8_t* at = vram + (kColour - pica::kVramPhysical);
    for (uint32_t i = 0; i < w * h; ++i) {
      uint32_t px;
      memcpy(&px, at + 4 * i, 4);
      r.vram_drawn += px != 0;
    }
    memset(vram + (kColour - pica::kVramPhysical), 0, size_t(w) * h * 4);
  }
  r.ok = r.ok && p.draw_held();
  r.joined = p.instanced_draws(), r.calls = p.instanced_calls();
  r.px = static_cast<uint8_t*>(malloc(size_t(w) * h * 4));
  glReadPixels(0, 0, GLsizei(w), GLsizei(h), GL_RGBA, GL_UNSIGNED_BYTE, r.px);
  r.ok = r.ok && glGetError() == GL_NO_ERROR;
  return r;
}

// The pixels of the two runs that differ, and the red pixels of `a`.
void differ(const Result& a, const Result& b, uint32_t w, uint32_t h, uint32_t* n, uint32_t* red) {
  *n = *red = 0;
  for (uint32_t i = 0; i < w * h; ++i) {
    if (memcmp(a.px + 4 * i, b.px + 4 * i, 4) != 0) ++*n;
    if (a.px[4 * i] > 128) ++*red;
  }
}

}  // namespace

int main() {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  // PICA_TEST_RING=1 (run.sh, job ring): the same cases with the streams as rings (persist.h).
  if (const char* r = getenv("PICA_TEST_RING"); r != nullptr && strcmp(r, "1") == 0) {
    persist::mode = persist::Mode::kOn;
    CHECK(persist::wanted());
    printf("the streams are rings\n");
  }
  const uint32_t slots = vshader::instance_slots();
  CHECK(slots >= 2);
  const float ortho[4] = {0, 0, 0, 1};
  // A 240x320 buffer in cells of 12 pixels, the quad 8 pixels wide and high in the first cell.
  const uint32_t w = 240, h = 320;
  static float moves[400][2];
  auto cells = [](uint32_t n) {
    for (uint32_t i = 0; i < n; ++i)
      moves[i][0] = float(i % 20) * 24.0f / 240.0f, moves[i][1] = float(i / 20) * 24.0f / 320.0f;
  };
  quad(-1.0f + 4.25f / 120.0f, -1.0f + 12.25f / 120.0f, -1.0f + 4.25f / 160.0f,
       -1.0f + 12.25f / 160.0f);

  // 1. slots + 8 repeats in a row (one group): at least two instanced calls.
  {
    pipeline::levers = 0;
    const uint32_t n = slots + 8;
    cells(n);
    const Result one = run(false, w, h, ortho, 1, n, moves);
    const Result held = run(true, w, h, ortho, 1, n, moves);
    uint32_t diff, red;
    differ(held, one, w, h, &diff, &red);
    printf("%u repeats (slots %u): %llu joined in %llu calls, %u pixels differ, %u red\n", n, slots,
           (unsigned long long)held.joined, (unsigned long long)held.calls, diff, red);
    CHECK(one.ok && held.ok && one.joined == 0 && one.calls == 0);
    CHECK(held.calls >= 2 && held.joined + 2 >= n);
    CHECK(red == n * 64 && diff == 0);
    free(one.px);
    free(held.px);
  }

  // 2. more instanced calls in one frame than the 4 MiB ring holds (calls of `slots` instances,
  // 1536 bytes each, aligned): groups of 2, 4 MiB / (slots * 1536) + 20 of them.
  {
    pipeline::levers = 0;
    const uint32_t groups = (4u << 20) / (slots * 1536) + 20, n = 2 * groups;
    CHECK(n <= 400);
    cells(n);
    const Result one = run(false, w, h, ortho, groups, 2, moves);
    const Result held = run(true, w, h, ortho, groups, 2, moves);
    uint32_t diff, red;
    differ(held, one, w, h, &diff, &red);
    printf("%u groups of 2: %llu joined in %llu calls, %u pixels differ, %u red\n", groups,
           (unsigned long long)held.joined, (unsigned long long)held.calls, diff, red);
    CHECK(one.ok && held.ok);
    CHECK(held.calls + 1 >= groups && held.joined == held.calls);
    CHECK(red == n * 64 && diff == 0);
    free(one.px);
    free(held.px);
  }

  // 3. the top's 2D squash: the quad (clip x -0.2 .. 0.2) moved by c20.x +0.5 (upper half: x' =
  // 0.8 x + 0.2 w), -0.5 (lower: 0.8 x - 0.2 w), +0.5 again, into a 240x400 top buffer.
  {
    pipeline::levers = pipeline::kLeverHud;
    quad(-0.2f, 0.2f, -0.5f, 0.5f);
    const float hud_moves[3][2] = {{0.5f, 0}, {-0.5f, 0}, {0.5f, 0}};
    const Result one = run(false, 240, 400, ortho, 1, 3, hud_moves);
    const Result held = run(true, 240, 400, ortho, 1, 3, hud_moves);
    uint32_t diff, red;
    differ(held, one, 240, 400, &diff, &red);
    printf("hud: %llu joined in %llu calls, %u pixels differ\n", (unsigned long long)held.joined,
           (unsigned long long)held.calls, diff);
    CHECK(one.ok && held.ok && held.joined == 0);
    // Drawn one by one (row 200, window x = (x + 1) * 120): the upper quad 0.3 .. 0.7 squashed to
    // 0.44 .. 0.76, pixels 173-210; the lower one -0.7 .. -0.3 to -0.76 .. -0.44, pixels 29-66.
    const uint8_t* row = one.px + size_t(200) * 240 * 4;
    CHECK(row[4 * 173] > 128 && row[4 * 210] > 128 && row[4 * 172] < 128 && row[4 * 211] < 128);
    CHECK(row[4 * 29] > 128 && row[4 * 66] > 128 && row[4 * 28] < 128 && row[4 * 67] < 128);
    CHECK(diff == 0);
    free(one.px);
    free(held.px);
    pipeline::levers = 0;
  }

  // 3b. the same under the squash, the first draw 3D (c3 w 2: not top_2d, held), the next two 2D
  // (c3 = (0, 0, 0, 1)) in the upper half and the lower: neither joins the 3D draw, each is
  // squashed by itself; a fourth, 3D again, after them is held anew. The shader ignores c3.
  {
    pipeline::levers = pipeline::kLeverHud;
    quad(-0.2f, 0.2f, -0.5f, 0.5f);
    const float hud_moves[4][2] = {{0.5f, 0}, {0.5f, 0}, {-0.5f, 0}, {-0.5f, 0}};
    const float c3s[4][4] = {{0, 0, 0, 2}, {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 2}};
    const Result one = run(false, 240, 400, ortho, 1, 4, hud_moves, nullptr, false, false, false, c3s);
    const Result held = run(true, 240, 400, ortho, 1, 4, hud_moves, nullptr, false, false, false, c3s);
    uint32_t diff, red;
    differ(held, one, 240, 400, &diff, &red);
    printf("hud 3D then 2D: %llu joined in %llu calls, %u pixels differ\n",
           (unsigned long long)held.joined, (unsigned long long)held.calls, diff);
    CHECK(one.ok && held.ok && held.joined == 0);
    // Row 200: the 3D quad unsquashed over 0.3 .. 0.7 (pixels 156-203), the 2D upper one
    // squashed to 173-210 over it; the lower 2D one at 29-66, the 3D lower one at 36-83.
    const uint8_t* row = one.px + size_t(200) * 240 * 4;
    CHECK(row[4 * 156] > 128 && row[4 * 210] > 128 && row[4 * 29] > 128 && row[4 * 83] > 128);
    CHECK(diff == 0);
    free(one.px);
    free(held.px);
    pipeline::levers = 0;
  }

  // 3c. the same as 3b in a 480x400 top buffer: the held draw's size, not 240x400, is what
  // repeats() classifies a later draw by. (Equivalent to the fixed 240x400 for the two sizes
  // top_2d accepts, so no mutation of it is observable: this is the behaviour pinned.)
  {
    pipeline::levers = pipeline::kLeverHud;
    quad(-0.2f, 0.2f, -0.5f, 0.5f);
    const float hud_moves[4][2] = {{0.5f, 0}, {0.5f, 0}, {-0.5f, 0}, {-0.5f, 0}};
    const float c3s[4][4] = {{0, 0, 0, 2}, {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 2}};
    const Result one = run(false, 480, 400, ortho, 1, 4, hud_moves, nullptr, false, false, false, c3s);
    const Result held = run(true, 480, 400, ortho, 1, 4, hud_moves, nullptr, false, false, false, c3s);
    uint32_t diff, red;
    differ(held, one, 480, 400, &diff, &red);
    printf("hud 480 wide, 3D then 2D: %llu joined, %u pixels differ, %u red\n",
           (unsigned long long)held.joined, diff, red);
    CHECK(one.ok && held.ok && held.joined == 0 && diff == 0 && red > 0);
    free(one.px);
    free(held.px);
    pipeline::levers = 0;
  }

  // 4. the depth map in the variant: DEPTHMAP_SCALE -1, OFFSET 0 (depth = 0.5 at z -0.5), the
  // depth test Greater against the buffer's 0. The instanced variant is a program of its own and
  // needs pica_depth sent to it: with (0, 0) every instance would be at depth 0 and fail.
  {
    pipeline::levers = 0;
    quad(-1.0f + 4.25f / 120.0f, -1.0f + 12.25f / 120.0f, -1.0f + 4.25f / 160.0f,
         -1.0f + 12.25f / 160.0f);
    cells(3);
    auto depth = [](pica::Gpu& g) {
      put(g, 0x04D, f24(-1.0f));
      put(g, 0x04E, 0);
      put(g, 0x107, 0x0F00 | 6u << 4 | 1);
    };
    const Result one = run(false, w, h, ortho, 1, 3, moves, depth);
    const Result held = run(true, w, h, ortho, 1, 3, moves, depth);
    uint32_t diff, red, red_one;
    differ(one, one, w, h, &diff, &red_one);
    differ(held, one, w, h, &diff, &red);
    printf("depth: %llu joined in %llu calls, %u pixels differ, %u red one by one\n",
           (unsigned long long)held.joined, (unsigned long long)held.calls, diff, red_one);
    CHECK(one.ok && held.ok && held.joined > 0 && red_one == 3 * 64 && diff == 0);
    free(one.px);
    free(held.px);
  }

  // 5. a GL error at the held draw fails it by name: draw_held() is false, and so is the next
  // draw (Pipeline::draw stops at 0x111), never a silent picture.
  {
    pipeline::levers = 0;
    cells(3);
    const Result held = run(true, w, h, ortho, 1, 3, moves, nullptr, true);
    printf("error: %llu joined, held draw %s\n", (unsigned long long)held.joined,
           held.ok ? "ok" : "failed");
    CHECK(held.joined > 0 && !held.ok);
    free(held.px);
    while (glGetError() != GL_NO_ERROR) {
    }
  }

  // 5b. a GL error raised by the draw's own setup, after the checks of Targets::bind and before
  // the hold (glColorMaski here, injected by the hook above): the draw fails at once (the Gpu
  // stops at 0x111), held or not. The check before the hold used to clear the error and draw on.
  for (int hold = 0; hold < 2; ++hold) {
    pipeline::levers = pipeline::kLeverDirect;  // a direct draw fails at once; a listed one at its flush (8b)
    cells(1);
    targets::Targets tg(vram);
    pipeline::Pipeline p(tg, vram, fcram);
    if (hold) p.hold_repeats();
    pica::Gpu g;
    setup(g, p, w, h, ortho);
    uniform(g, 20, 0, 0, 0, 0);
    g_fail_colour_mask = true;
    put(g, 0x25F, 1);
    put(g, 0x22F, 1);
    const bool stopped = g.status().stop != pica::Stop::kNone;
    printf("setup error, hold %d: draw %s\n", hold, stopped ? "failed" : "went on");
    CHECK(!g_fail_colour_mask && stopped);
    while (glGetError() != GL_NO_ERROR) {
    }
  }

  // 6. draws held, FRAMEBUFFER_FLUSH (which keeps them held), then a read of the colour buffer's
  // memory: the bytes written back hold all three quads, as when drawn one by one.
  {
    pipeline::levers = 0;
    cells(3);
    const Result one = run(false, w, h, ortho, 1, 3, moves, nullptr, false, true);
    const Result held = run(true, w, h, ortho, 1, 3, moves, nullptr, false, true);
    printf("flush, read: %llu joined, %u pixels in memory (one by one %u)\n",
           (unsigned long long)held.joined, held.vram_drawn, one.vram_drawn);
    CHECK(one.ok && held.ok && held.joined > 0);
    CHECK(one.vram_drawn == 3 * 64 && held.vram_drawn == one.vram_drawn);
    free(one.px);
    free(held.px);
  }

  // 7. the same uniforms each time, but the quad's vertices written anew in memory before each
  // draw: a draw after the write is no instance of the one held before it (Pipeline::written
  // draws what is held), so each quad lands where its own vertices put it.
  {
    pipeline::levers = 0;
    static const float still[3][2] = {};
    quad(-1.0f + 4.25f / 120.0f, -1.0f + 12.25f / 120.0f, -1.0f + 4.25f / 160.0f,
         -1.0f + 12.25f / 160.0f);
    const Result one = run(false, w, h, ortho, 1, 3, still, nullptr, false, false, true);
    quad(-1.0f + 4.25f / 120.0f, -1.0f + 12.25f / 120.0f, -1.0f + 4.25f / 160.0f,
         -1.0f + 12.25f / 160.0f);
    const Result held = run(true, w, h, ortho, 1, 3, still, nullptr, false, false, true);
    uint32_t diff, red, red_one;
    differ(one, one, w, h, &diff, &red_one);
    differ(held, one, w, h, &diff, &red);
    printf("memory written between: %llu joined, %u pixels differ, %u red one by one\n",
           (unsigned long long)held.joined, diff, red_one);
    CHECK(one.ok && held.ok && red_one == 3 * 64 && diff == 0);
    free(one.px);
    free(held.px);
  }

  // 8. under the deferral (the default; kLeverDirect clear, pipeline.h; calls.h): the held draws'
  // calls are listed and made at the next flush point.
  // 8a. case 2's ring: the listed instanced draws read the store the ring gives up, so they are
  // made before it is given up. Run on the direct path too (kLeverDirect set): the same picture.
  for (const uint32_t lv : std::initializer_list<uint32_t>{0u, pipeline::kLeverDirect}) {
    pipeline::levers = lv;
    const uint32_t groups = (4u << 20) / (slots * 1536) + 20, n = 2 * groups;
    cells(n);
    const Result one = run(false, w, h, ortho, groups, 2, moves);
    const Result held = run(true, w, h, ortho, groups, 2, moves);
    pipeline::levers = 0;
    uint32_t diff, red;
    differ(held, one, w, h, &diff, &red);
    printf("%s, %u groups of 2: %llu joined in %llu calls, %u pixels differ, %u red\n",
           lv == 0 ? "deferred" : "direct", groups, (unsigned long long)held.joined, (unsigned long long)held.calls, diff, red);
    CHECK(one.ok && held.ok);
    CHECK(held.calls + 1 >= groups && held.joined == held.calls);
    CHECK(red == n * 64 && diff == 0);
    free(one.px);
    free(held.px);
  }
  // 8b. a GL error of a listed call (glColorMaski, the hook above), raised only when the list is
  // made: draw_held() is false and the next draw stops, never a frame reported drawn.
  {
    pipeline::levers = 0;
    cells(2);
    targets::Targets tg(vram);
    pipeline::Pipeline p(tg, vram, fcram);
    p.hold_repeats();
    pica::Gpu g;
    setup(g, p, w, h, ortho);
    uniform(g, 20, 0, 0, 0, 0);
    g_fail_colour_mask = true;
    put(g, 0x25F, 1);
    put(g, 0x22F, 1);
    const bool listed = g.status().stop == pica::Stop::kNone && g_fail_colour_mask;
    const bool made = p.draw_held();
    put(g, 0x103, 1);  // another draw, no repeat of the one before
    uniform(g, 20, moves[1][0], moves[1][1], 0, 0);
    put(g, 0x25F, 1);
    put(g, 0x22F, 1);
    const bool stopped = g.status().stop != pica::Stop::kNone;
    pipeline::levers = 0;
    printf("deferred, listed call's error: listed %d, draw_held %s, next draw %s\n", listed,
           made ? "ok" : "failed", stopped ? "stopped" : "went on");
    CHECK(listed && !g_fail_colour_mask && !made && stopped);
    while (glGetError() != GL_NO_ERROR) {
    }
  }

  CHECK(glGetError() == GL_NO_ERROR);
  return pass("repeats");
}
