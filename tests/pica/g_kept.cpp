// The kept arrays (runtime/pica/replay/kept.h, pipeline.h keep_arrays()): a draw whose indices and
// vertex arrays the streams still hold is drawn from there, and nothing else about it changes.
//
// The table alone (no GL): what names an entry, which writes spoil it - by pages of 4 KiB, from the
// first vertex fetched to the last -, a store given up, and that the entry no draw asked for the
// longest makes room, not the one copied the longest ago.
//
// The pipeline: each scene runs with keep_arrays() and without, and every picture and byte of memory
// must be equal; the draws that copied nothing are counted at every picture, so that an equal
// picture is not two runs of the copying path:
// - the same arrays again: in one list of calls, after a frame's end, after another vertex array
//   object was bound (the app's present);
// - the indices, the first array or the second written: copied again, and the new picture;
// - another page written: kept;
// - a vertex on the second or the third page of an array written: copied again;
// - the vertex stream, or the index stream alone, given a new store by draws of 2 MiB: copied again;
// - the arrays in a colour buffer's memory: the buffer flushed and not yet written back (the fetch
//   has it written back first), and written back by another reader before;
// - the arrays in a flushed depth buffer, the index list in a flushed colour buffer, and the arrays
//   where a TextureCopy in GL goes, which tells no write: nobody but Targets::owes() knows;
// - kLeverNoKeep: nothing is kept.
// Last, two pipelines in one context: the second's first draw leaves the first's arrays alone.
#include <GLES3/gl32.h>
#include <stdlib.h>
#include <string.h>

#include "egl.h"
#include "kept.h"
#include "persist.h"
#include "pipeline.h"
#include "targets.h"
#include "vsh_test.h"

using namespace vt;

