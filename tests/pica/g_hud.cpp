// The top's 2D draws under the panel lever (runtime/pica/replay/hud.h, pipeline.h kLeverHud;
// docs/spikes/S24-hud-aspect.md), on draws and programs we wrote. First the classification on
// the CPU: the box classes and their boundaries, the squash of each class, the renderer's levers
// of the app's mask, the fitted box against the per-vertex box, a fit whose check fails (made or
// kept) falling back to the per-vertex box, every component probed, and the draws left
// unchanged (a vertex outside its bytes, a w not above 0). Then through the pipeline into a
// 240x400 and a 480x400 top buffer: orthographic quads wholly in the upper half, wholly in the
// lower half, across the middle and over the whole screen land where the rule puts them with the
// lever and where they always did without it; a perspective draw (c3 not (0, 0, 0, 1)) and a
// draw into a 240x320 bottom buffer are untouched.
#include <GLES3/gl32.h>
#include <math.h>

#include <initializer_list>

#include "egl.h"
#include "hud.h"
#include "pipeline.h"
#include "vsh_test.h"

using namespace vt;

namespace {

// --- The CPU part: a program, a Draw and its Vertices built here. ---

// One float x4 attribute (v0) in buffer 0, `n` vertices of 16 bytes, indices 0..n-1.
struct Mesh {
  float v[64][4];
  uint16_t index[64];
  uint32_t n;
  pica::Draw d;
  hud::Vertices m;
};

void mesh(Mesh* s, uint32_t n) {
  s->n = n;
  for (uint32_t i = 0; i < n; ++i) s->index[i] = uint16_t(i);
  s->d = {};
  s->d.count = n;
  s->d.attributes = 1;
  s->d.attr[0] = {false, 0, 3, 4, 0, 0, {0, 0, 0, 0}};
  s->d.buffer[0] = {true, 0x18010000, 16};
  s->m = {reinterpret_cast<const uint8_t*>(s->index), n, 0, n - 1, {}, {}};
  s->m.array[0] = reinterpret_cast<const uint8_t*>(s->v);
  s->m.bytes[0] = n * 16;
}

// The program `code` (descriptors kAll, kX), c3 = (0, 0, 0, 1), c4 as given, o0 the position.
void program(pica::Gpu& g, const uint32_t* code, uint32_t n, const float c4[4],
             pica::VshConfig* v) {
  const uint32_t d[2] = {desc(kAll), desc(kX)};
  load(g, code, n, d, 2);
  uniform(g, 3, 0, 0, 0, 1);
  uniform(g, 4, c4[0], c4[1], c4[2], c4[3]);
  config(g, 0, 0, 1, kMap);
  CHECK(pica::vsh_config(g, v) == pica::kNumRegs);
}

bool near(float a, float b) { return fabsf(a - b) <= 1e-5f; }

void cpu() {
  // The classes of a box (hud.h): full from <= -0.95 to >= 0.95, else by the half it is in
  // (clamped to the screen, 0.001 past the middle still one half), else across.
  CHECK(hud::of_box(-1, 1) == hud::Class::kFull && hud::of_box(-0.95f, 0.95f) == hud::Class::kFull);
  CHECK(hud::of_box(-83, 40) == hud::Class::kFull);
  CHECK(hud::of_box(-0.94f, 0.95f) == hud::Class::kCentre);
  CHECK(hud::of_box(-0.95f, 0.94f) == hud::Class::kCentre);
  CHECK(hud::of_box(-3.0f, -0.44f) == hud::Class::kLow);  // S24's minimap, off the screen's edge
  CHECK(hud::of_box(-0.5f, 0.0f) == hud::Class::kLow && hud::of_box(-0.5f, 0.0009f) == hud::Class::kLow);
  CHECK(hud::of_box(-0.5f, 0.002f) == hud::Class::kCentre);
  CHECK(hud::of_box(0.25f, 0.97f) == hud::Class::kHigh && hud::of_box(-0.0009f, 0.5f) == hud::Class::kHigh);
  CHECK(hud::of_box(-0.002f, 0.5f) == hud::Class::kCentre);
  CHECK(hud::of_box(-0.3f, 0.3f) == hud::Class::kCentre);
  // The squash, (a - 1, b) of x' = a x + b w: low 0.8 x - 0.2 w, high 0.8 x + 0.2 w, centre 0.8 x.
  float s[2];
  hud::squash_of(hud::Class::kLow, s);
  CHECK(s[0] == -0.2f && s[1] == -0.2f);
  hud::squash_of(hud::Class::kHigh, s);
  CHECK(s[0] == -0.2f && s[1] == 0.2f);
  hud::squash_of(hud::Class::kCentre, s);
  CHECK(s[0] == -0.2f && s[1] == 0.0f);
  hud::squash_of(hud::Class::kFull, s);
  CHECK(s[0] == 0.0f && s[1] == 0.0f);
  hud::squash_of(hud::Class::kNone, s);
  CHECK(s[0] == 0.0f && s[1] == 0.0f);
  // The renderer's levers of the app's mask: bit 0 as given, bit 4 only with the top on the
  // panel (the app's top_fills_panel; t_app's lever case runs the app's own call).
  CHECK(pipeline::renderer_levers(1, false) == 1 && pipeline::renderer_levers(16, false) == 0);
  CHECK(pipeline::renderer_levers(24, true) == 16 && pipeline::renderer_levers(25, true) == 17);
  CHECK(pipeline::renderer_levers(8, true) == 0 && pipeline::renderer_levers(17, false) == 1);
  CHECK(pipeline::renderer_levers(184, true) == 176 && pipeline::renderer_levers(128, false) == 128);
  CHECK(pipeline::renderer_levers(312, true) == 304 && pipeline::renderer_levers(256, false) == 256);
  CHECK((pipeline::kRendererLevers & 12u) == 0);  // never the guest's bits 2, 3
  CHECK(pipeline::renderer_levers(56, true) == 48 && pipeline::renderer_levers(32, false) == 32);
  // Bit 0 (kLeverDirect) as given: the defaults 0 and 24 keep it clear (the deferral).
  CHECK((pipeline::renderer_levers(0, false) & pipeline::kLeverDirect) == 0);
  CHECK((pipeline::renderer_levers(24, true) & pipeline::kLeverDirect) == 0);
  CHECK((pipeline::renderer_levers(25, true) & pipeline::kLeverDirect) != 0);
  // Bit 5 (kLeverSeparable) as given, linked programs when clear: 0, 24 and -1's 24 keep it clear.
  CHECK((pipeline::renderer_levers(0, false) & pipeline::kLeverSeparable) == 0);
  CHECK((pipeline::renderer_levers(24, true) & pipeline::kLeverSeparable) == 0);
  CHECK((pipeline::renderer_levers(32, true) & pipeline::kLeverSeparable) != 0);
  // Bit 6 (kLeverSingle) as given, the slots when clear: 0, 24 and -1's 24 keep it clear.
  CHECK((pipeline::renderer_levers(0, false) & pipeline::kLeverSingle) == 0);
  CHECK((pipeline::renderer_levers(24, true) & pipeline::kLeverSingle) == 0);
  CHECK(pipeline::renderer_levers(512, false) == pipeline::kLeverNoRing && pipeline::renderer_levers(536, true) == 528);
  CHECK(pipeline::renderer_levers(88, true) == 80 && pipeline::renderer_levers(64, false) == 64);
  // Bits 11 and 12 (kLeverWords, kLeverNoKeep) as given; bit 10 is the guest's.
  CHECK(pipeline::renderer_levers(4120, true) == (16 | pipeline::kLeverNoKeep));
  CHECK(pipeline::renderer_levers(0x1C00, false) == (pipeline::kLeverWords | pipeline::kLeverNoKeep));
  CHECK((pipeline::kRendererLevers & 1024u) == 0);
  // top_2d: 240 or 480 x 400 with c3 (0, 0, 0, 1).
  pica::VshConfig t = {};
  t.c[3][3] = 1;
  CHECK(hud::top_2d(240, 400, t) && hud::top_2d(480, 400, t));
  CHECK(!hud::top_2d(240, 320, t) && !hud::top_2d(400, 240, t) && !hud::top_2d(256, 400, t));
  t.c[3][2] = -1;
  CHECK(!hud::top_2d(240, 400, t));
  t.c[3][2] = 0, t.c[3][3] = 0.5f;
  CHECK(!hud::top_2d(240, 400, t));

  // An affine program: o0 = v0, then o0.x = c4 . v0. 40 vertices, x/w from -0.9 to 0.3.
  const float c4[4] = {0.5f, 0.25f, 0.0f, -0.1f};
  const uint32_t affine[] = {f1(kMov, o(0), v(0), 0, 0), f1(kDp4, o(0), c(4), v(0), 1), kEnd};
  pica::Gpu g;
  pica::VshConfig vc;
  program(g, affine, 3, c4, &vc);
  Mesh* a = static_cast<Mesh*>(calloc(1, sizeof(Mesh)));
  mesh(a, 40);
  float want0 = 1e9f, want1 = -1e9f;
  for (uint32_t i = 0; i < 40; ++i) {
    const float x = -1.0f + 0.05f * float(i), y = float(i % 7) - 3.0f, w = 1.0f + 0.25f * float(i % 3);
    a->v[i][0] = x, a->v[i][1] = y, a->v[i][2] = 0.5f, a->v[i][3] = w;
    const float px = (0.5f * x + 0.25f * y - 0.1f * w) / w;
    want0 = fminf(want0, px), want1 = fmaxf(want1, px);
  }
  hud::Classifier exact, auto_;
  exact.set_path(hud::Classifier::Path::kExact);
  float e0 = 0, e1 = 0, f0 = 0, f1v = 0;
  const hud::Stats s0 = hud::stats;
  const hud::Class ce = exact.classify(g, vc, a->d, a->m, &e0, &e1);
  CHECK(hud::stats.exact == s0.exact + 1 && hud::stats.runs == s0.runs + 40);
  CHECK(near(e0, want0) && near(e1, want1));
  const hud::Stats s1 = hud::stats;
  const hud::Class cf = auto_.classify(g, vc, a->d, a->m, &f0, &f1v);
  // The fit: a base run, one per component (4), three checks; no exact run.
  CHECK(hud::stats.fitted == s1.fitted + 1 && hud::stats.fits_made == s1.fits_made + 1);
  CHECK(hud::stats.exact == s1.exact && hud::stats.runs == s1.runs + 1 + 4 + 3);
  CHECK(ce == cf && cf == hud::of_box(want0, want1) && cf == hud::Class::kCentre);
  CHECK(near(f0, e0) && near(f1v, e1));
  // The same draw again: the kept fit, checked at one vertex.
  const hud::Stats s2 = hud::stats;
  CHECK(auto_.classify(g, vc, a->d, a->m, &f0, &f1v) == cf && near(f0, e0) && near(f1v, e1));
  CHECK(hud::stats.fits_made == s2.fits_made && hud::stats.fitted == s2.fitted + 1);
  CHECK(hud::stats.runs == s2.runs + 1);
  // Another c4 (a new fit) probes every component again (4), not only those that moved before.
  const float c4b[4] = {0.25f, 0.5f, 0.0f, 0.1f};
  uniform(g, 4, c4b[0], c4b[1], c4b[2], c4b[3]);
  CHECK(pica::vsh_config(g, &vc) == pica::kNumRegs);
  const hud::Stats s3 = hud::stats;
  auto_.classify(g, vc, a->d, a->m, &f0, &f1v);
  exact.classify(g, vc, a->d, a->m, &e0, &e1);
  CHECK(hud::stats.fits_made == s3.fits_made + 1);
  CHECK(hud::stats.runs == s3.runs + (1 + 4 + 3) + 40);  // the fit's, then the exact path's
  CHECK(near(f0, e0) && near(f1v, e1));
  // A small draw (at most 8 vertices by index range) is run per vertex.
  a->m.count = 8, a->m.hi = 7, a->d.count = 8;
  const hud::Stats s4 = hud::stats;
  auto_.classify(g, vc, a->d, a->m);
  CHECK(hud::stats.exact == s4.exact + 1 && hud::stats.fitted == s4.fitted);
  a->m.count = 40, a->m.hi = 39, a->d.count = 40;

  // A program not affine in v0.x: x = v0.x * v0.x. Probes at 0 and 1 give x = v0.x, which the
  // check at the first vertex (0.5: 0.25, not 0.5) refuses: the box is the per-vertex one.
  const uint32_t square[] = {f1(kMov, o(0), v(0), 0, 0), f1(kMul, o(0), v(0), v(0), 1), kEnd};
  pica::Gpu q;
  program(q, square, 3, c4, &vc);
  Mesh* b = static_cast<Mesh*>(calloc(1, sizeof(Mesh)));
  mesh(b, 20);
  for (uint32_t i = 0; i < 20; ++i)
    b->v[i][0] = i == 0 ? 0.5f : -0.9f + 0.1f * float(i), b->v[i][1] = 0, b->v[i][2] = 0, b->v[i][3] = 1;
  hud::Classifier sq;
  const hud::Stats s5 = hud::stats;
  float q0 = 0, q1 = 0;
  const hud::Class cq = sq.classify(q, vc, b->d, b->m, &q0, &q1);
  CHECK(hud::stats.fit_failed == s5.fit_failed + 1 && hud::stats.exact == s5.exact + 1);
  CHECK(hud::stats.fits_made == s5.fits_made);
  // The squares of -0.8 .. 1.0 and 0.5: from 0 to 1, a box the fit would have made -0.8 .. 1.0.
  CHECK(near(q0, 0.0f) && near(q1, 1.0f) && cq == hud::Class::kHigh);
  // A fit that passes on vertices at 0 and 1 only (x * x = x there) is made and kept; a later
  // draw of the same program whose first vertex is 0.5 fails the kept fit's check and is run
  // per vertex. Its last vertex -0.9: the fit would give a box from -0.9, the square 0.81.
  for (uint32_t i = 0; i < 20; ++i) b->v[i][0] = float(i & 1);
  hud::Classifier kept;
  CHECK(kept.classify(q, vc, b->d, b->m, &q0, &q1) == hud::Class::kHigh);
  const hud::Stats s6 = hud::stats;
  CHECK(s6.fits_made == s5.fits_made + 1);
  for (uint32_t i = 0; i < 20; ++i) b->v[i][0] = i == 0 ? 0.5f : 0.1f * float(i % 10) - (i == 19 ? 1.8f : 0.0f);
  // vertex 19: 0.9 - 1.8 = -0.9; squares 0 .. 0.81
  CHECK(kept.classify(q, vc, b->d, b->m, &q0, &q1) == hud::Class::kHigh);
  CHECK(hud::stats.fit_failed == s6.fit_failed + 1 && hud::stats.exact == s6.exact + 1);
  CHECK(near(q0, 0.0f) && near(q1, 0.81f));
  // The failed fit is not kept: the next such draw makes a new one (and fails its check again).
  const hud::Stats s7 = hud::stats;
  kept.classify(q, vc, b->d, b->m);
  CHECK(hud::stats.fit_failed == s7.fit_failed + 1 && hud::stats.fits_made == s7.fits_made);

  // Left unchanged (kNone): a w of 0, and an attribute past its buffer's bytes; on both paths.
  program(g, affine, 3, c4, &vc);
  for (hud::Classifier::Path p : {hud::Classifier::Path::kExact, hud::Classifier::Path::kFit}) {
    hud::Classifier n;
    n.set_path(p);
    const float keep = a->v[5][3];
    a->v[5][3] = 0;
    CHECK(n.classify(g, vc, a->d, a->m) == hud::Class::kNone);
    a->v[5][3] = keep;
    a->m.bytes[0] = 39 * 16 + 12;  // the last vertex's w is outside
    CHECK(n.classify(g, vc, a->d, a->m) == hud::Class::kNone);
    a->m.bytes[0] = 40 * 16;
    CHECK(n.classify(g, vc, a->d, a->m) == hud::Class::kCentre);
  }
  free(a);
  free(b);
}

// --- Through the pipeline. ---

uint8_t vram[pica::kVramBytes];
uint8_t fcram[pipeline::Pipeline::kFcramBytes];
constexpr uint32_t kColour = 0x18020000, kDepth = 0x18100000;

// A float as float24 (1 sign, 7 exponent bits biased 63, 16 mantissa bits; GPU_Internal
// Registers - 3dbrew.html): the viewport's half sizes.
uint32_t f24(float f) {
  uint32_t b;
  memcpy(&b, &f, 4);
  if ((b & 0x7FFFFFFF) == 0) return 0;
  return (b >> 31) << 23 | (((b >> 23) & 0xFF) - 127 + 63) << 16 | ((b >> 7) & 0xFFFF);
}

// g_fragment's draw, with a colour buffer of `w` x `h` (RGBA8 at kColour, D24S8 at kDepth) and
// a viewport over it: two float x4 arrays (position v0, colour v1) at VRAM's 0x10200, 6 * quads
// 16-bit indices at 0x10100; MOV o0, v0; MOV o1, v1; END, c3 as given; the combiner passes the
// colour on; no depth test or write.
void setup(pica::Gpu& g, pipeline::Pipeline& p, uint32_t w, uint32_t h, uint32_t quads,
           const float c3[4]) {
  const uint32_t regs[][2] = {
      {0x117, 0x2}, {0x116, 0x3}, {0x11B, 0}, {0x11E, 1u << 24 | (h - 1) << 12 | w},
      {0x06E, 1u << 24 | (h - 1) << 12 | w}, {0x11D, kColour >> 3}, {0x11C, kDepth >> 3},
      {0x112, 0xF}, {0x113, 0xF}, {0x114, 0x2}, {0x115, 0x2},
      {0x25E, 0x306}, {0x229, 0x100}, {0x253, 0x100}, {0x227, 0x80000100}, {0x228, 6 * quads},
      {0x200, 0x18010000 >> 3}, {0x201, 0xFF}, {0x202, 0x10000000}, {0x242, 1}, {0x2B9, 0xA0000001},
      {0x203, 0x200}, {0x204, 0x10}, {0x205, 0x20200000}, {0x2BB, 0x10},
      {0x041, f24(float(w) / 2)}, {0x043, f24(float(h) / 2)}, {0x04C, 0}, {0x06D, 1},
      {0x107, 0x0F00}, {0x100, 0x00E40100}, {0x101, 0x01010000}};
  g.set_renderer(&p);
  for (const auto& r : regs) put(g, r[0], r[1]);
  const uint32_t code[] = {f1(kMov, o(0), v(0), 0, 0), f1(kMov, o(1), v(1), 0, 0), kEnd};
  const uint32_t d = desc(kAll);
  load(g, code, 3, &d, 1);
  uniform(g, 3, c3[0], c3[1], c3[2], c3[3]);
  config(g, 0, 0, 2, kMap);
}

// `quads` quads in clip x [x0[i], x1[i]], y [-0.5, 0.5], w 1, red, into the memory.
void quads(uint32_t n, const float* x0, const float* x1) {
  uint16_t index[6 * 8];
  float vertex[4 * 8][8];
  for (uint32_t i = 0; i < n; ++i) {
    const uint16_t b = uint16_t(4 * i);
    const uint16_t q[6] = {b, uint16_t(b + 1), uint16_t(b + 2), b, uint16_t(b + 2), uint16_t(b + 3)};
    memcpy(index + 6 * i, q, sizeof q);
    const float xs[4] = {x0[i], x1[i], x1[i], x0[i]}, ys[4] = {-0.5f, -0.5f, 0.5f, 0.5f};
    for (uint32_t k = 0; k < 4; ++k) {
      const float vx[8] = {xs[k], ys[k], -0.5f, 1, 1, 0, 0, 1};
      memcpy(vertex[4 * i + k], vx, sizeof vx);
    }
  }
  memcpy(vram + (0x18010100 - pica::kVramPhysical), index, 12 * n);
  memcpy(vram + (0x18010200 - pica::kVramPhysical), vertex, 128 * n);
}

// The red pixels of row `row` of the bound w-wide colour buffer: the first and one past the
// last (both 0 when none); the buffer cleared after.
void span(uint32_t w, uint32_t row, uint32_t* first, uint32_t* end) {
  uint8_t px[480 * 4];
  glReadPixels(0, GLint(row), GLsizei(w), 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
  *first = *end = 0;
  for (uint32_t i = 0; i < w; ++i)
    if (px[4 * i] > 128) {
      if (*end == 0) *first = i;
      *end = i + 1;
    }
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT);
}

// The pixels a span of clip x [x0, x1] covers in a w-wide viewport: centres inside.
void covered(float x0, float x1, uint32_t w, uint32_t* first, uint32_t* end) {
  const float a = (x0 + 1) * 0.5f * float(w), b = (x1 + 1) * 0.5f * float(w);
  *first = uint32_t(ceilf(a - 0.5f));
  *end = uint32_t(ceilf(b - 0.5f));
}

struct Case {
  const char* name;
  float x0, x1;   // the quad
  float a, b;     // x' = a x + b w with the lever
};

}  // namespace

