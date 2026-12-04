// Falsify round 197: the edges of the top's 2D classification (runtime/pica/replay/hud.h) and
// of its pipeline hook (pipeline.h kLeverHud) that tests/pica/g_hud.cpp leaves open, on draws
// and programs written here. The CPU part: every attribute type read as GL is fed (signed byte,
// unsigned byte, signed short, float; sizes 1-3 with GL's (0, 0, 0, 1) fill), unaligned vertex
// and index bytes at an index range not starting at 0, a position in an output register other
// than its output's number (an OUTMAP_MASK with a gap), a fit whose position moves with two
// attributes (each term read from its own attribute), a vertex whose x is NaN or inf (left
// unchanged), a non-affine fit only the middle check refuses, the per-vertex path by index range and
// one run per distinct vertex (C6). Then through the pipeline: one Pipeline drawing an upper
// quad into the top, then the same program into a bottom buffer and a perspective draw into the
// top: neither keeps the first draw's squash.
#include <GLES3/gl32.h>
#include <math.h>
#include <stdlib.h>

#include <initializer_list>

#include "egl.h"
#include "hud.h"
#include "pipeline.h"
#include "vsh_test.h"

using namespace vt;

namespace {

bool near(float a, float b) { return fabsf(a - b) <= 1e-5f; }

// Program `code` with descriptors kAll, kX; c3 (0, 0, 0, 1), c4 as given; `n` outputs through
// OUTMAP_MASK `mask` with map kMap (output 0 the position).
void program(pica::Gpu& g, const uint32_t* code, uint32_t words, const float c4[4], uint32_t n,
             uint32_t mask, pica::VshConfig* v) {
  const uint32_t d[2] = {desc(kAll), desc(kX)};
  load(g, code, words, d, 2);
  uniform(g, 3, 0, 0, 0, 1);
  uniform(g, 4, c4[0], c4[1], c4[2], c4[3]);
  put(g, 0x2BA, 0x7FFF0000);
  put(g, 0x2B0, 0x7FFF0000);
  put(g, 0x04F, n);
  put(g, 0x2BD, mask);
  for (uint32_t k = 0; k < n; ++k) put(g, 0x050 + k, kMap[k]);
  CHECK(pica::vsh_config(g, v) == pica::kNumRegs);
}

// The class and box of a draw on the exact path and on the fit path (a fresh Classifier each).
struct Both {
  hud::Class exact, fit;
  float e0, e1, f0, f1;
};
Both both(const pica::Gpu& g, const pica::VshConfig& v, const pica::Draw& d, const hud::Vertices& m) {
  Both b = {hud::Class::kNone, hud::Class::kNone, 0, 0, 0, 0};
  hud::Classifier e, f;
  e.set_path(hud::Classifier::Path::kExact);
  f.set_path(hud::Classifier::Path::kFit);
  b.exact = e.classify(g, v, d, m, &b.e0, &b.e1);
  b.fit = f.classify(g, v, d, m, &b.f0, &b.f1);
  return b;
}

void cpu() {
  // x = c4 . v0, w = v0.w: c4 = (0.01, 0, 0, 0) makes x a hundredth of v0.x.
  const uint32_t affine[] = {f1(kMov, o(0), v(0), 0, 0), f1(kDp4, o(0), c(4), v(0), 1), kEnd};
  const float hundredth[4] = {0.01f, 0, 0, 0};
  pica::Gpu g;
  pica::VshConfig vc;
  program(g, affine, 3, hundredth, 1, 1, &vc);

  // Every attribute type, size 2 (w filled with 1), at an odd offset in a stride of 7, the
  // vertices from index 100 on and the indices themselves at an odd address. Vertex i's v0.x is
  // -100 + 20 i for the signed types (unsigned byte: 20 + 20 i), so x from -1.0 to -0.4 (0.2 to
  // 0.8): wholly in the lower (upper) half. Read unsigned, -100 as a byte is 156 (x 1.56); a
  // signed short as unsigned 65436.
  for (uint8_t type = 0; type < 4; ++type) {
    uint8_t bytes[1 + 4 * 7 + 8] = {};
    uint8_t index_bytes[1 + 2 * 6];
    const uint16_t index[6] = {100, 101, 102, 100, 102, 103};
    memcpy(index_bytes + 1, index, sizeof index);
    const uint32_t size_of[4] = {1, 1, 2, 4};
    for (uint32_t i = 0; i < 4; ++i) {
      uint8_t* q = bytes + 1 + 7 * i;
      const int value = type == 1 ? 20 + 20 * int(i) : -100 + 20 * int(i);
      const int y = 3;
      if (type == 0 || type == 1) {
        q[0] = uint8_t(value), q[1] = uint8_t(y);
      } else if (type == 2) {
        const int16_t h[2] = {int16_t(value), int16_t(y)};
        memcpy(q, h, 4);
      } else {
        const float f[2] = {float(value), float(y)};
        memcpy(q, f, 8);
      }
    }
    pica::Draw d = {};
    d.count = 6, d.attributes = 1;
    d.attr[0] = {false, 0, type, 2, 0, 1, {0, 0, 0, 0}};
    d.buffer[0] = {true, 0x18010000, 7};
    hud::Vertices m = {index_bytes + 1, 6, 100, 103, {}, {}};
    m.array[0] = bytes;
    m.bytes[0] = 1 + 3 * 7 + 2 * size_of[type];  // exactly to the last vertex's last byte
    const Both b = both(g, vc, d, m);
    const float lo = type == 1 ? 0.2f : -1.0f, hi = type == 1 ? 0.8f : -0.4f;
    const hud::Class want = type == 1 ? hud::Class::kHigh : hud::Class::kLow;
    if (b.exact != want || b.fit != want || !near(b.e0, lo) || !near(b.e1, hi) || !near(b.f0, lo) ||
        !near(b.f1, hi))
      printf("type %u: exact %d %g..%g, fit %d %g..%g, want %d %g..%g\n", type, int(b.exact), b.e0,
             b.e1, int(b.fit), b.f0, b.f1, int(want), lo, hi);
    CHECK(b.exact == want && b.fit == want);
    CHECK(near(b.e0, lo) && near(b.e1, hi) && near(b.f0, lo) && near(b.f1, hi));
    // One byte fewer: the last vertex's y is outside its buffer, the draw left unchanged.
    m.bytes[0] -= 1;
    const Both s = both(g, vc, d, m);
    CHECK(s.exact == hud::Class::kNone && s.fit == hud::Class::kNone);
  }

  // Sizes 1 and 3 of a float v0: the components past the size as GL fills them, w = 1.
  for (uint8_t size : {uint8_t(1), uint8_t(3)}) {
    float vertex[4][3] = {{40, 1, 1}, {60, 1, 1}, {70, 1, 1}, {90, 1, 1}};
    const uint16_t index[6] = {0, 1, 2, 0, 2, 3};
    pica::Draw d = {};
    d.count = 6, d.attributes = 1;
    d.attr[0] = {false, 0, 3, size, 0, 0, {0, 0, 0, 0}};
    d.buffer[0] = {true, 0x18010000, 12};
    hud::Vertices m = {reinterpret_cast<const uint8_t*>(index), 6, 0, 3, {}, {}};
    m.array[0] = reinterpret_cast<const uint8_t*>(vertex);
    m.bytes[0] = sizeof vertex;
    const Both b = both(g, vc, d, m);
    CHECK(b.exact == hud::Class::kHigh && b.fit == hud::Class::kHigh);
    CHECK(near(b.e0, 0.4f) && near(b.e1, 0.9f) && near(b.f0, 0.4f) && near(b.f1, 0.9f));
  }

  // The position in o1 of a program with OUTMAP_MASK 0b10 (output 0 is o1): MOV o1, v0, so x / w
  // is v0.x in 0.2 .. 0.6, the upper half. o0 is a decoy the box must not be taken from: MOV o0,
  // v0; DP4 o0.x, c4, v0 with c4 (-1, 0, 0, 0) gives -v0.x, the lower half.
  {
    const uint32_t code[] = {f1(kMov, o(1), v(0), 0, 0), f1(kMov, o(0), v(0), 0, 0),
                             f1(kDp4, o(0), c(4), v(0), 1), kEnd};
    pica::Gpu q;
    pica::VshConfig qc;
    const float big[4] = {-1, 0, 0, 0};  // o0.x = -v0.x: the decoy's box is the other half
    program(q, code, 4, big, 1, 2, &qc);
    CHECK(qc.out_reg[0] == 1);
    float vertex[4][4] = {{0.2f, 0, 0, 1}, {0.6f, 0, 0, 1}, {0.6f, 0, 0, 1}, {0.2f, 0, 0, 1}};
    const uint16_t index[6] = {0, 1, 2, 0, 2, 3};
    pica::Draw d = {};
    d.count = 6, d.attributes = 1;
    d.attr[0] = {false, 0, 3, 4, 0, 0, {0, 0, 0, 0}};
    d.buffer[0] = {true, 0x18010000, 16};
    hud::Vertices m = {reinterpret_cast<const uint8_t*>(index), 6, 0, 3, {}, {}};
    m.array[0] = reinterpret_cast<const uint8_t*>(vertex);
    m.bytes[0] = sizeof vertex;
    const Both b = both(q, qc, d, m);
    CHECK(b.exact == hud::Class::kHigh && b.fit == hud::Class::kHigh);
    CHECK(near(b.e0, 0.2f) && near(b.e1, 0.6f) && near(b.f0, 0.2f) && near(b.f1, 0.6f));
  }

  // A position moved by two attributes: ADD o0, v0, v1 with v1 of size 1 (x; w filled 1), so
  // x = v0.x + v1.x and w = v0.w + 1 = 2. 12 vertices (the fit path): v0.x 0.4 .. 0.62, v1.x 0
  // but -1.6 at vertex 5 (not a checked one: 0, 6, 11), so the box reaches (0.5 - 1.6) / 2 = -0.55
  // there: across the middle. Each term of the fit reads its own attribute's value.
  {
    const uint32_t code[] = {f1(kAdd, o(0), v(0), v(1), 0), kEnd};
    pica::Gpu q;
    pica::VshConfig qc;
    const float none[4] = {0, 0, 0, 0};
    program(q, code, 2, none, 1, 1, &qc);
    float v0[12][4], v1[12];
    uint16_t index[12];
    for (uint32_t i = 0; i < 12; ++i) {
      v0[i][0] = 0.4f + 0.02f * float(i), v0[i][1] = 0, v0[i][2] = 0, v0[i][3] = 1;
      v1[i] = i == 5 ? -1.6f : 0.0f;
      index[i] = uint16_t(i);
    }
    pica::Draw d = {};
    d.count = 12, d.attributes = 2;
    d.attr[0] = {false, 0, 3, 4, 0, 0, {0, 0, 0, 0}};
    d.attr[1] = {false, 1, 3, 1, 1, 0, {0, 0, 0, 0}};
    d.buffer[0] = {true, 0x18010000, 16};
    d.buffer[1] = {true, 0x18011000, 4};
    hud::Vertices m = {reinterpret_cast<const uint8_t*>(index), 12, 0, 11, {}, {}};
    m.array[0] = reinterpret_cast<const uint8_t*>(v0), m.bytes[0] = sizeof v0;
    m.array[1] = reinterpret_cast<const uint8_t*>(v1), m.bytes[1] = sizeof v1;
    const hud::Stats s = hud::stats;
    const Both b = both(q, qc, d, m);
    CHECK(hud::stats.fits_made == s.fits_made + 1 && hud::stats.fit_failed == s.fit_failed);
    if (!near(b.f0, b.e0) || !near(b.f1, b.e1))
      printf("two attributes: fit %g..%g, exact %g..%g\n", b.f0, b.f1, b.e0, b.e1);
    CHECK(b.exact == hud::Class::kCentre && b.fit == hud::Class::kCentre);
    CHECK(near(b.e0, -0.55f) && near(b.e1, 0.31f) && near(b.f0, b.e0) && near(b.f1, b.e1));
  }

  // A vertex whose x comes out NaN or +inf (its input so): the draw is left unchanged on both
  // paths, also where that vertex is none of the fit's checked ones (0, 6, 11).
  for (float bad : {NAN, INFINITY}) {
    float vertex[12][4];
    uint16_t index[12];
    for (uint32_t i = 0; i < 12; ++i) {
      vertex[i][0] = i == 5 ? bad : 20.0f + float(i), vertex[i][1] = 0, vertex[i][2] = 0;
      vertex[i][3] = 1, index[i] = uint16_t(i);
    }
    pica::Draw d = {};
    d.count = 12, d.attributes = 1;
    d.attr[0] = {false, 0, 3, 4, 0, 0, {0, 0, 0, 0}};
    d.buffer[0] = {true, 0x18010000, 16};
    hud::Vertices m = {reinterpret_cast<const uint8_t*>(index), 12, 0, 11, {}, {}};
    m.array[0] = reinterpret_cast<const uint8_t*>(vertex);
    m.bytes[0] = sizeof vertex;
    const Both b = both(g, vc, d, m);
    CHECK(b.exact == hud::Class::kNone && b.fit == hud::Class::kNone);
  }

  // A fit that only its middle check refuses: x = v0.x * v0.x, 12 vertices, v0.x 1 at index 0, 0
  // at index 11 (both where x * x = x), 0.5 at the middle index 6 (0.25, not the fit's 0.5) and
  // -0.9 at vertex 3. The fit would give a box from -0.9 (across); the per-vertex box is 0 .. 1.
  {
    const uint32_t square[] = {f1(kMov, o(0), v(0), 0, 0), f1(kMul, o(0), v(0), v(0), 1), kEnd};
    pica::Gpu q;
    pica::VshConfig qc;
    const float none[4] = {0, 0, 0, 0};
    program(q, square, 3, none, 1, 1, &qc);
    float vertex[12][4];
    uint16_t index[12];
    for (uint32_t i = 0; i < 12; ++i) {
      vertex[i][0] = i == 0 ? 1.0f : i == 6 ? 0.5f : i == 3 ? -0.9f : i == 11 ? 0.0f : 0.1f;
      vertex[i][1] = 0, vertex[i][2] = 0, vertex[i][3] = 1, index[i] = uint16_t(i);
    }
    pica::Draw d = {};
    d.count = 12, d.attributes = 1;
    d.attr[0] = {false, 0, 3, 4, 0, 0, {0, 0, 0, 0}};
    d.buffer[0] = {true, 0x18010000, 16};
    hud::Vertices m = {reinterpret_cast<const uint8_t*>(index), 12, 0, 11, {}, {}};
    m.array[0] = reinterpret_cast<const uint8_t*>(vertex);
    m.bytes[0] = sizeof vertex;
    const hud::Stats s = hud::stats;
    const Both b = both(q, qc, d, m);
    CHECK(hud::stats.fit_failed == s.fit_failed + 1 && hud::stats.fits_made == s.fits_made);
    CHECK(b.exact == hud::Class::kHigh && b.fit == hud::Class::kHigh);
    CHECK(near(b.f0, 0.0f) && near(b.f1, 1.0f) && near(b.e0, 0.0f) && near(b.e1, 1.0f));
  }

  // C6: by index range, not by index count: 30 indices over 4 vertices are run per vertex, one
  // run per distinct vertex; 4 indices over a range of 9 (0, 3, 5, 8) take the fit.
  {
    float vertex[9][4];
    for (uint32_t i = 0; i < 9; ++i)
      vertex[i][0] = 30.0f + float(i), vertex[i][1] = 0, vertex[i][2] = 0, vertex[i][3] = 1;
    uint16_t index[30];
    for (uint32_t i = 0; i < 30; ++i) index[i] = uint16_t(i % 4);
    pica::Draw d = {};
    d.count = 30, d.attributes = 1;
    d.attr[0] = {false, 0, 3, 4, 0, 0, {0, 0, 0, 0}};
    d.buffer[0] = {true, 0x18010000, 16};
    hud::Vertices m = {reinterpret_cast<const uint8_t*>(index), 30, 0, 3, {}, {}};
    m.array[0] = reinterpret_cast<const uint8_t*>(vertex);
    m.bytes[0] = 4 * 16;
    hud::Classifier a;
    hud::Stats s = hud::stats;
    CHECK(a.classify(g, vc, d, m) == hud::Class::kHigh);
    CHECK(hud::stats.exact == s.exact + 1 && hud::stats.runs == s.runs + 4);
    const uint16_t sparse[4] = {0, 3, 5, 8};
    hud::Vertices n = {reinterpret_cast<const uint8_t*>(sparse), 4, 0, 8, {}, {}};
    n.array[0] = reinterpret_cast<const uint8_t*>(vertex);
    n.bytes[0] = sizeof vertex;
    d.count = 4;
    s = hud::stats;
    CHECK(a.classify(g, vc, d, n) == hud::Class::kHigh);
    CHECK(hud::stats.fitted == s.fitted + 1 && hud::stats.exact == s.exact);
  }
}

// C5 for an affine position whose layout's learned components came from a draw where one of
// them had a zero coefficient: x = c4 . v0. The first fit (c4 = (0.5, 0, 0, 0)) learns v0.x and
// v0.w; the second draw (c4 = (0.5, 0.5, 0, 0), a new key) probes only those, and v0.y is 0 at
// the three checked vertices (indices 0, 20, 39) but -1 elsewhere. The per-vertex box reaches
// (0.5 * 0.2 - 0.5) = -0.4: across the middle; a fit that probed only the components learned
// from the first draw missed v0.y (f715b46: kHigh 0.1 .. 0.295). Every fit probes them all.
void masked_fit() {
  const uint32_t affine[] = {f1(kMov, o(0), v(0), 0, 0), f1(kDp4, o(0), c(4), v(0), 1), kEnd};
  const float first[4] = {0.5f, 0, 0, 0};
  pica::Gpu g;
  pica::VshConfig vc;
  program(g, affine, 3, first, 1, 1, &vc);
  static float vertex[40][4];
  uint16_t index[40];
  for (uint32_t i = 0; i < 40; ++i) {
    vertex[i][0] = 0.2f + 0.01f * float(i);
    vertex[i][1] = (i == 0 || i == 20 || i == 39) ? 0.0f : -1.0f;
    vertex[i][2] = 0, vertex[i][3] = 1;
    index[i] = uint16_t(i);
  }
  pica::Draw d = {};
  d.count = 40, d.attributes = 1;
  d.attr[0] = {false, 0, 3, 4, 0, 0, {0, 0, 0, 0}};
  d.buffer[0] = {true, 0x18010000, 16};
  hud::Vertices m = {reinterpret_cast<const uint8_t*>(index), 40, 0, 39, {}, {}};
  m.array[0] = reinterpret_cast<const uint8_t*>(vertex);
  m.bytes[0] = sizeof vertex;
  hud::Classifier a;
  a.set_path(hud::Classifier::Path::kFit);
  CHECK(a.classify(g, vc, d, m) == hud::Class::kHigh);  // x 0.1 .. 0.295: learns v0.x, v0.w
  uniform(g, 4, 0.5f, 0.5f, 0, 0);
  CHECK(pica::vsh_config(g, &vc) == pica::kNumRegs);
  hud::Classifier e;
  e.set_path(hud::Classifier::Path::kExact);
  float e0 = 0, e1 = 0, f0 = 0, f1v = 0;
  const hud::Class ce = e.classify(g, vc, d, m, &e0, &e1);
  const hud::Class cf = a.classify(g, vc, d, m, &f0, &f1v);
  if (ce != cf || !near(e0, f0) || !near(e1, f1v))
    printf("masked fit: %d %g..%g, per vertex %d %g..%g\n", int(cf), f0, f1v, int(ce), e0, e1);
  CHECK(ce == hud::Class::kCentre && cf == ce && near(f0, e0) && near(f1v, e1));
}

// --- Through the pipeline. ---

uint8_t vram[pica::kVramBytes];
uint8_t fcram[pipeline::Pipeline::kFcramBytes];

uint32_t f24(float f) {
  uint32_t b;
  memcpy(&b, &f, 4);
  if ((b & 0x7FFFFFFF) == 0) return 0;
  return (b >> 31) << 23 | (((b >> 23) & 0xFF) - 127 + 63) << 16 | ((b >> 7) & 0xFFFF);
}

// g_hud.cpp's draw (one quad, float x4 position v0 and colour v1, MOV o0, v0; MOV o1, v1), with
// the colour buffer at `colour` and the depth buffer at `depth`.
void setup(pica::Gpu& g, pipeline::Pipeline& p, uint32_t w, uint32_t h, const float c3[4],
           uint32_t colour, uint32_t depth) {
  const uint32_t regs[][2] = {
      {0x117, 0x2}, {0x116, 0x3}, {0x11B, 0}, {0x11E, 1u << 24 | (h - 1) << 12 | w},
      {0x06E, 1u << 24 | (h - 1) << 12 | w}, {0x11D, colour >> 3}, {0x11C, depth >> 3},
      {0x112, 0xF}, {0x113, 0xF}, {0x114, 0x2}, {0x115, 0x2},
      {0x25E, 0x306}, {0x229, 0x100}, {0x253, 0x100}, {0x227, 0x80000100}, {0x228, 6},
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

void quad(float x0, float x1) {
  const uint16_t index[6] = {0, 1, 2, 0, 2, 3};
  float vertex[4][8];
  const float xs[4] = {x0, x1, x1, x0}, ys[4] = {-0.5f, -0.5f, 0.5f, 0.5f};
  for (uint32_t k = 0; k < 4; ++k) {
    const float vx[8] = {xs[k], ys[k], -0.5f, 1, 1, 0, 0, 1};
    memcpy(vertex[k], vx, sizeof vx);
  }
  memcpy(vram + (0x18010100 - pica::kVramPhysical), index, sizeof index);
  memcpy(vram + (0x18010200 - pica::kVramPhysical), vertex, sizeof vertex);
}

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

void covered(float x0, float x1, uint32_t w, uint32_t* first, uint32_t* end) {
  const float a = (x0 + 1) * 0.5f * float(w), b = (x1 + 1) * 0.5f * float(w);
  *first = uint32_t(ceilf(a - 0.5f));
  *end = uint32_t(ceilf(b - 0.5f));
}

// One draw of the quad [x0, x1]; its red span on row `row` against [a x0 + b, a x1 + b].
void draw_and_check(pipeline::Pipeline& p, uint32_t w, uint32_t h, const float c3[4],
                    uint32_t colour, uint32_t depth, float x0, float x1, float a, float b,
                    const char* name) {
  pica::Gpu g;
  setup(g, p, w, h, c3, colour, depth);
  quad(x0, x1);
  put(g, 0x25F, 1);
  put(g, 0x22F, 1);
  if (g.status().stop != pica::Stop::kNone) {
    char line[200];
    printf("%s: %s\n", name, pica::format_stop(g.status(), line, sizeof line));
  }
  CHECK(g.status().stop == pica::Stop::kNone);
  uint32_t got0, got1, want0, want1;
  span(w, 150, &got0, &got1);
  put(g, 0x111, 1);  // FRAMEBUFFER_FLUSH: the next draw may use another buffer
  CHECK(g.status().stop == pica::Stop::kNone);
  covered(a * x0 + b, a * x1 + b, w, &want0, &want1);
  if (got0 != want0 || got1 != want1)
    printf("%s: pixels %u..%u, want %u..%u\n", name, got0, got1, want0, want1);
  CHECK(got0 == want0 && got1 == want1);
}

}  // namespace

int main() {
  cpu();
  masked_fit();
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  // One Pipeline, the lever on: the upper quad into the top (squashed: 0.8 x + 0.2), then the
  // same vertex program into a 240x320 bottom buffer and, with c3 (0, 0, -1, 0), into the top
  // again: both where they always were, not with the squash the program was last sent.
  const float ortho[4] = {0, 0, 0, 1}, perspective[4] = {0, 0, -1, 0};
  pipeline::levers = pipeline::kLeverHud;
  {
    targets::Targets tg(vram);
    pipeline::Pipeline p(tg, vram, fcram);
    draw_and_check(p, 240, 400, ortho, 0x18020000, 0x18100000, 0.31f, 0.71f, 0.8f, 0.2f, "top 2D");
    draw_and_check(p, 240, 320, ortho, 0x18200000, 0x18300000, 0.31f, 0.71f, 1.0f, 0.0f,
                   "bottom after top 2D");
    draw_and_check(p, 240, 400, ortho, 0x18020000, 0x18100000, -0.71f, -0.31f, 0.8f, -0.2f,
                   "top 2D lower");
    draw_and_check(p, 240, 400, perspective, 0x18020000, 0x18100000, -0.71f, -0.31f, 1.0f, 0.0f,
                   "perspective after top 2D");
  }
  pipeline::levers = 0;
  CHECK(glGetError() == GL_NO_ERROR);
  return pass("hud_edges");
}
