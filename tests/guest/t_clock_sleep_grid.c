#include "dsp_test.h"
#include "vblank_test.h"

// Round 154 (ROADMAP D33): the virtual clock never passes a VBlank grid point without raising
// its pair. When no thread can run, the clock moves to the earliest of the next grid point, the
// next audio frame and the earliest wake time; a sleep or a timed wait across k grid points
// raises k pairs, each on its own grid point, and the sleeper still wakes at its own time.
// Until round 154 a sleeper held the VBlanks back (ledger A79, A303): the pairs it passed were
// lost, and the game saw fewer VBlanks per audio frame than 60 / 204.55.
// Grid point k is at ceil(k * 268111856 / 60): 4468531, 8937062, 13405593, 17874124, 22342655,
// 26811186, 31279717, 35748248; audio frame k at ceil(k * 268111856 * 20 / 4091) (1310740,
// 2621480, ...; none falls within 60,000 ticks before one of those grid points). Every service
// call adds 268 ticks before its handler runs (A80). 20 ms is 5362238 ticks, 50 ms 13405593,
// 2 ms 536224, 1 ms 268112 (rounded up). The reader (0x2F) reads the clock first thing after
// each wake-up: grid point + 268. At 20 s (5362237120 ticks) VBlank pair 1200 and audio frame
// 4091 fall due at the same tick, the first meeting of the two grids: by count 1200 : 4091 =
// 60 : 204.55.
#define TIMEOUT 0x09401BFEu
#define T20 5362237120ull
static const uint32_t kGrid[7] = {4468531u,  8937062u,  13405593u, 17874124u,
                                  22342655u, 26811186u, 31279717u};
static volatile uint32_t pairs, wakes, snd_frames;
static volatile uint64_t at[8];
static uint32_t snd_event;
static uint64_t rd_stack[256], snd_stack[256];

static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}
static void sleep_ns(uint32_t ns) {
  struct Regs s = {{ns, 0, 0, 0, 0, 0}};
  svc_call(0x0A, &s);
}
static void rd(uint32_t arg) {                         // takes the queue's ids, counts the pairs
  (void)arg;
  for (;;) {
    vb_wait(vb_relay);
    const uint64_t now = tick();
    if (wakes < 8) at[wakes] = now;
    wakes = wakes + 1;
    while (VB_QUEUE[1] != 0) {
      if (VB_QUEUE[0xC + VB_QUEUE[0]] == 3) pairs = pairs + 1;   // PDC1 ends a pair
      VB_QUEUE[0] = (uint8_t)(VB_QUEUE[0] + 1 == 0x34 ? 0 : VB_QUEUE[0] + 1);
      VB_QUEUE[1] = (uint8_t)(VB_QUEUE[1] - 1);
    }
  }
}
static void snd(uint32_t arg) {                        // the game's sound thread, in small
  (void)arg;
  for (;;) {
    vb_wait(snd_event);
    struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
    svc_call(0x19, &c);                               // ClearEvent: STICKY
    snd_frames = snd_frames + 1;
  }
}

void test_main(void) {
  vb_setup(1);
  struct Regs c1 = {{0x2F, (uint32_t)rd, 0, (uint32_t)(rd_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c1);
  CHECK(c1.r[0] == 0);
  const uint32_t dsp = dsp_ready(&snd_event);
  dsp_write_pipe(dsp, 2, 0);
  dsp_set_semaphore(dsp, 0x4000);                     // the start-up's signal
  struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
  svc_call(0x19, &c);                                 // cleared: the sound thread waits for frame 1
  struct Regs c2 = {{0x18, (uint32_t)snd, 0, (uint32_t)(snd_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c2);
  CHECK(c2.r[0] == 0 && snd_frames == 0);
  // k = 1: 20 ms from below grid point 1 wakes between grid points 1 and 2.
  uint64_t a = tick();
  CHECK(a + 268u < kGrid[0]);
  sleep_ns(20000000u);
  CHECK(tick() == a + 268u + 5362238u + 268u);        // at its own time
  CHECK(pairs == 1 && wakes == 1 && at[0] == kGrid[0] + 268u);
  // k = 3: 50 ms from there wakes between grid points 4 and 5.
  a = tick();
  CHECK(a + 268u + 13405593u > kGrid[3] && a + 268u + 13405593u < kGrid[4]);
  sleep_ns(50000000u);
  CHECK(tick() == a + 268u + 13405593u + 268u);
  CHECK(pairs == 4 && wakes == 4);
  for (uint32_t k = 1; k < 4; ++k) CHECK(at[k] == kGrid[k] + 268u);
  // A timed wait across grid points 5, 6 and 7 (D30): the same.
  struct Regs ce = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x17, &ce);                                // an event nobody signals
  uint32_t h = ce.r[1];
  a = tick();
  CHECK(a + 268u + 13405593u > kGrid[6] && a + 268u + 13405593u < 35748248u);
  struct Regs w = {{50000000u, (uint32_t)&h, 1, 0, 0, 0}};
  svc_call(0x25, &w);
  CHECK(w.r[0] == TIMEOUT);
  CHECK(tick() == a + 268u + 13405593u + 268u);
  CHECK(pairs == 7 && wakes == 7);
  for (uint32_t k = 4; k < 7; ++k) CHECK(at[k] == kGrid[k] + 268u);
  // 20 s of sleeps, 2 ms each, then 1 ms: the clock ends past 20 s and before audio frame 4092
  // (T20 + 1310740) and VBlank pair 1201. Every pair and every audio frame up to 20 s came.
  while (tick() <= T20) sleep_ns(2000000u);
  sleep_ns(1000000u);
  const uint64_t end = tick();
  CHECK(end > T20 && end < T20 + 1310740u);
  CHECK(pairs == 1200);
  CHECK(snd_frames == 4091);
  PASS("clock_sleep_grid");
}
