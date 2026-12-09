// ROADMAP item 158 (D59), the player's mode in the replay's session (replay.h,
// session_leave_out_draws, session_force_draw_stop): frame records we wrote, replayed through
// session_frame() in a headless GLES 3.2 context.
//   - A draw the pipeline refuses late (STENCIL_TEST on: pica::fragment_ops, after the targets
//     are bound, the arrays streamed and the GL state set) is left out: the frame ends ok, its
//     colour buffer equals that of the same frame without that draw (no pixel, no GL state left
//     behind), and its STOP line is the one the hard stop ends with, kept once per kind.
//   - A second draw of that kind adds no kind; a draw draw_config() refuses (8-bit indices) is a
//     second kind; the frames after go on.
//   - Without session_leave_out_draws() (every host tool) the same frame stops with that line.
//   - Any stop that is not a draw (a trigger register) stops in the player's mode too.
//   - The test hook: the first draw of frame 1 or later stops with its own line - left out in
//     the player's mode (and only that one draw), ending the replay otherwise; a later stop in the
//     same list is not named by the hook's case.
#include <GLES3/gl32.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "egl.h"
#include "pipeline.h"
#include "replay.h"
#include "session_test.h"

namespace {

using namespace st;

// What a draw of a frame is: the plain quad, the quad with STENCIL_TEST on (the pipeline's late
// refusal), with 8-bit indices (draw_config's), or a trigger register in its place.
enum Kind { kPlain, kStencil, kIndex8, kTrigger };

// Frame k of `s`: the setup, then the draws, draw i moved by c20 = (24 i / 240, 0); the colour
// buffer's pixels after it in `px`. Returns session_frame()'s code.
int frame(Session* s, uint32_t k, const std::vector<Kind>& draws, std::vector<uint8_t>* px) {
  static const uint16_t index[6] = {0, 1, 2, 0, 2, 3};
  float vertex[4][8];
  const float xs[4] = {-1.0f + 4.25f / 120, -1.0f + 12.25f / 120, -1.0f + 12.25f / 120,
                       -1.0f + 4.25f / 120},
              ys[4] = {-1.0f + 4.25f / 160, -1.0f + 4.25f / 160, -1.0f + 12.25f / 160,
                       -1.0f + 12.25f / 160};
  for (uint32_t v = 0; v < 4; ++v) {
    const float vx[8] = {xs[v], ys[v], -0.5f, 1, 1, 0, 0, 1};
    memcpy(vertex[v], vx, sizeof vx);
  }
  Frame f;
  f.memory_bytes(kVram + 0x10100, index, sizeof index);
  f.memory_bytes(kVram + 0x10200, vertex, sizeof vertex);
  List l;
  l.w = draw_setup();
  for (size_t i = 0; i < draws.size(); ++i) {
    l.uniform(20, float(i) * 24.0f / kDrawW, 0);
    if (draws[i] == kTrigger) {
      l.put(0x23C, 1);  // GPUREG_CMDBUF_JUMP0: a trigger with no implementation (pica.cpp)
      continue;
    }
    if (draws[i] == kStencil) l.put(0x105, 1);
    if (draws[i] == kIndex8) l.put(0x227, 0x00000100);
    l.draw();
    if (draws[i] == kStencil) l.put(0x105, 0);
    if (draws[i] == kIndex8) l.put(0x227, 0x80000100);
  }
  l.put(0x010, 0x12345678);  // FINALIZE
  f.list(kLinear + 0x1000, l.w);
  f.fbinfo(false);
  const std::vector<uint8_t> r = f.record(k);
  const int rc = session_frame(s, r.data(), uint32_t(r.size()), k, nullptr);
  if (px != nullptr) {
    px->assign(size_t(kDrawW) * kDrawH * 4, 0);
    glReadPixels(0, 0, kDrawW, kDrawH, GL_RGBA, GL_UNSIGNED_BYTE, px->data());
  }
  return rc;
}

uint32_t red(const std::vector<uint8_t>& px) {
  uint32_t n = 0;
  for (size_t i = 0; i < px.size(); i += 4) n += px[i] > 128;
  return n;
}

}  // namespace