int main() {
  cpu();
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  // A Pipeline of its own for each lever value and buffer: the levers are set before a
  // pipeline's first draw (pipeline.h), and a buffer is not laid over another way.
  const float ortho[4] = {0, 0, 0, 1}, perspective[4] = {0, 0, -1, 0};
  // Wholly above the middle, wholly below, across, the whole screen (to 0.97: still full).
  const Case cases[] = {{"upper", 0.31f, 0.71f, 0.8f, 0.2f},
                        {"lower", -0.71f, -0.31f, 0.8f, -0.2f},
                        {"across", -0.41f, 0.53f, 0.8f, 0.0f},
                        {"full", -0.97f, 1.0f, 1.0f, 0.0f}};
  for (uint32_t w : {240u, 480u}) {
    for (uint32_t lever : {0u, pipeline::kLeverHud}) {
      pipeline::levers = lever;
      targets::Targets tg(vram);
      pipeline::Pipeline p(tg, vram, fcram);
      for (const Case& c : cases) {
        pica::Gpu g;
        setup(g, p, w, 400, 1, ortho);
        quads(1, &c.x0, &c.x1);
        put(g, 0x25F, 1);
        put(g, 0x22F, 1);
        CHECK(g.status().stop == pica::Stop::kNone);
        uint32_t got0, got1, want0, want1;
        span(w, 200, &got0, &got1);
        const float a = lever ? c.a : 1.0f, b = lever ? c.b : 0.0f;
        covered(a * c.x0 + b, a * c.x1 + b, w, &want0, &want1);
        if (got0 != want0 || got1 != want1)
          printf("%ux400 lever %u %s: pixels %u..%u, want %u..%u\n", w, lever, c.name, got0, got1,
                 want0, want1);
        CHECK(got0 == want0 && got1 == want1);
      }
    }
  }
  // The expectation by hand at 240 (window x = (x + 1) * 120, a pixel drawn when its centre is
  // inside): the upper quad 0.31 .. 0.71 is 157.2 .. 205.2, pixels 157-204, without the lever,
  // and 0.448 .. 0.768, 173.76 .. 212.16, pixels 174-211, with it; the lower one with it
  // -0.768 .. -0.448, 27.84 .. 66.24, pixels 28-65.
  {
    uint32_t a0, a1;
    covered(0.31f, 0.71f, 240, &a0, &a1);
    CHECK(a0 == 157 && a1 == 205);
    covered(0.8f * 0.31f + 0.2f, 0.8f * 0.71f + 0.2f, 240, &a0, &a1);
    CHECK(a0 == 174 && a1 == 212);
    covered(0.8f * -0.71f - 0.2f, 0.8f * -0.31f - 0.2f, 240, &a0, &a1);
    CHECK(a0 == 28 && a1 == 66);
  }

  // Three quads in the upper half in one draw of 12 vertices: the fitted box, squashed the same.
  {
    pipeline::levers = pipeline::kLeverHud;
    targets::Targets tg(vram);
    pipeline::Pipeline p(tg, vram, fcram);
    const float x0[3] = {0.31f, 0.4f, 0.2f}, x1[3] = {0.5f, 0.71f, 0.3f};
    const hud::Stats s = hud::stats;
    pica::Gpu g;
    setup(g, p, 240, 400, 3, ortho);
    quads(3, x0, x1);
    put(g, 0x25F, 1);
    put(g, 0x22F, 1);
    CHECK(g.status().stop == pica::Stop::kNone);
    CHECK(hud::stats.fitted == s.fitted + 1 && hud::stats.draws == s.draws + 1);
    uint32_t got0, got1, want0, want1;
    span(240, 200, &got0, &got1);
    covered(0.8f * 0.2f + 0.2f, 0.8f * 0.71f + 0.2f, 240, &want0, &want1);
    CHECK(got0 == want0 && got1 == want1);
  }

  // The same with the arrays kept (pipeline.h keep_arrays()): the second draw copies nothing, is
  // classified from memory all the same, and after a write, into the lower half, as what it is now.
  // The index list names the last three of six quads: the classifier reads from vertex 12 on.
  {
    pipeline::levers = pipeline::kLeverHud;
    targets::Targets tg(vram);
    pipeline::Pipeline p(tg, vram, fcram);
    p.keep_arrays();
    // Of each six the last three are drawn, the first three lie in the other half.
    const float x0[6] = {-0.5f, -0.71f, -0.3f, 0.31f, 0.4f, 0.2f};
    const float x1[6] = {-0.31f, -0.4f, -0.2f, 0.5f, 0.71f, 0.3f};
    const float y0[6] = {0.31f, 0.4f, 0.2f, -0.5f, -0.71f, -0.3f};
    const float y1[6] = {0.5f, 0.71f, 0.3f, -0.31f, -0.4f, -0.2f};
    pica::Gpu g;
    setup(g, p, 240, 400, 3, ortho);
    put(g, 0x227, 0x80000100 + 36);
    quads(6, x0, x1);
    uint32_t got[3][2], want0, want1;
    for (int k = 0; k < 3; ++k) {
      if (k == 2) {
        quads(6, y0, y1);
        p.written(0x18010100, 72);
        p.written(0x18010200, 768);
      }
      const hud::Stats s = hud::stats;
      put(g, 0x25F, 1);
      put(g, 0x22F, 1);
      CHECK(g.status().stop == pica::Stop::kNone && hud::stats.fitted == s.fitted + 1);
      span(240, 200, &got[k][0], &got[k][1]);
      CHECK(p.arrays_kept() == (k == 0 ? 0u : 1u));
    }
    covered(0.8f * 0.2f + 0.2f, 0.8f * 0.71f + 0.2f, 240, &want0, &want1);
    CHECK(got[0][0] == want0 && got[0][1] == want1 && got[1][0] == want0 && got[1][1] == want1);
    covered(0.8f * -0.71f - 0.2f, 0.8f * -0.2f - 0.2f, 240, &want0, &want1);
    CHECK(got[2][0] == want0 && got[2][1] == want1);
  }

  // Untouched with the lever: a perspective draw (c3 (0, 0, -1, 0)) into the top, and an
  // orthographic one into a 240x320 bottom buffer; the classification does not even run.
  for (int k = 0; k < 2; ++k) {
    pipeline::levers = pipeline::kLeverHud;
    targets::Targets tg(vram);
    pipeline::Pipeline p(tg, vram, fcram);
    const Case& c = cases[0];
    const hud::Stats s = hud::stats;
    pica::Gpu g;
    setup(g, p, 240, k == 0 ? 400 : 320, 1, k == 0 ? perspective : ortho);
    quads(1, &c.x0, &c.x1);
    put(g, 0x25F, 1);
    put(g, 0x22F, 1);
    CHECK(g.status().stop == pica::Stop::kNone);
    CHECK(hud::stats.draws == s.draws);
    uint32_t got0, got1, want0, want1;
    span(240, 150, &got0, &got1);
    covered(c.x0, c.x1, 240, &want0, &want1);
    CHECK(got0 == want0 && got1 == want1);
  }
  pipeline::levers = 0;
  CHECK(glGetError() == GL_NO_ERROR);
  return pass("hud");
}
