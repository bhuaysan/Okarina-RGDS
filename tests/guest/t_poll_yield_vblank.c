// title: usa
#include "state_test.h"

// The poll yield's idle rule at a VBlank pair that wakes no thread (runtime/hle/threads.cpp
// idle_vblank_rest; ROADMAP D30 as amended in round 200): "the stuck stops are not raised while
// a poller is parked". Two pollers of priority 0x34 on poll_yield.h's copy of the game's loop:
// A polls w[0] (2: it never leaves) and counts its passes in w[1], which starts at 0xFFFFFFFE;
// B polls w[1] (its own passes go to w[2]), so B leaves the loop once A's count has wrapped to 0,
// at A's second pass. The main thread (0x30) waits without a timeout for the event B signals
// then. GSP's relay event is registered, but no thread waits for it and the DSP is not started:
// the only events are VBlank pairs, and the first one wakes no thread. Before it, both pollers
// are parked; after it they are ready again, A passes, B leaves and signals.
// Without the poller exception in that stop the run ends with "guest: STOP no guest thread can
// run: every one is waiting or has ended" at the first pair.
#include "poll_yield.h"

static volatile uint32_t w[3];
static uint32_t done;
static uint64_t stacks[2][256];

static void poller_a(uint32_t arg) {
  (void)arg;
  poll_loop(w);                                       // never returns: w[0] stays 2
}
static void poller_b(uint32_t arg) {
  (void)arg;
  poll_loop(w + 1);                                   // returns once A's count is 0 or 1
  st_signal(done);
  st_exit_thread();
}

void test_main(void) {
  (void)poll_word;
  vb_setup(1);
  struct Regs e = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x17, &e);                                 // CreateEvent, ONESHOT
  CHECK(e.r[0] == 0);
  done = e.r[1];
  w[0] = 2;
  w[1] = 0xFFFFFFFEu;
  st_create(poller_a, 0x34, 0, &stacks[0][256]);
  st_create(poller_b, 0x34, 0, &stacks[1][256]);
  CHECK(vb_wait(done) == 0);                          // no timeout: only B can end it
  CHECK(w[1] <= 1 && w[2] >= 2);                      // A wrapped; B passed before and after
  CHECK(VB_QUEUE[1] != 0);                            // a VBlank pair came while both were parked
  PASS("poll_yield_vblank");
}
