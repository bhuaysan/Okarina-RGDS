// frames: 2
#include "vblank_test.h"

// Round 101 (ledger A303): a VBlank pair whose grid point the clock has passed by service-call
// steps (not by a sleep) is raised at the next idle, at once, on the clock as it is: main makes
// GetSystemTick calls until the clock is past boundary 1 (4468531), then waits. Until round 101
// the pair went to the first boundary after the clock, boundary 2 (8937062), and boundary 1 was
// lost; with audio frames on the clock the sound thread's calls pass boundaries this way.
static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}

void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  uint64_t now = tick();
  while (now <= 4468531u) now = tick();               // about 16,700 calls of 268 ticks
  CHECK(vb_wait(vb_done) == 0);                       // the first pair, overdue
  CHECK(vb_count == 2);
  const uint64_t after = tick();
  CHECK(after > now && after < now + 8u * 268u);      // at once: not moved on to boundary 2
  CHECK(vb_wait(vb_done) == 0);                       // the second pair: boundary 2
  CHECK(tick() == 8937062u + 3u * 268u);              // the reader's 2 calls, this one
  PASS("clock_vblank_overdue");
  for (;;) vb_wait(vb_done);
}