namespace {

uint8_t vram[pica::kVramBytes];
uint8_t fcram[pipeline::Pipeline::kFcramBytes];
uint8_t* mem(uint32_t pa) { return vram + (pa - pica::kVramPhysical); }

// --- the table ---------------------------------------------------------------------------------

// A draw of `count` indices at `index`, array 0 at `a` with stride 16 and array 2 at `b` with 8.
pica::Draw mesh(uint32_t index, uint32_t count, uint32_t a, uint32_t b) {
  pica::Draw d;
  memset(&d, 0, sizeof d);
  d.index_addr = index, d.count = count;
  d.buffer[0] = {true, a, 16};
  d.buffer[2] = {true, b, 8};
  return d;
}

void table() {
  // Vertices 512 to 515: array 0's lie on its third page, array 2's on its second.
  const uint32_t index = 0x20010800, a = 0x20020000, b = 0x20030000, lo = 512, hi = 515;
  const pica::Draw d = mesh(index, 6, a, b);
  const uint32_t at[12] = {100, 0, 200};
  kept::Cache k;
  CHECK(k.find(d) == nullptr);
  k.written(index, 12);  // before any entry
  k.put(d, lo, hi, 40, at);
  const kept::Arrays* e = k.find(d);
  CHECK(e != nullptr && k.good(*e) && e->lo == lo && e->hi == hi && e->index_at == 40);
  CHECK(e->vertex_at[0] == 100 && e->vertex_at[2] == 200 && e->used == 5);
  CHECK(e->first(0) == a + 8192 && e->bytes(0) == 64 && e->first(2) == b + 4096 && e->bytes(2) == 32);
  // Anything that names other bytes is another entry.
  pica::Draw o = d;
  o.count = 3;
  CHECK(k.find(o) == nullptr);
  o = d, o.index_addr += 2;
  CHECK(k.find(o) == nullptr);
  o = d, o.buffer[0].addr += 16;
  CHECK(k.find(o) == nullptr);
  o = d, o.buffer[2].stride = 12;
  CHECK(k.find(o) == nullptr);
  o = d, o.buffer[2].used = false;
  CHECK(k.find(o) == nullptr);
  o = d, o.buffer[1] = {true, b, 8};
  CHECK(k.find(o) == nullptr);
  // Nor is one taken for another that falls into its set (one in kSets does).
  uint32_t taken = 0;
  for (uint32_t i = 1; i < 16 * kept::Cache::kSets; ++i) {
    o = d, o.count += i;
    taken += k.find(o) != nullptr;
    o = d, o.index_addr += 2 * i;
    taken += k.find(o) != nullptr;
    o = d, o.buffer[0].addr += 16 * i;
    taken += k.find(o) != nullptr;
    o = d, o.buffer[2].addr += 8 * i;
    taken += k.find(o) != nullptr;
    o = d, o.buffer[1] = {true, b + 8 * i, 8};
    taken += k.find(o) != nullptr;
  }
  CHECK(taken == 0);
  // An array the draw does not use has no say.
  o = d, o.buffer[1] = {false, 0x1234, 77};
  CHECK(k.find(o) == k.find(d));
  // The writes.
  const struct {
    const char* what;
    uint32_t addr, size;
    bool good;
  } writes[] = {
      {"the indices", index, 12, false},
      {"the first byte of the indices' page", 0x20010000, 1, false},
      {"the last byte before that page", 0x2000FFFF, 1, true},
      {"the page before it, whole", 0x2000F000, 4096, true},
      {"into that page by one byte", 0x2000F000, 4097, false},
      {"the first byte after it", 0x20011000, 1, true},
      {"array 0's first page: no vertex fetched lies there", a, 4096, true},
      {"its second", a + 4096, 4096, true},
      {"its third, the vertices'", a + 8192, 16, false},
      {"past the last vertex, on that page", a + 8192 + 64, 4, false},
      {"its fourth", a + 12288, 4, true},
      {"array 2's first page", b, 4096, true},
      {"its second, the vertices'", b + 4096, 4, false},
      {"nothing, inside the indices", index, 0, true},
      {"all of it", 0x20000000, 0x100000, false},
      {"VRAM at the same offset", 0x18010800, 12, true},
  };
  for (const auto& w : writes) {
    k.put(d, lo, hi, 40, at);
    k.written(w.addr, w.size);
    e = k.find(d);
    const bool ok = e != nullptr && k.good(*e) == w.good;
    if (!ok) printf("table: %s\n", w.what);
    CHECK(ok);
  }
  // An index list and an array over three pages each: a write to any of them spoils the entry.
  const uint32_t long_index = 0x20040000, long_a = 0x20050000;
  const pica::Draw l = mesh(long_index, 4500, long_a, b);
  for (uint32_t i = 0; i < 8; ++i) {
    k.put(l, 0, 700, 40, at);
    e = k.find(l);
    CHECK(e != nullptr && k.good(*e) && e->bytes(0) == 11216);
    k.written((i < 4 ? long_index : long_a) + 4096 * (i % 4), 1);
    if (k.good(*e) != (i % 4 == 3)) printf("table: page %u of the %s\n", i % 4, i < 4 ? "indices" : "array");
    CHECK(k.good(*e) == (i % 4 == 3));  // the fourth page is not theirs
  }
  // Written, then copied: good, also when nothing was copied in between.
  k.written(index, 12);
  k.put(d, lo, hi, 60, at);
  e = k.find(d);
  CHECK(e != nullptr && k.good(*e) && e->index_at == 60);
  // Another mesh copied later does not hide a write that came before it.
  k.written(index, 12);
  k.put(mesh(0x20110000, 6, 0x20120000, 0x20130000), 0, 3, 80, at);
  CHECK(!k.good(*k.find(d)));
  // A store given up.
  k.put(d, lo, hi, 60, at);
  k.new_store();
  CHECK(!k.good(*k.find(d)));
  k.put(d, lo, hi, 0, at);
  CHECK(k.good(*k.find(d)));
  // Room: `d`, copied first and asked for all the time, outlives four times the table's meshes;
  // and the table still takes new ones.
  const uint32_t n = 4 * kept::Cache::kSets * kept::Cache::kWays;
  for (uint32_t i = 0; i < n; ++i) {
    const pica::Draw m = mesh(0x21000000 + 16 * i, 6, 0x22000000 + 64 * i, 0x23000000 + 32 * i);
    k.put(m, 0, 3, 4 * i, at);
    e = k.find(m);
    if (e == nullptr || !k.good(*e) || e->index_at != 4 * i) printf("table: mesh %u\n", i);
    CHECK(e != nullptr && k.good(*e) && e->index_at == 4 * i);
    e = k.find(d);
    if (e == nullptr) printf("table: lost after mesh %u\n", i);
    CHECK(e != nullptr && k.good(*e));
  }
}

// --- the pipeline ------------------------------------------------------------------------------

constexpr uint32_t kColour = 0x18020000, kOther = 0x18050000, kDepth = 0x18030000,
                   kOtherDepth = 0x18060000, kCopied = 0x18070000;
// Each on a page of its own: the indices, the positions, the colours; a page nothing uses.
constexpr uint32_t kIndex = 0x18010000, kPosition = 0x18012000, kColours = 0x18014000,
                   kUnused = 0x18016000;
constexpr uint32_t kBig = 0x18200000;  // 65536 vertices of two arrays of 16 bytes: 2 MiB

constexpr uint32_t kPixels = 16 * 16;
constexpr uint32_t kShots = 8;

struct Run {
  explicit Run(bool keep) : tg(vram), p(tg, vram, fcram) {
    p.hold_repeats();
    if (keep) p.keep_arrays();
    g.set_renderer(&p);
    // A 16x16 RGBA8 buffer at kColour; two float x4 arrays, the position v0 and the colour v1;
    // the combiner passes the colour on; no depth test.
    const uint32_t regs[][2] = {
        {0x117, 0x2}, {0x116, 0x3}, {0x11B, 0}, {0x11E, 1u << 24 | 15 << 12 | 16},
        {0x06E, 1u << 24 | 15 << 12 | 16}, {0x11D, kColour >> 3}, {0x11C, kDepth >> 3},
        {0x112, 0xF}, {0x113, 0xF}, {0x114, 0x2}, {0x115, 0x2},
        {0x25E, 0x306}, {0x229, 0x100}, {0x253, 0x100},
        {0x200, pica::kVramPhysical >> 3}, {0x201, 0xFF}, {0x202, 0x10000000}, {0x242, 1},
        {0x2B9, 0xA0000001}, {0x2BB, 0x10}, {0x204, 0}, {0x205, 0x10100000}, {0x207, 1},
        {0x208, 0x10100000},
        {0x041, 0x420000}, {0x043, 0x420000}, {0x04C, 0}, {0x06D, 1}, {0x107, 0x0F00},
        {0x100, 0x00E40100}, {0x101, 0x01010000}};
    for (const auto& r : regs) put(g, r[0], r[1]);
    for (uint32_t i = 1; i < 6; ++i) put(g, pica::texenv_reg(i), 0x0FFF0FFF);
    const uint32_t code[] = {f1(kMov, o(0), v(0), 0, 0), f1(kMov, o(1), v(1), 0, 0),
                             f1(kMov, o(2), v(1), 0, 0), kEnd};
    const uint32_t d = desc(kAll);
    load(g, code, 4, &d, 1);
    config(g, 0, 0, 3, kMap);
    arrays(kIndex, 6, kPosition, kColours);
  }

