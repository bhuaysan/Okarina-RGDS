// title: usa
#include "dsp_test.h"

// The poll yield (runtime/guest/main.cpp poll_patch, runtime/hle/threads.cpp threads_poll_yield;
// ROADMAP D30 as amended in round 200). poll_yield.h puts a copy of the game's movie-thread loop
// back-edge at its address: `bhi 0x004946D8` at 0x00494BE4, which the loader patches. A thread of
// priority 0x34 spins there on a word without a service call while the main thread (0x30) sleeps,
// waits with a timeout and waits for the poller's exit:
//   (1) a 2 ms sleep ends, on the virtual clock, although the poller can always run
//   (2) a 1 ms timed wait on an event nobody signals times out the same way, and the poller has
//       passed again by then (the sleep's wake readied it as well)
//   (3) a ready thread of lower priority (0x38) runs while the poller yields: it sets a word
//   (4) with the DSP started, waits for audio frames end; the poller passes between two of them
//       (an audio frame readies it as well)
//   (5) the main thread releases the poller (the word 0); the poller leaves the loop and exits
// Without the patch or the yield's idle rule the first sleep never ends (the time limit kills the
// run); without the poller readied at an idle event (2) or (4) fails.
#include "poll_yield.h"

static uint64_t stacks[2][256];
static volatile uint32_t low_ran;

static uint32_t create(uint32_t priority, void (*entry)(uint32_t), uint32_t arg, uint64_t* stack_top,
                       uint32_t* handle) {
  struct Regs c = {{priority, (uint32_t)entry, arg, (uint32_t)stack_top, 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c);                                 // CreateThread, processor -2
  *handle = c.r[1];
  return c.r[0];
}
static void exit_thread(void) {                       // svc 0x09 ExitThread
  struct Regs x = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x09, &x);
  for (;;) {
  }
}
static void poller(uint32_t arg) {
  (void)arg;
  poll_loop(poll_word);                               // returns once poll_word[0] is 0 or 1
  exit_thread();
}
static void low(uint32_t arg) {
  (void)arg;
  low_ran = 1;
  exit_thread();
}
static uint64_t tick(void) {                          // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}

void test_main(void) {
  poll_word[0] = 2;
  uint32_t th = 0, tl = 0;
  CHECK(create(0x34, poller, 0, &stacks[0][256], &th) == 0);
  const uint64_t t0 = tick();
  struct Regs s = {{2000000, 0, 0, 0, 0, 0}};
  svc_call(0x0A, &s);                                 // (1) SleepThread 2 ms
  CHECK(tick() - t0 >= 268111856ull * 2 / 1000);
  struct Regs e = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x17, &e);                                 // CreateEvent, ONESHOT
  CHECK(e.r[0] == 0);
  uint32_t ev = e.r[1];
  uint32_t passes = poll_word[1];
  struct Regs w = {{1000000, (uint32_t)&ev, 1, 0, 0, 0}};
  svc_call(0x25, &w);                                 // (2) WaitSynchronizationN, 1 ms
  CHECK(w.r[0] == 0x09401BFEu);
  CHECK(poll_word[1] > passes);
  CHECK(create(0x38, low, 0, &stacks[1][256], &tl) == 0);
  struct Regs w2 = {{0xFFFFFFFFu, (uint32_t)&tl, 1, 0, 0xFFFFFFFFu, 0}};
  svc_call(0x25, &w2);                                // (3) the low thread's exit
  CHECK(w2.r[0] == 0 && low_ran == 1);
  uint32_t snd = 0;
  const uint32_t dsp = dsp_ready(&snd);
  dsp_write_pipe(dsp, 2, 0);                          // (4) the start-up write starts the DSP
  for (int k = 0; k < 3; ++k) {
    passes = poll_word[1];
    struct Regs a = {{0xFFFFFFFFu, (uint32_t)&snd, 1, 0, 0xFFFFFFFFu, 0}};
    svc_call(0x25, &a);                               // an audio frame signals the event
    CHECK(a.r[0] == 0);
    struct Regs c = {{snd, 0, 0, 0, 0, 0}};
    svc_call(0x19, &c);                               // ClearEvent: STICKY
    if (k > 0) CHECK(poll_word[1] > passes);
  }
  poll_word[0] = 0;                                   // (5) release the poller
  struct Regs w3 = {{0xFFFFFFFFu, (uint32_t)&th, 1, 0, 0xFFFFFFFFu, 0}};
  svc_call(0x25, &w3);
  CHECK(w3.r[0] == 0);
  PASS("poll_yield");
}
