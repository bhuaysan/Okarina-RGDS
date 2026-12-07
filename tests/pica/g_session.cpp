// The replay session's count of screen changes (round 115; runtime/pica/replay/replay.h
// session_screen_changes), which the app's skip rule 4 reads to leave out a present of the picture
// already shown. Frame records we wrote (docs/pica-capture.md), replayed through session_frame()
// in a headless GLES 3.2 context: a frame with only its last FBINFO changes nothing; a
// DisplayTransfer and the FBINFO it causes is one change; a MEMORY record into a loaded screen's
// framebuffer is one, up to its last byte; a MEMORY record beside it, or before any screen is
// loaded, is none. Per screen (session_screen_changes_of, the app's count of presents that show
// a screen's last picture again): a screen counts its first load, a load from another framebuffer,
// and a DisplayTransfer or MEMORY record into the framebuffer it shows - never the other screen's.
// The last block: a frame whose last draw is held as a repeat (pipeline.h) is drawn at the frame's
// end (replay.cpp one_frame), not when the next frame reads the buffer: the colour buffer in GL
// after the frame equals that of the same draws made one by one.
#include <GLES3/gl32.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "egl.h"
#include "pica_test.h"
#include "pipeline.h"
#include "replay.h"
#include "vsh_test.h"

namespace {

constexpr uint32_t kGx = 1, kList = 2, kMemory = 3, kFbInfo = 4;
constexpr uint32_t kVram = 0x1F000000, kLinear = 0x14000000;
constexpr uint32_t kBottomIn = kVram + 0x100000, kTopOut = kLinear + 0x100000,
                   kBottomOut = kLinear + 0x300000, kTopOut2 = kLinear + 0x400000;
constexpr uint32_t kTopBytes = 0x2D0 * 400, kBottomBytes = 0x2D0 * 320;

struct Frame {
  std::vector<uint8_t> bytes;
  uint32_t records = 0;
  void word(uint32_t w) {
    for (int i = 0; i < 4; ++i) bytes.push_back(uint8_t(w >> (8 * i)));
  }
  void head(uint32_t type, uint32_t size) {
    word(type);
    word(size);
    ++records;
  }
  // GX command entry: 8 words.
  void gx(std::initializer_list<uint32_t> w) {
    head(kGx, 8 + 32);
    uint32_t n = 0;
    for (uint32_t v : w) word(v), ++n;
    for (; n < 8; ++n) word(0);
  }
  // Framebuffer info for both screens: entry 0 of each, the top screen's right framebuffer the
  // left (AB), RGB8, stride 0x2D0 (the layout make-capture.py's screens_frame writes); all zero
  // when `loaded` is false (GSP's shared memory not yet mapped).
  void fbinfo(bool loaded, uint32_t top_out = kTopOut) {
    head(kFbInfo, 8 + 0x80);
    const uint32_t top[16] = {0x100, 0, top_out, top_out, 0x2D0, 0x121};
    const uint32_t bottom[16] = {0x100, 0, kBottomOut, 0, 0x2D0, 0x101};
    for (uint32_t v : top) word(loaded ? v : 0);
    for (uint32_t v : bottom) word(loaded ? v : 0);
  }
  void memory(uint32_t addr, uint32_t size) {
    head(kMemory, 16 + size);
    word(addr);
    word(size);
    for (uint32_t i = 0; i < size; ++i) bytes.push_back(uint8_t(i * 7 + 3));
  }
  void memory_bytes(uint32_t addr, const void* data, uint32_t size) {
    head(kMemory, 16 + size);
    word(addr);
    word(size);
    const uint8_t* b = static_cast<const uint8_t*>(data);
    bytes.insert(bytes.end(), b, b + size);
  }
  // ProcessCommandList of `list` (command words) at `addr`, and the LIST record it causes.
  void list(uint32_t addr, const std::vector<uint32_t>& list) {
    const uint32_t size = uint32_t(list.size() * 4);
    gx({0x01, addr, size, 0});
    head(kList, 16 + size);
    word(addr);
    word(size);
    for (uint32_t v : list) word(v);
  }
  // The frame record: header, then the records.
  std::vector<uint8_t> record(uint32_t k) const {
    std::vector<uint8_t> r;
    const uint32_t h[4] = {0x4D415246, k, uint32_t(16 + bytes.size()), records};
    r.resize(16);
    memcpy(r.data(), h, 16);
    r.insert(r.end(), bytes.begin(), bytes.end());
    return r;
  }
};

// A command list of register writes (GPU_Internal Registers - 3dbrew.html, Command Header).
struct List {
  std::vector<uint32_t> w;
  void put(uint32_t id, uint32_t value) {
    w.push_back(value);
    w.push_back(hdr(id, 0xF, 0, false));
  }
  void uniform(uint32_t i, float x, float y) {
    const float f[4] = {0, 0, y, x};  // W, Z, Y, X
    put(0x2C0, 0x80000000u | i);
    for (float a : f) {
      uint32_t bits;
      memcpy(&bits, &a, 4);
      put(0x2C1, bits);
    }
  }
  void draw() {
    put(0x25F, 1);
    put(0x22F, 1);
  }
};

// A float as float24 (GPU_Internal Registers - 3dbrew.html): the viewport's half sizes.
uint32_t f24(float f) {
  uint32_t b;
  memcpy(&b, &f, 4);
  if ((b & 0x7FFFFFFF) == 0) return 0;
  return (b >> 31) << 23 | (((b >> 23) & 0xFF) - 127 + 63) << 16 | ((b >> 7) & 0xFFFF);
}

constexpr uint32_t kDrawW = 240, kDrawH = 320, kColourPhys = 0x18020000, kDepthPhys = 0x18100000;

// g_repeats' setup as a command list: the vertex program ADD o0, c20, v0; MOV o1, v1; END, one
// quad (6 indices at VRAM 0x18010100, 4 vertices at 0x18010200) moved by c20, a 240x320 RGBA8
// colour buffer, blend One, Zero, no depth test.
std::vector<uint32_t> draw_setup() {
  List l;
  const uint32_t dim = 1u << 24 | (kDrawH - 1) << 12 | kDrawW;
  const uint32_t regs[][2] = {
      {0x117, 0x2}, {0x116, 0x3}, {0x11B, 0}, {0x11E, dim}, {0x06E, dim},
      {0x11D, kColourPhys >> 3}, {0x11C, kDepthPhys >> 3}, {0x112, 0xF}, {0x113, 0xF},
      {0x114, 0x2}, {0x115, 0x2}, {0x25E, 0x306}, {0x229, 0x100}, {0x253, 0x100},
      {0x227, 0x80000100}, {0x228, 6}, {0x200, 0x18010000 >> 3}, {0x201, 0xFF},
      {0x202, 0x10000000}, {0x242, 1}, {0x2B9, 0xA0000001}, {0x203, 0x200}, {0x204, 0x10},
      {0x205, 0x20200000}, {0x2BB, 0x10}, {0x041, f24(float(kDrawW) / 2)},
      {0x043, f24(float(kDrawH) / 2)}, {0x04C, 0}, {0x06D, 1}, {0x107, 0x0F00}, {0x100, 0x00E40100},
      {0x101, 0x01010000}};
  for (const auto& r : regs) l.put(r[0], r[1]);
  const uint32_t code[] = {vt::f1(vt::kAdd, vt::o(0), vt::c(20), vt::v(0), 0),
                           vt::f1(vt::kMov, vt::o(1), vt::v(1), 0, 0), vt::kEnd};
  l.put(0x2CB, 0);
  for (uint32_t w : code) l.put(0x2CC, w);
  l.put(0x2D5, 0);
  l.put(0x2D6, vt::desc(vt::kAll));
  l.uniform(3, 0, 0);
  l.put(0x2BA, 0x7FFF0000);
  l.put(0x2B0, 0x7FFF0000);
  l.put(0x04F, 2);
  l.put(0x2BD, 3);
  for (uint32_t k = 0; k < 2; ++k) l.put(0x050 + k, vt::kMap[k]);
  return l.w;
}

// One frame of `n` draws of the quad, draw i moved by c20 = (24 i / 240, 0); BLEND_COLOR (0x103,
// unused by the blend One, Zero) is `blend(i)` for draw i, so a draw is a repeat of the one before
// it when it has the same value. The colour buffer's pixels in GL after the frame in `px`
// (kDrawW * kDrawH RGBA); false if the frame failed.
template <class F>
bool draw_frame(uint32_t n, F blend, std::vector<uint8_t>* px) {
  Session* s = session_open();
  CHECK(s != nullptr);
  static const uint16_t index[6] = {0, 1, 2, 0, 2, 3};
  float vertex[4][8];
  const float xs[4] = {-1.0f + 4.25f / 120, -1.0f + 12.25f / 120, -1.0f + 12.25f / 120,
                       -1.0f + 4.25f / 120},
              ys[4] = {-1.0f + 4.25f / 160, -1.0f + 4.25f / 160, -1.0f + 12.25f / 160,
                       -1.0f + 12.25f / 160};
  for (uint32_t k = 0; k < 4; ++k) {
    const float vx[8] = {xs[k], ys[k], -0.5f, 1, 1, 0, 0, 1};
    memcpy(vertex[k], vx, sizeof vx);
  }
  Frame f;
  f.memory_bytes(kVram + 0x10100, index, sizeof index);
  f.memory_bytes(kVram + 0x10200, vertex, sizeof vertex);
  List l;
  l.w = draw_setup();
  for (uint32_t i = 0; i < n; ++i) {
    l.put(0x103, blend(i));
    l.uniform(20, float(i) * 24.0f / kDrawW, 0);
    l.draw();
  }
  l.put(0x010, 0x12345678);  // FINALIZE ends the list (pica.cpp, ledger A106)
  f.list(kLinear + 0x1000, l.w);
  f.fbinfo(false);
  const std::vector<uint8_t> r = f.record(0);
  const int rc = session_frame(s, r.data(), uint32_t(r.size()), 0, nullptr);
  if (rc != 0) printf("draw frame: %s\n", session_line(s));
  px->assign(size_t(kDrawW) * kDrawH * 4, 0);
  glReadPixels(0, 0, kDrawW, kDrawH, GL_RGBA, GL_UNSIGNED_BYTE, px->data());
  const bool ok = rc == 0 && glGetError() == GL_NO_ERROR;
  session_close(s);
  return ok;
}

}  // namespace

