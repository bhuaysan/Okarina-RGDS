#include "vblank_test.h"

// Falsify round 135 (ROADMAP D30, ledger A79): when no VBlank can be raised (flags bit 0 "skip
// PDC" set), the clock jumps to a timed wait's deadline and the grid points it passes go
// without a VBlank (round 154, D33: the one case left where the clock passes a grid point without
// its pair); they are not owed later. 50 ms (13405593 ticks) passes
// grid points 1-3; after "skip PDC" is cleared, a 1 ms wait ends before grid point 4 (17874124),
// so the reader sees no VBlank at all.
#define TIMEOUT 0x09401BFEu

static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}
static uint32_t wait_ns(uint32_t h, uint32_t ns) {    // one handle, any, with a timeout
  static uint32_t list[1];
  list[0] = h;
  struct Regs w = {{ns, (uint32_t)list, 1, 0, 0, 0}};
  svc_call(0x25, &w);
  return w.r[0];
}

void test_main(void) {
  vb_setup(1);
  const uint32_t e = gsp_new_event();                 // never signalled
  VB_QUEUE[3] = 1;                                    // skip PDC: no VBlank can be raised
  uint64_t a = tick();
  CHECK(a < 4468531u - 268u);
  CHECK(wait_ns(e, 50000000u) == TIMEOUT);
  CHECK(tick() == a + 268u + 13405593u + 268u);
  CHECK(VB_QUEUE[1] == 0);
  VB_QUEUE[3] = 0;
  CHECK(vb_start_reader() == 0);
  a = tick();
  CHECK(a + 268u + 268112u < 17874124u);
  CHECK(wait_ns(e, 1000000) == TIMEOUT);
  CHECK(vb_count == 0);                               // the passed grid points are not owed
  CHECK(tick() == a + 268u + 268112u + 268u);
  PASS("wait_timeout_skip");
}
