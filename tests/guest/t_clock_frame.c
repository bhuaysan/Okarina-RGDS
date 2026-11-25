#include "vblank_test.h"

// Round 057: an idle VBlank pair moves the virtual clock on to the next 1/60 s boundary
// (ledger A79). Boundary k is at ceil(k x 268111856 / 60): 4468531, 8937062, 13405593,
// 17874124. Every service call adds 268 ticks (A80; review 110), but calls inside a frame do
// not add to the frame: the next pair goes to the next boundary. After a pair the reader
// (0x2F) makes two calls (SignalEvent, WaitSynchronizationN) before main's GetSystemTick.
// A sleep that passes a boundary makes the next pair go to the boundary after it.
static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}

void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  CHECK(tick() == 9u * 268u);                         // 8 calls of the setup, then this one
  CHECK(vb_wait(vb_done) == 0);                       // every thread waits: the first pair
  CHECK(vb_count == 2);
  CHECK(tick() == 4468531u + 3u * 268u);              // boundary 1, the reader's 2, this one
  CHECK(tick() == 4468531u + 4u * 268u);
  CHECK(vb_wait(vb_done) == 0);                       // the second pair
  CHECK(tick() == 8937062u + 3u * 268u);              // boundary 2: the calls did not add
  struct Regs s = {{20000000, 0, 0, 0, 0, 0}};
  svc_call(0x0A, &s);                                 // its step, 20 ms = 5362238: past 3
  CHECK(tick() == 8937062u + 5u * 268u + 5362238u);
  CHECK(vb_wait(vb_done) == 0);                       // the third pair
  CHECK(vb_count == 6);
  CHECK(tick() == 17874124u + 3u * 268u);             // boundary 4: 3 had passed in the sleep
  PASS("clock_frame");
}