int main() {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  Session* s = session_open();
  CHECK(s != nullptr);
  uint32_t k = 0;
  auto play = [&](const Frame& f) {
    const std::vector<uint8_t> r = f.record(k);
    const int rc = session_frame(s, r.data(), uint32_t(r.size()), k, nullptr);
    if (rc != 0) printf("frame %u: %s\n", k, session_line(s));
    ++k;
    return rc;
  };
  // Per screen: (top, bottom) both as expected.
  auto of = [&](uint32_t top, uint32_t bottom) {
    const bool ok = session_screen_changes_of(s, 0) == top && session_screen_changes_of(s, 1) == bottom;
    if (!ok)
      printf("frame %u: per screen %u, %u, expected %u, %u\n", k - 1, session_screen_changes_of(s, 0),
             session_screen_changes_of(s, 1), top, bottom);
    return ok;
  };
  CHECK(session_screen_changes(s) == 0);
  {  // frame 0: a MEMORY record where the bottom screen will be, before any screen is loaded
    Frame f;
    f.memory(kBottomOut, 16);
    f.fbinfo(false);
    CHECK(play(f) == 0 && session_screen_changes(s) == 0 && of(0, 0));
  }
  {  // frame 1: the bottom screen's DisplayTransfer (the game's plain kind) and its FBINFO
    Frame f;
    f.gx({0x01000103, kBottomIn, kBottomOut, 320 << 16 | 240, 320 << 16 | 240, 0x1000});
    f.fbinfo(true);
    f.fbinfo(true);
    CHECK(play(f) == 0 && session_screen_changes(s) == 1 && of(1, 1));  // both loaded first
    CHECK(session_screen_loaded(s, 0) && session_screen_loaded(s, 1));
  }
  {  // frame 2: only the frame's last FBINFO
    Frame f;
    f.fbinfo(true);
    CHECK(play(f) == 0 && session_screen_changes(s) == 1 && of(1, 1));
  }
  {  // frame 3: MEMORY records just before the bottom screen and just after the top screen
    Frame f;
    f.memory(kBottomOut - 16, 16);
    f.memory(kTopOut + kTopBytes, 16);
    f.fbinfo(true);
    CHECK(play(f) == 0 && session_screen_changes(s) == 1 && of(1, 1));
  }
  {  // frame 4: one MEMORY record into the bottom screen's first bytes, one into the top's last
    Frame f;
    f.memory(kBottomOut, 16);
    f.fbinfo(true);
    CHECK(play(f) == 0 && session_screen_changes(s) == 2 && of(1, 2));
    Frame g;
    g.memory(kTopOut + kTopBytes - 4, 4);
    g.memory(kBottomOut + kBottomBytes - 4, 4);
    g.fbinfo(true);
    CHECK(play(g) == 0 && session_screen_changes(s) == 4 && of(2, 3));
  }
  {  // frame 6: two DisplayTransfers in one frame are two changes
    Frame f;
    f.gx({0x01000103, kBottomIn, kBottomOut, 320 << 16 | 240, 320 << 16 | 240, 0x1000});
    f.fbinfo(true);
    f.gx({0x01000103, kBottomIn, kBottomOut, 320 << 16 | 240, 320 << 16 | 240, 0x1000});
    f.fbinfo(true);
    f.fbinfo(true);
    // Into the bottom screen's framebuffer, each; the FBINFOs load both screens where they were.
    CHECK(play(f) == 0 && session_screen_changes(s) == 6 && of(2, 5));
  }
  {  // frame 7: the top screen's DisplayTransfer into its other framebuffer, then shown from there
    Frame f;
    f.gx({0x01000103, kBottomIn, kTopOut2, 400 << 16 | 240, 400 << 16 | 240, 0x1000});
    f.fbinfo(true, kTopOut2);
    f.fbinfo(true, kTopOut2);
    CHECK(play(f) == 0 && session_screen_changes(s) == 7 && of(3, 5));
  }
  {  // frame 8: back to the first framebuffer, nothing written into it: still another picture
    Frame f;
    f.gx({0x01000103, kBottomIn, kTopOut2 + 0x100000, 400 << 16 | 240, 400 << 16 | 240, 0x1000});
    f.fbinfo(true);
    f.fbinfo(true);
    CHECK(play(f) == 0 && session_screen_changes(s) == 8 && of(4, 5));
  }
  session_close(s);
  {  // the draws of a frame: the last of them held at the frame's end, drawn there
    pipeline::levers = 0;
    // Draws 0 and 1 the same BLEND_COLOR (repeats, held), draw 2 another (it draws them, and is
    // held itself): at the end of the frame one draw is held. One by one, BLEND_COLOR changes
    // with every draw, so each is drawn when it comes.
    std::vector<uint8_t> held, one;
    CHECK(draw_frame(3, [](uint32_t i) { return i < 2 ? 0u : 1u; }, &held));
    CHECK(draw_frame(3, [](uint32_t i) { return i & 1; }, &one));
    uint32_t red_held = 0, red_one = 0, differ = 0;
    for (size_t i = 0; i < held.size(); i += 4) {
      red_held += held[i] > 128, red_one += one[i] > 128;
      differ += memcmp(&held[i], &one[i], 4) != 0;
    }
    printf("frame end: %u red pixels (one by one %u), %u differ\n", red_held, red_one, differ);
    CHECK(red_one == 3 * 64 && red_held == red_one && differ == 0);
  }
  return pass("session");
}
