#include "vblank_test.h"

// Falsify round 135 (ROADMAP D30). Two things t_wait_timeout and t_wait_timeout_vblank leave open:
// (1) A wait that timed out is over: the thread is no longer a waiter of the object. A signal
//     after the timeout leaves a ONESHOT event signalled (nobody consumes it), so the next wait
//     on it returns at once with index 0, and the signal does not mark the running thread ready.
// (2) While a timed wait is pending, the VBlank pairs before its deadline are raised even when
//     nobody waits for the relay event (no reader here): the stuck stops of idle_vblank (A70)
//     do not apply, the pairs stay in the queue, and the wait times out at its deadline.
//     50 ms is 13405593 ticks; grid points 4468531, 8937062, 13405593 come before the deadline.
#define TIMEOUT 0x09401BFEu

static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}
static struct Regs wait1(uint32_t h, uint32_t ns_lo, uint32_t ns_hi) {   // one handle, any
  static uint32_t list[1];
  list[0] = h;
  struct Regs w = {{ns_lo, (uint32_t)list, 1, 0, ns_hi, 0}};
  svc_call(0x25, &w);
  return w;
}

void test_main(void) {
  vb_setup(1);                                        // relay event registered, no reader
  const uint32_t e = gsp_new_event();                 // ONESHOT
  // (2) first: the clock is still before grid point 1.
  uint64_t a = tick();
  CHECK(a < 4468531u - 268u);
  struct Regs w = wait1(e, 50000000u, 0);
  CHECK(w.r[0] == TIMEOUT);
  CHECK(VB_QUEUE[1] == 6);                            // three pairs, nobody took them
  CHECK(VB_QUEUE[0xC + 0] == 2 && VB_QUEUE[0xC + 1] == 3 && VB_QUEUE[0xC + 5] == 3);
  CHECK(tick() == a + 268u + 13405593u + 268u);
  // (1): the timed-out wait left e's waiters; signal it now.
  w = wait1(e, 1000000, 0);
  CHECK(w.r[0] == TIMEOUT);
  struct Regs s = {{e, 0, 0, 0, 0, 0}};
  svc_call(0x18, &s);                                 // SignalEvent
  CHECK(s.r[0] == 0);
  w = wait1(e, 0, 0);                                 // timeout 0: only an already signalled e
  CHECK(w.r[0] == 0 && w.r[1] == 0);
  w = wait1(e, 0, 0);                                 // ONESHOT: consumed by the wait above
  CHECK(w.r[0] == TIMEOUT);
  PASS("wait_timeout_stale");
}
