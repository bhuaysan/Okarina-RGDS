#include "vblank_test.h"

// Round 135 (ROADMAP D30): a thread that waits with a timeout does not hold VBlanks back, unlike
// a sleeper (A79): while main waits 50 ms, the VBlank pairs on the 60 Hz grid before its deadline
// are raised, each at its grid point, and the reader takes them; then the clock reaches the
// deadline and the wait times out. 50 ms is 13405592.8 ticks, 13405593 rounded up; grid point k
// is at ceil(k * 268111856 / 60): 4468531, 8937062, 13405593 (all before the deadline, which is
// 13405593 after the wait's own count), 17874124 (after it). With a sleeper as well, the pairs go
// on just the same (round 154, ROADMAP D33; until then a sleeper held them back, ledger A79):
// grid points 4, 5 and 6 (17874124, 22342655, 26811186) come before the second deadline.
#define TIMEOUT 0x09401BFEu
static uint64_t stack_sleeper[256];

static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}
static uint32_t wait_50ms(uint32_t event) {
  uint32_t h = event;
  struct Regs w = {{50000000u, (uint32_t)&h, 1, 0, 0, 0}};
  svc_call(0x25, &w);
  return w.r[0];
}
static void sleeper(uint32_t arg) {                    // 1 s, far past main's deadline
  (void)arg;
  for (;;) {
    struct Regs s = {{1000000000u, 0, 0, 0, 0, 0}};
    svc_call(0x0A, &s);
  }
}

void test_main(void) {
  vb_setup(1);
  CHECK(vb_start_reader() == 0);
  const uint32_t e = gsp_new_event();                 // never signalled
  uint64_t a = tick();
  CHECK(a < 4468531u - 268u);
  CHECK(wait_50ms(e) == TIMEOUT);
  CHECK(vb_count == 6);                               // three pairs, ids 0x2 and 0x3 each
  CHECK(vb_seen[0] == 2 && vb_seen[1] == 3 && vb_seen[4] == 2 && vb_seen[5] == 3);
  CHECK(tick() == a + 268u + 13405593u + 268u);       // woken at the deadline, by the clock
  // A sleeper does not hold the VBlanks back (D33): the next 50 ms raise three pairs too.
  struct Regs c = {{0x31, (uint32_t)sleeper, 0, (uint32_t)(stack_sleeper + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c);
  CHECK(c.r[0] == 0);
  a = tick();
  CHECK(wait_50ms(e) == TIMEOUT);                     // the sleeper runs first, then sleeps
  CHECK(vb_count == 12);
  CHECK(tick() == a + 268u + 13405593u + 268u);
  PASS("wait_timeout_vblank");
}
