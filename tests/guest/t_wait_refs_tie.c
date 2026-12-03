#include "vblank_test.h"

// A timed wait whose own deadline and the signal that ends it fall on one tick: main waits on
// [never, the VBlank relay event] with a deadline exactly at VBlank grid point 1 (4468531;
// ceil(k * 268111856 / 60)), and nothing else can run. The VBlank goes before a wake time at one
// tick (t_wait_order (3)), so the relay event ends the wait: r0 0, r1 1 - never the timeout, and
// never both (runtime/hle/threads.cpp: the waker ends the wait, finish_wait, and clears its
// timeout). The deadline is the wait call's clock plus ceil(ns * 268111856 / 1e9) (svc_sync.cpp,
// D30); ns is found here by a search on products, as this runtime has no division.
#define TIMEOUT 0x09401BFEu
#define K 268111856ull

static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}
// The smallest ns whose timeout is d ticks: ceil(ns * K / 1e9) == d, i.e. ns * K > (d - 1) * 1e9.
static uint32_t ns_for_ticks(uint64_t d) {
  const uint64_t floor = (d - 1) * 1000000000ull;
  uint32_t lo = 0, hi = 0x7FFFFFFFu;                   // hi satisfies it for any d here
  while (lo < hi) {
    const uint32_t mid = lo + ((hi - lo) >> 1);
    if ((uint64_t)mid * K > floor) hi = mid;
    else lo = mid + 1;
  }
  return lo;
}

void test_main(void) {
  vb_setup(1);
  const uint32_t never = gsp_new_event();
  static uint32_t list[2];
  list[0] = never;
  list[1] = vb_relay;
  const uint64_t a = tick();
  CHECK(a < 4468531u - 268u - 1000u);
  const uint32_t ns = ns_for_ticks(4468531u - (a + 268u));   // the wait call's own step: +268
  struct Regs w = {{ns, (uint32_t)list, 2, 0, 0, 0}};
  svc_call(0x25, &w);
  CHECK(tick() == 4468531u + 268u);                    // woken at the grid point (its deadline)
  CHECK(w.r[0] == 0 && w.r[1] == 1);                   // by the VBlank, not by the timeout
  // The wait is over once: the next timed wait on never times out at its own deadline, and the
  // relay event is still an event (its references: GSP's, the handle's).
  const uint64_t b = tick();
  list[1] = never;
  struct Regs v = {{1000000u, (uint32_t)list, 1, 0, 0, 0}};
  svc_call(0x25, &v);
  CHECK(v.r[0] == TIMEOUT && v.r[1] == (uint32_t)list);
  CHECK(tick() < 2u * 4468531u && tick() > b + 268112u);
  struct Regs s = {{vb_relay, 0, 0, 0, 0, 0}};
  svc_call(0x19, &s);                                 // ClearEvent
  CHECK(s.r[0] == 0);
  PASS("wait_refs_tie");
}