  // The draw's index list and arrays from now on.
  void arrays(uint32_t index, uint32_t count, uint32_t position, uint32_t colours) {
    put(g, 0x227, 0x80000000 | (index - pica::kVramPhysical));
    put(g, 0x228, count);
    put(g, 0x203, position - pica::kVramPhysical);
    put(g, 0x206, colours - pica::kVramPhysical);
  }
  // Draws go into the pair at `colour`, `depth` from now on; what was drawn is flushed.
  void into(uint32_t colour, uint32_t depth) {
    put(g, 0x111, 1);
    put(g, 0x11D, colour >> 3);
    put(g, 0x11C, depth >> 3);
  }
  void draw() {
    put(g, 0x25F, 1);
    put(g, 0x22F, 1);
    if (g.status().stop != pica::Stop::kNone) ok = false;
  }
  // The bound buffer's picture at a frame's end, as replay.cpp's one_frame makes it, and the buffer
  // cleared; then what the app's present leaves bound: a vertex array object of its own, no buffer.
  void shot() {
    ok = ok && p.draw_held();
    CHECK(shots < kShots);
    glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px[shots]);
    kept[shots++] = p.arrays_kept();
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glDeleteVertexArrays(1, &vao);
    p.new_frame();
    p.forget_gl_state();
  }

