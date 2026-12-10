// title: usa
#include "dsp_test.h"
#include "state_test.h"

// The poll yield's idle rule at an audio frame that wakes no thread while no VBlank can come
// (runtime/hle/threads.cpp idle_audio with "alone"; ROADMAP D30 as amended in round 200): "the
// stuck stops are not raised while a poller is parked". As t_poll_yield_vblank, two pollers of
// priority 0x34 on poll_yield.h's copy of the game's loop: A polls w[0] (2: it never leaves) and
// counts its passes in w[1], from 0xFFFFFFFE; B polls w[1] and leaves the loop once A's count
// has wrapped to 0, then signals the event the main thread (0x30) waits for without a timeout.
// GSP is not set up (no VBlank pair can be raised); the DSP is started, and its event is
// registered but nobody waits for it: the only events are audio frames, and the first one wakes
// no thread. Without the poller exception in that stop the run ends with "guest: STOP no guest
// thread can run: every one is waiting or has ended" at the first audio frame.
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
  uint32_t snd = 0;
  const uint32_t dsp = dsp_ready(&snd);
  dsp_write_pipe(dsp, 2, 0);                          // the start-up write starts the DSP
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
  PASS("poll_yield_audio");
}
