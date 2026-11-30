#include "dsp_test.h"
#include "vblank_test.h"

// Falsify round 154 (ROADMAP D33, hand_over): the clock moves to the earliest of the next VBlank
// grid point, the next audio frame and the earliest wake time of every sleeper and timed waiter.
// (1) Two sleepers: the earlier wake time comes first, at its own tick. (2) A sleeper and a timed
// waiter: the sleeper's earlier wake time comes first. (3) No VBlank possible (no relay event):
// a sleep that ends exactly on a grid point passes it without a pair, and that pair is not owed
// once the relay event exists. (4) A sleep that ends exactly on a grid point while a VBlank can
// be raised: the VBlank goes first, the reader (0x2F) runs before the sleeper (0x30). (5) A sleep
// that ends exactly on an audio frame: the wake time goes first, the sleeper reads its own tick
// before the sound thread (0x18) runs. Every service call adds 268 ticks before its handler runs
// (A80); a sleep of n ns ends at its call's tick + ceil(n * 268111856 / 1e9). Grid point k is at
// ceil(k * 268111856 / 60), audio frame k at ceil(k * 268111856 * 20 / 4091). 10 ms is 2681119
// ticks, 30 ms 8043356.
#define TIMEOUT 0x09401BFEu
#define R 268111856ull
static volatile uint32_t seq, r_seq, r_wakes, s_seq, s_frames, s_armed;
static volatile uint64_t r_at, b_from[2], b_at[2];
static uint32_t never, snd_event;
static uint64_t rd_stack[256], snd_stack[256], b_stack[2][256];

static uint64_t udiv(uint64_t n, uint64_t d) {         // n / d without a library call
  uint64_t q = 0, r = 0;
  for (int i = 63; i >= 0; --i) {
    r = (r << 1) | ((n >> i) & 1);
    if (r >= d) {
      r -= d;
      q |= 1ull << i;
    }
  }
  return q;
}
static uint64_t ticks_ns(uint64_t ns) { return udiv(ns * R + 999999999u, 1000000000u); }
static uint32_t ns_for(uint64_t d) {                   // the n whose sleep lasts exactly d ticks
  const uint32_t ns = (uint32_t)udiv(d * 1000000000u, R);
  CHECK(ns != 0 && ticks_ns(ns) == d);
  return ns;
}
static uint64_t grid_after(uint64_t now) {             // the first grid point after now
  const uint64_t k = udiv(now * 60u, R) + 1;
  return udiv(k * R + 59u, 60u);
}
static uint64_t audio_after(uint64_t now) {            // the first audio frame after now
  const uint64_t k = udiv(now * 4091u, R * 20u) + 1;
  return udiv(k * R * 20u + 4090u, 4091u);
}
static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}
static void sleep_ns(uint32_t ns) {
  struct Regs s = {{ns, 0, 0, 0, 0, 0}};
  svc_call(0x0A, &s);
}
static void sleeper(uint32_t i) {                      // sleeps 10 ms once, then waits forever
  b_from[i] = tick();
  sleep_ns(10000000u);
  b_at[i] = tick();
  vb_wait(never);
}
static void start(void (*f)(uint32_t), uint32_t arg, uint32_t prio, uint64_t* stack) {
  struct Regs c = {{prio, (uint32_t)f, arg, (uint32_t)(stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c);
  CHECK(c.r[0] == 0);
}
static void rd(uint32_t arg) {                         // the interrupt thread: order, then ids
  (void)arg;
  for (;;) {
    vb_wait(vb_relay);
    r_seq = ++seq;
    const uint64_t now = tick();
    if (r_wakes == 0) r_at = now;
    r_wakes = r_wakes + 1;
    VB_QUEUE[0] = (uint8_t)((VB_QUEUE[0] + VB_QUEUE[1]) % 0x34);   // takes every queued id
    VB_QUEUE[1] = 0;
  }
}
static void snd(uint32_t arg) {                        // the sound thread: order of the armed frame
  (void)arg;
  for (;;) {
    vb_wait(snd_event);
    if (s_armed != 0 && s_seq == 0) s_seq = ++seq;
    s_frames = s_frames + 1;
    struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
    svc_call(0x19, &c);                               // ClearEvent: STICKY
  }
}

void test_main(void) {
  struct Regs ce = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x17, &ce);                                // an event nobody signals
  never = ce.r[1];
  // (1) main sleeps 30 ms; the sleeper (0x31) then sleeps 10 ms: it wakes first, at its own tick.
  start(sleeper, 0, 0x31, b_stack[0]);
  uint64_t a = tick();
  sleep_ns(30000000u);
  CHECK(tick() == a + 268u + 8043356u + 268u);
  CHECK(b_at[0] == b_from[0] + 268u + 2681119u + 268u);
  // (2) main waits 30 ms with a timeout; the sleeper's 10 ms end first, at its own tick.
  start(sleeper, 1, 0x31, b_stack[1]);
  a = tick();
  uint32_t h = never;
  struct Regs w = {{30000000u, (uint32_t)&h, 1, 0, 0, 0}};
  svc_call(0x25, &w);
  CHECK(w.r[0] == TIMEOUT);
  CHECK(tick() == a + 268u + 8043356u + 268u);
  CHECK(b_at[1] == b_from[1] + 268u + 2681119u + 268u);
  // (3) no relay event yet: a sleep to exactly the next grid point passes it without a pair.
  a = tick();
  const uint64_t g3 = grid_after(a + 268u);
  sleep_ns(ns_for(g3 - (a + 268u)));
  CHECK(tick() == g3 + 268u);
  vb_setup(1);
  start(rd, 0, 0x2F, rd_stack);
  CHECK(r_wakes == 0);
  // (4) a sleep to exactly the next grid point with the relay event: the pair goes first.
  a = tick();
  const uint64_t g4 = grid_after(a + 268u);
  CHECK(grid_after(g3) == g4);                        // no grid point between (3) and here
  sleep_ns(ns_for(g4 - (a + 268u)));
  const uint32_t m4 = ++seq;
  const uint64_t t4 = tick();
  CHECK(r_wakes == 1 && r_at == g4 + 268u);           // (3)'s grid point was not owed
  CHECK(r_seq < m4 && t4 > g4 + 268u);                // the VBlank before the wake time
  // (5) the DSP runs; a sleep to exactly the next audio frame: the wake time goes first.
  const uint32_t dsp = dsp_ready(&snd_event);
  dsp_write_pipe(dsp, 2, 0);
  dsp_set_semaphore(dsp, 0x4000);                     // the start-up's signal
  struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
  svc_call(0x19, &c);
  start(snd, 0, 0x18, snd_stack);
  CHECK(s_frames == 0);
  s_armed = 1;
  a = tick();
  const uint64_t a5 = audio_after(a + 268u);
  CHECK(a5 != grid_after(a + 268u));                  // grids meet only at whole 20 s
  sleep_ns(ns_for(a5 - (a + 268u)));
  const uint32_t m5 = ++seq;
  CHECK(s_seq == 0);                                  // the sound thread has not run yet
  CHECK(tick() == a5 + 268u);                         // at its own tick
  sleep_ns(1000000u);
  CHECK(s_seq != 0 && m5 < s_seq && s_frames >= 1);
  PASS("clock_wake_order");
}