  targets::Targets tg;
  pipeline::Pipeline p;
  pica::Gpu g;
  uint32_t shots = 0;
  uint8_t px[kShots][kPixels * 4] = {};
  uint64_t kept[kShots] = {};
  bool ok = true;
};

// A quad over clip [x0, x1] x [y0, y1] at depth `z` in one colour: four positions at `position`,
// four colours at `colours`.
void quad(uint32_t position, uint32_t colours, float x0, float x1, float y0, float y1, float r,
          float g, float b, float a, float z = -0.5f) {
  const float p[4][4] = {{x0, y0, z, 1}, {x1, y0, z, 1}, {x1, y1, z, 1}, {x0, y1, z, 1}};
  memcpy(mem(position), p, sizeof p);
  for (uint32_t i = 0; i < 4; ++i) {
    const float c[4] = {r, g, b, a};
    memcpy(mem(colours + 16 * i), c, sizeof c);
  }
}

void indices(uint32_t pa, const uint16_t (&i)[6]) { memcpy(mem(pa), i, sizeof i); }

uint32_t lit(const uint8_t* px) {
  uint32_t k = 0;
  for (uint32_t i = 0; i < kPixels; ++i) k += (px[4 * i] | px[4 * i + 1] | px[4 * i + 2] | px[4 * i + 3]) != 0;
  return k;
}
bool is(const uint8_t* px, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b) {
  const uint8_t* q = px + 4 * (16 * y + x);
  return q[0] == r && q[1] == g && q[2] == b;
}

// The scenes. Each starts from a VRAM of zeros with the left half's quad, red, at kPosition.
using Scene = void (*)(Run&);

void scene_again(Run& r) {
  r.draw();
  r.shot();  // 0: the left half, red
  r.draw();
  r.shot();  // 1: again, after a frame's end
  // In one list: the mesh into red and green alone and another mesh between the two. (The mask
  // changes, so that none is a repeat, which would join the first as an instance.)
  quad(kPosition + 0x400, kColours + 0x400, 0, 1, -1, 1, 0, 0, 1, 1);
  r.p.written(kUnused, 4);
  put(r.g, 0x107, 0x0100);
  r.draw();
  put(r.g, 0x107, 0x0F00);
  r.arrays(kIndex, 6, kPosition + 0x400, kColours + 0x400);
  r.draw();
  put(r.g, 0x107, 0x0900);
  r.arrays(kIndex, 6, kPosition, kColours);
  r.draw();
  r.shot();  // 2: the left half red, the right half blue
}

void scene_written(Run& r) {
  r.draw();
  r.shot();  // 0
  const uint16_t one[6] = {0, 1, 2, 0, 1, 2};
  indices(kIndex, one);
  r.p.written(kIndex, sizeof one);
  r.draw();
  r.shot();  // 1: one triangle of the two
  const float right[4][4] = {{0, -1, -0.5f, 1}, {1, -1, -0.5f, 1}, {1, 1, -0.5f, 1}, {0, 1, -0.5f, 1}};
  memcpy(mem(kPosition), right, sizeof right);
  r.p.written(kPosition, sizeof right);
  r.draw();
  r.shot();  // 2: in the right half
  for (uint32_t i = 0; i < 4; ++i) {
    const float green[4] = {0, 1, 0, 1};
    memcpy(mem(kColours + 16 * i), green, sizeof green);
  }
  r.p.written(kColours, 64);
  r.draw();
  r.shot();  // 3: green
  r.p.written(kUnused, 4096);
  r.draw();
  r.shot();  // 4: the same, from the streams
}