int main(int argc, char** argv) {
  const char* why = "";
  const bool opened = headless::open(&why);
  if (!opened) printf("no GLES 3.2 context: %s\n", why);
  CHECK(opened);
  pipeline::levers = 0;
  if (argc > 1 && strcmp(argv[1], "glfail") == 0) {
    // A GL failure in a draw is ours, not the game's: a FAIL (2) in the player's mode too, never
    // a draw left out. tests/pica/run.sh runs this under tests/pica/glfail-shim.c with
    // GLFAIL_NTH=1: the process's first glBindFramebuffer(GL_FRAMEBUFFER), Targets::bind's in
    // draw 0, leaves GL_INVALID_ENUM pending, which bind's own check meets (as g_glfail).
    Session* s = session_open();
    session_leave_out_draws(s);
    const int rc = frame(s, 0, {kPlain, kPlain}, nullptr);
    printf("GL failure: %d %s\n", rc, session_line(s));
    CHECK(rc == 2 && strncmp(session_line(s), "GL: bind 0x0500 frame 0", 23) == 0);
    CHECK(session_left_out_draws(s) == 0);
    session_close(s);
    return pass("leftout glfail");
  }
  // The hard stop's line of the late refusal, without the player's mode.
  char hard[512];
  {
    Session* s = session_open();
    CHECK(s != nullptr);
    CHECK(frame(s, 0, {kPlain, kStencil, kPlain}, nullptr) == 3);
    snprintf(hard, sizeof hard, "%s", session_line(s));
    printf("hard: %s\n", hard);
    CHECK(strcmp(hard, "pica: STOP STENCIL_TEST (0x105) frame 0") == 0);
    CHECK(session_left_out_kinds(s) == 0 && session_left_out_draws(s) == 0);
    session_close(s);
  }
  {  // the player's mode: draw 1 left out
    std::vector<uint8_t> ref, out;
    Session* s = session_open();
    session_leave_out_draws(s);
    CHECK(frame(s, 0, {kPlain, kStencil, kPlain}, &out) == 0);
    CHECK(session_left_out_kinds(s) == 1 && session_left_out_draws(s) == 1);
    CHECK(strcmp(session_left_out_line(s, 0), hard) == 0);
    CHECK(session_left_out_line(s, 1) == nullptr);
    // A second draw of the same kind in the next frame adds no kind; one draw_config() refuses
    // is a second kind, with the hard stop's line of its own; the frames go on.
    CHECK(frame(s, 1, {kStencil, kPlain, kStencil, kIndex8}, nullptr) == 0);
    CHECK(session_left_out_kinds(s) == 2 && session_left_out_draws(s) == 4);
    printf("kind 1: %s\n", session_left_out_line(s, 1));
    CHECK(strcmp(session_left_out_line(s, 1), "pica: STOP INDEXBUFFER_CONFIG (0x227) frame 1") == 0);
    CHECK(frame(s, 2, {kPlain}, nullptr) == 0);
    // A stop that is not a draw stops in the player's mode too.
    CHECK(frame(s, 3, {kPlain, kTrigger, kPlain}, nullptr) == 3);
    printf("trigger: %s\n", session_line(s));
    CHECK(strcmp(session_line(s), "pica: STOP CMDBUF_JUMP0 (0x23C) frame 3") == 0);
    session_close(s);
    s = session_open();
    CHECK(frame(s, 0, {kPlain, kPlain, kPlain}, &ref) == 0);
    session_close(s);
    // The frame with draw 1 left out has draws 0 and 2 alone: 2 quads of 8x8 pixels; the frame
    // with all three 3 quads. Draw 1's quad is the only difference.
    printf("left out: %u red pixels, all three drawn: %u\n", red(out), red(ref));
    CHECK(red(ref) == 3 * 64 && red(out) == 2 * 64);
    uint32_t differ = 0, outside = 0;
    for (uint32_t y = 0; y < kDrawH; ++y)
      for (uint32_t x = 0; x < kDrawW; ++x) {
        const size_t i = 4 * (size_t(y) * kDrawW + x);
        if (memcmp(&out[i], &ref[i], 4) == 0) continue;
        ++differ;
        if (x < 16 || x >= 24) ++outside;  // draw 1's quad: x 16-23 (12 pixels a draw)
      }
    printf("pixels that differ: %u, outside draw 1's place: %u\n", differ, outside);
    CHECK(differ == 64 && outside == 0);
  }
  {  // the test hook: frame 1's first draw, once, in the player's mode
    std::vector<uint8_t> px;
    Session* s = session_open();
    session_leave_out_draws(s);
    session_force_draw_stop(s, 1);
    CHECK(frame(s, 0, {kPlain, kPlain}, nullptr) == 0 && session_left_out_draws(s) == 0);
    CHECK(frame(s, 1, {kPlain, kPlain, kPlain}, &px) == 0);
    CHECK(session_left_out_kinds(s) == 1 && session_left_out_draws(s) == 1);
    printf("forced: %s\n", session_left_out_line(s, 0));
    CHECK(strcmp(session_left_out_line(s, 0),
                 "pica: STOP DRAWELEMENTS (0x22F) forced by the test hook pica_stop_frame frame 1") == 0);
    CHECK(frame(s, 2, {kPlain, kPlain, kPlain}, nullptr) == 0 && session_left_out_draws(s) == 1);
    session_close(s);
    // without the player's mode it ends the replay with that line; a trigger after it in the
    // same list does not change the line (the replay has stopped at the draw)
    s = session_open();
    session_force_draw_stop(s, 1);
    CHECK(frame(s, 0, {kPlain}, nullptr) == 0);
    CHECK(frame(s, 1, {kPlain, kTrigger}, nullptr) == 3);
    CHECK(strcmp(session_line(s),
                 "pica: STOP DRAWELEMENTS (0x22F) forced by the test hook pica_stop_frame frame 1") == 0);
    session_close(s);
    // in the player's mode, a trigger after the forced draw is named by its own line, not the
    // hook's case
    s = session_open();
    session_leave_out_draws(s);
    session_force_draw_stop(s, 0);
    CHECK(frame(s, 0, {kPlain, kTrigger}, nullptr) == 3);
    printf("after the hook: %s\n", session_line(s));
    CHECK(strcmp(session_line(s), "pica: STOP CMDBUF_JUMP0 (0x23C) frame 0") == 0);
    session_close(s);
  }
  return pass("leftout");
}
