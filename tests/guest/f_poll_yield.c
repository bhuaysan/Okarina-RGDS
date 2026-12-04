// frames: 12
#include "state_test.h"

// The poll yield across VBlank pairs and savestates (runtime/guest/main.cpp poll_patch,
// runtime/hle/threads.cpp threads_poll_yield, docs/savestate.md): as the game's movie thread, a
// poller of priority 0x34 spins on poll_yield.h's copy of the loop (it never ends here), while the
// main thread (0x30) waits for each VBlank pair and, after an odd frame, sleeps 3 ms, as the
// game's main thread waits and sleeps while the movie thread polls. After an even frame it only
// waits for the next pair: the poller must still have passed again by then (a VBlank pair readies
// a poller as any idle event does). Each frame prints the clock, the pairs and the poller's
// passes so far: the passes are the yields (one per idle event the poller waited for), so their
// count is the rule's, and tests/guest/state_services.sh saves at each pair - the poller parked in
// its yield - and wants the loaded run to print what the uninterrupted one does. --frames 12 ends
// it.
#include "poll_yield.h"

static uint64_t poll_stack[256];

static void poller(uint32_t arg) {
  (void)arg;
  poll_loop(poll_word);
  st_exit_thread();
}

void test_main(void) {
  vb_setup(1);
  poll_word[0] = 2;
  st_create(poller, 0x34, 0, poll_stack + 256);
  uint32_t frame = 0, passes = 0, unpassed = 1;
  for (;;) {
    CHECK(vb_wait(vb_relay) == 0);
    const uint32_t pairs = st_drain();
    if (pairs == 0) continue;
    frame += pairs;
    CHECK(poll_word[1] > passes);                     // it ran since the last frame, slept or not
    passes = poll_word[1];
    if (frame % 2 == 1) {
      struct Regs s = {{3000000, 0, 0, 0, 0, 0}};
      svc_call(0x0A, &s);                             // SleepThread 3 ms
    }
    st_report("frame", frame, passes, 0);
    if (frame >= 4 && unpassed) {                     // two frames with and without the sleep
      unpassed = 0;
      PASS("poll_yield");
    }
  }
}