void scene_new_store(Run& r) {
  r.draw();
  r.shot();  // 0
  // On a page of their own: a write to the first mesh's would have it copied again by itself.
  const uint16_t far[6] = {0, 1, 2, 0, 2, 65535};
  indices(kUnused, far);
  r.p.written(kUnused, sizeof far);
  r.arrays(kUnused, 6, kBig, kBig + (1u << 20));
  for (uint32_t i = 0; i < 8; ++i) {
    r.p.written(kBig, 64);
    put(r.g, 0x107, 0x0100 << (i % 4));
    r.draw();
  }
  r.shot();  // 1: nothing of the first's; 16 MiB of arrays, the store given up on the way
  put(r.g, 0x107, 0x0F00);
  r.arrays(kIndex, 6, kPosition, kColours);
  r.draw();
  r.shot();  // 2: copied into the new store
  r.draw();
  r.shot();  // 3: kept there
}

// The same with the index stream alone: 2 MiB of indices a draw, all of them vertex 0.
void scene_new_index_store(Run& r) {
  r.draw();
  r.shot();  // 0
  r.arrays(kBig, (1u << 20) - 1, kPosition, kColours);
  for (uint32_t i = 0; i < 8; ++i) {
    r.p.written(kBig, 64);
    put(r.g, 0x107, 0x0100 << (i % 4));
    r.draw();
  }
  r.shot();  // 1: nothing
  put(r.g, 0x107, 0x0F00);
  r.arrays(kIndex, 6, kPosition, kColours);
  r.draw();
  r.shot();  // 2: copied into the new store
  r.draw();
  r.shot();  // 3: kept there
}

// Vertices 0, 1, 300 and 700 of arrays of 16 bytes: the positions lie on three pages.
void scene_pages(Run& r) {
  constexpr uint32_t kFar = kBig, kFarColours = kBig + 0x10000;
  const float p[4][4] = {{-1, -1, -0.5f, 1}, {1, -1, -0.5f, 1}, {1, 1, -0.5f, 1}, {-1, 1, -0.5f, 1}};
  const uint32_t at[4] = {0, 1, 300, 700};
  const float red[4] = {1, 0, 0, 1};
  for (uint32_t i = 0; i < 4; ++i) {
    memcpy(mem(kFar + 16 * at[i]), p[i], 16);
    memcpy(mem(kFarColours + 16 * at[i]), red, 16);
  }
  const uint16_t i[6] = {0, 1, 300, 0, 300, 700};
  indices(kUnused, i);
  r.arrays(kUnused, 6, kFar, kFarColours);
  r.draw();
  r.shot();  // 0: all of the buffer
  r.draw();
  r.shot();  // 1: again
  memcpy(mem(kFar + 16 * 700), p[0], 16);  // the third page: the second triangle goes
  r.p.written(kFar + 16 * 700, 16);
  r.draw();
  r.shot();  // 2
  memcpy(mem(kFar + 16 * 300), p[0], 16);  // the second page: the first one too
  r.p.written(kFar + 16 * 300, 16);
  r.draw();
  r.shot();  // 3
}

