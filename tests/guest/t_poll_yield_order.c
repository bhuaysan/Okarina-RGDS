// title: usa
#include "state_test.h"

// The order after an idle event (runtime/hle/threads.cpp ready_pollers; ROADMAP D30 as amended
// in round 200): the poller is ready again "behind the woken threads by seq", so a thread of the
// poller's own priority that the event woke runs first. The poller P (0x34, poll_yield.h's copy
// of the game's loop on poll_word, which stays 2) is made before W (0x34): P passes once and
// parks; W sleeps 1 ms; with P parked and the main thread (0x30) waiting for W's exit, the clock
// jumps to W's wake time, which readies W and then P. W runs first and sees P's single pass;
// with P's seq left as it was when it parked, P would pass again first and W would see 2.
// W then sets the word to 0 (P leaves the loop at its next pass) and exits.
#include "poll_yield.h"

static uint64_t stacks[2][256];
static volatile uint32_t seen;

static void poller(uint32_t arg) {
  (void)arg;
  poll_loop(poll_word);
  st_exit_thread();
}
static void woken(uint32_t arg) {
  (void)arg;
  struct Regs s = {{1000000, 0, 0, 0, 0, 0}};
  svc_call(0x0A, &s);                                 // SleepThread 1 ms
  seen = poll_word[1];
  poll_word[0] = 0;
  st_exit_thread();
}

void test_main(void) {
  poll_word[0] = 2;
  st_create(poller, 0x34, 0, &stacks[0][256]);
  const uint32_t tw = st_create(woken, 0x34, 0, &stacks[1][256]);
  CHECK(vb_wait(tw) == 0);                            // W's exit
  CHECK(seen == 1);
  PASS("poll_yield_order");
}