// The arrays at kOther, the colour buffer the scene draws into between: its pixels are then the
// positions, all 1.0 (0x3F800000: R 0x3F, G 0x80), and nothing is left of the quad.
void scene_buffer(Run& r) {
  quad(kOther, kOther + 0x200, -1, 1, -1, 1, 1, 1, 0, 1);
  r.p.written(kOther, 0x400);
  quad(kPosition, kColours, -1, 1, -1, 1, 0x3F / 255.0f, 0x80 / 255.0f, 0, 0);
  r.p.written(kPosition, 64);
  r.p.written(kColours, 64);
  auto ours = [&r] { r.arrays(kIndex, 6, kPosition, kColours); };
  auto theirs = [&r] { r.arrays(kIndex, 6, kOther, kOther + 0x200); };
  theirs();
  r.draw();
  r.shot();  // 0: the quad at kOther
  r.draw();
  r.shot();  // 1: again
  r.into(kOther, kOtherDepth);
  ours();
  r.draw();
  r.into(kColour, kDepth);
  theirs();
  r.draw();  // kOther is flushed, its bytes owed: written back for the fetch
  r.shot();  // 2: nothing
  r.draw();
  r.shot();  // 3: nothing again, from the streams
  // Written back by another reader this time: nothing is owed any more at the draw.
  quad(kPosition, kColours, -1, 1, -1, 1, 0xBF / 255.0f, 0x80 / 255.0f, 0, 0);  // -1.0
  r.p.written(kPosition, 64);
  r.p.written(kColours, 64);
  r.into(kOther, kOtherDepth);
  ours();
  r.draw();
  r.into(kColour, kDepth);
  r.ok = r.ok && r.tg.sync(kOther, 0x400, false);
  theirs();
  r.draw();
  r.shot();  // 4
}

// The arrays at kOtherDepth, the depth buffer: a draw at depth 0.25 makes the 1.0 and -1.0 of its
// floats 0.75 and -0.75 (D24S8: the depth is the lower 24 bits, 0x400000; the stencil stays).
void scene_depth(Run& r) {
  quad(kOtherDepth, kOtherDepth + 0x200, -1, 1, -1, 1, 1, 1, 0, 1);
  r.p.written(kOtherDepth, 0x400);
  quad(kPosition, kColours, -1, 1, -1, 1, 1, 1, 1, 1, -0.25f);
  r.p.written(kPosition, 64);
  r.p.written(kColours, 64);
  auto theirs = [&r] { r.arrays(kIndex, 6, kOtherDepth, kOtherDepth + 0x200); };
  theirs();
  r.draw();
  r.shot();  // 0
  r.draw();
  r.shot();  // 1
  r.into(kOther, kOtherDepth);
  put(r.g, 0x107, 0x1011);  // the test on, always passed, the depth alone written
  r.arrays(kIndex, 6, kPosition, kColours);
  r.draw();
  r.into(kColour, kDepth);
  put(r.g, 0x107, 0x0F00);
  theirs();
  r.draw();
  r.shot();  // 2: three quarters of the colour
  r.draw();
  r.shot();  // 3
}

// The index list at kOther, the colour buffer: black pixels are six times vertex 0.
void scene_index_buffer(Run& r) {
  const uint16_t both[6] = {0, 1, 2, 0, 2, 3};
  indices(kOther, both);
  r.p.written(kOther, sizeof both);
  quad(kPosition + 0x400, kColours + 0x400, -1, 1, -1, 1, 0, 0, 0, 0);
  auto theirs = [&r] { r.arrays(kOther, 6, kPosition, kColours); };
  theirs();
  r.draw();
  r.shot();  // 0: the left half
  r.draw();
  r.shot();  // 1
  r.into(kOther, kOtherDepth);
  r.arrays(kIndex, 6, kPosition + 0x400, kColours + 0x400);
  r.draw();
  r.into(kColour, kDepth);
  theirs();
  r.draw();
  r.shot();  // 2: nothing
  r.draw();
  r.shot();  // 3
}

// The arrays where a TextureCopy of the colour buffer kOther goes. It runs in GL: its bytes are owed
// and no write is told (replay.cpp).
void scene_copy(Run& r) {
  quad(kCopied, kCopied + 0x200, -1, 1, -1, 1, 1, 1, 0, 1);
  r.p.written(kCopied, 0x400);
  quad(kPosition, kColours, -1, 1, -1, 1, 0x3F / 255.0f, 0x80 / 255.0f, 0, 0);  // 1.0, as above
  r.p.written(kPosition, 64);
  r.p.written(kColours, 64);
  auto theirs = [&r] { r.arrays(kIndex, 6, kCopied, kCopied + 0x200); };
  theirs();
  r.draw();
  r.shot();  // 0
  r.draw();
  r.shot();  // 1
  r.into(kOther, kOtherDepth);
  r.arrays(kIndex, 6, kPosition, kColours);
  r.draw();
  r.into(kColour, kDepth);
  const pica::TextureCopy c = {1024, 0, 0, 0x8};
  uint32_t in = 0, out = 0;
  bool done = false;
  r.ok = r.ok && pica::texture_copy_sizes(c, &in, &out) && in == 1024 && out == 1024 &&
         r.tg.texture_copy(c, kOther, in, kCopied, out, &done) && done;
  theirs();
  r.draw();
  r.shot();  // 2: nothing
  r.draw();
  r.shot();  // 3
}

struct Result {
  uint8_t px[kShots][kPixels * 4];
  uint64_t kept[kShots];
  uint32_t shots, sum;
  bool ok;
};

void run(Scene scene, bool keep, uint32_t levers, Result* out) {
  memset(vram, 0, sizeof vram);
  const uint16_t both[6] = {0, 1, 2, 0, 2, 3};
  indices(kIndex, both);
  quad(kPosition, kColours, -1, 0, -1, 1, 1, 0, 0, 1);
  memset(out, 0, sizeof *out);
  pipeline::levers = levers;
  {
    Run r(keep);
    scene(r);
    r.ok = r.ok && r.p.draw_held() && glGetError() == GL_NO_ERROR;
    memcpy(out->px, r.px, sizeof r.px);
    memcpy(out->kept, r.kept, sizeof r.kept);
    out->shots = r.shots, out->ok = r.ok;
    // The memory too: what was written back, and when, is the same.
    uint32_t sum = 2166136261u;
    for (uint32_t i = kIndex; i < kCopied + 0x400; ++i) sum = (sum ^ *mem(i)) * 16777619u;
    out->sum = sum;
  }
  pipeline::levers = 0;
}

// The first pipeline's vertex array object is still bound when the second makes its streams: an
// index buffer bound then would be the first one's, whose kept draw binds none.
void two_pipelines() {
  memset(vram, 0, sizeof vram);
  const uint16_t both[6] = {0, 1, 2, 0, 2, 3}, none[6] = {};
  indices(kIndex, both);
  indices(kUnused, none);
  quad(kPosition, kColours, -1, 0, -1, 1, 1, 0, 0, 1);
  Run a(true), b(false);
  b.arrays(kUnused, 6, kPosition, kColours);
  auto picture = [](Run& r) {
    uint8_t px[kPixels * 4];
    r.draw();
    CHECK(r.ok && r.p.draw_held());
    glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    r.p.new_frame();
    r.p.forget_gl_state();
    return lit(px);
  };
  CHECK(picture(a) == 128 && a.p.arrays_kept() == 0);
  CHECK(picture(b) == 0);
  const uint32_t again = picture(a);
  printf("two pipelines: %u pixels, kept %llu\n", again, (unsigned long long)a.p.arrays_kept());
  CHECK(again == 128 && a.p.arrays_kept() == 1 && glGetError() == GL_NO_ERROR);
}

}  // namespace

int main() {
  table();
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  // PICA_TEST_RING=1 (run.sh, job ring): the same scenes with the streams as rings (persist.h).
  if (const char* r = getenv("PICA_TEST_RING"); r != nullptr && strcmp(r, "1") == 0) {
    persist::mode = persist::Mode::kOn;
    CHECK(persist::wanted());
    printf("the streams are rings\n");
  }
  const struct {
    const char* name;
    Scene scene;
    uint32_t shots;
    uint64_t kept[kShots];  // the draws that copied nothing, up to each picture
  } scenes[] = {
      {"again", scene_again, 3, {0, 1, 3}},
      {"written", scene_written, 5, {0, 0, 0, 0, 1}},
      {"a new store", scene_new_store, 4, {0, 0, 0, 1}},
      {"a new index store", scene_new_index_store, 4, {0, 0, 0, 1}},
      {"three pages", scene_pages, 4, {0, 1, 1, 1}},
      {"a colour buffer's memory", scene_buffer, 5, {0, 1, 1, 2, 2}},
      {"a depth buffer's memory", scene_depth, 4, {0, 1, 1, 2}},
      {"the indices in a colour buffer", scene_index_buffer, 4, {0, 1, 1, 2}},
      {"a TextureCopy in GL", scene_copy, 4, {0, 1, 1, 2}},
  };
  static Result on, off, lever;
  for (const auto& s : scenes) {
    const uint32_t paths[2] = {0, pipeline::kLeverDirect};
    for (const uint32_t direct : paths) {
      run(s.scene, true, direct, &on);
      run(s.scene, false, direct, &off);
      run(s.scene, true, direct | pipeline::kLeverNoKeep, &lever);
      printf("%s%s: ok %d/%d/%d, %u pictures, kept", s.name, direct ? ", calls made at once" : "", on.ok,
             off.ok, lever.ok, on.shots);
      for (uint32_t i = 0; i < on.shots; ++i) printf(" %llu", (unsigned long long)on.kept[i]);
      printf("\n");
      CHECK(on.ok && off.ok && lever.ok);
      CHECK(on.shots == s.shots && off.shots == s.shots && lever.shots == s.shots);
      CHECK(memcmp(on.px, off.px, sizeof on.px) == 0 && memcmp(on.px, lever.px, sizeof on.px) == 0);
      CHECK(memcmp(on.kept, s.kept, sizeof on.kept) == 0);
      for (uint32_t i = 0; i < kShots; ++i) CHECK(off.kept[i] == 0 && lever.kept[i] == 0);
      CHECK(on.sum == off.sum && on.sum == lever.sum);
    }
    // The pictures by hand: a wrong one that both paths drew alike is not a pass.
    if (s.scene == scene_again) {
      CHECK(lit(on.px[0]) == 128 && is(on.px[0], 0, 8, 255, 0, 0) && lit(on.px[1]) == 128);
      CHECK(lit(on.px[2]) == 256 && is(on.px[2], 0, 8, 255, 0, 0) && is(on.px[2], 15, 8, 0, 0, 255));
    } else if (s.scene == scene_written) {
      CHECK(lit(on.px[0]) == 128 && lit(on.px[1]) > 48 && lit(on.px[1]) < 80);
      CHECK(is(on.px[0], 0, 8, 255, 0, 0) && is(on.px[2], 15, 2, 255, 0, 0) && is(on.px[2], 0, 2, 0, 0, 0));
      CHECK(is(on.px[3], 15, 2, 0, 255, 0) && memcmp(on.px[3], on.px[4], sizeof on.px[4]) == 0);
    } else if (s.scene == scene_new_store || s.scene == scene_new_index_store) {
      CHECK(lit(on.px[0]) == 128 && lit(on.px[1]) == 0);
      CHECK(memcmp(on.px[0], on.px[2], sizeof on.px[0]) == 0 && memcmp(on.px[0], on.px[3], sizeof on.px[0]) == 0);
    } else if (s.scene == scene_pages) {
      CHECK(lit(on.px[0]) == 256 && lit(on.px[1]) == 256);
      CHECK(lit(on.px[2]) > 100 && lit(on.px[2]) < 156 && lit(on.px[3]) == 0);
    } else if (s.scene == scene_depth) {
      CHECK(is(on.px[0], 8, 8, 255, 255, 0) && is(on.px[1], 8, 8, 255, 255, 0));
      CHECK(is(on.px[2], 8, 8, 191, 191, 0) && is(on.px[3], 8, 8, 191, 191, 0));
    } else {
      const uint32_t whole = s.scene == scene_index_buffer ? 128 : 256;
      CHECK(lit(on.px[0]) == whole && lit(on.px[1]) == whole);
      CHECK(lit(on.px[2]) == 0 && lit(on.px[3]) == 0 && lit(on.px[4]) == 0);
    }
  }
  two_pipelines();
  return pass("kept");
}
