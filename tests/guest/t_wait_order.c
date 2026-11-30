#include "transfer_test.h"
#include "dsp_test.h"
// Round 140 (item 98; ROADMAP D9, D23, D30): the order in which hand_over delivers the events
// of a timed wait, the untimed branch's order being the reference. Main waits, and
// nothing else is ready; the events: GX completions (pending), the VBlank (relay thread rd, 0x2F),
// an audio frame (sound thread snd, 0x18) and the timeout (main, 0x30). Audio frame k is at
// ceil(k * 268111856 * 20 / 4091) ticks (1310740, 2621480, ...), VBlank k at
// ceil(k * 268111856 / 60) (4468531, ...); every service call adds 268 ticks before its
// handler runs, and a timed wait's deadline is its call's clock + ceil(ns * 268111856 / 1e9).
// The nanosecond counts below give the deadlines (2) 2621480 and (3) 4468531 from the clocks
// the CHECKs state (computed once; a change of the steps in this program moves them).
// (1) GX completions pending, audio frame 1 overdue (passed by main's own steps): the
//     completions come first, as without a timeout; the audio frame follows.
// (2) Tie audio frame / timeout at one tick: the timeout first.
// (3) Tie VBlank / timeout at one tick: the VBlank first.
// (4) Tie VBlank / audio frame at one tick (20 s: frame 4091 and VBlank 1200): the VBlank first.
#define TIMEOUT 0x09401BFEu
#define T20 5362237120ull                              // 20 s
static volatile uint32_t seq, r_order, s_order, s_n, r_armed, s_at_4091, r_at_armed, r_20;
static uint32_t snd_event, main_event;
static uint64_t snd_stack[256], rd_stack[256];
static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}
static uint32_t wait_ns(uint32_t h, uint32_t ns) {    // one handle, any, with a timeout
  static uint32_t list[1];
  list[0] = h;
  struct Regs w = {{ns, (uint32_t)list, 1, 0, 0, 0}};
  svc_call(0x25, &w);
  return w.r[0];
}
static void rd(uint32_t arg) {
  (void)arg;
  for (;;) {
    vb_wait(vb_relay);
    VB_QUEUE[0] = (uint8_t)((VB_QUEUE[0] + VB_QUEUE[1]) % 0x34);   // takes every queued id
    VB_QUEUE[1] = 0;
    if (r_order == 0) r_order = ++seq;
    if (r_armed != 0 && r_at_armed == 0) r_at_armed = ++seq;
    const uint64_t now = tick();                       // the VBlank at 20 s (4)
    if (now >= T20 && now < T20 + 3000u && r_20 == 0) r_20 = ++seq;
  }
}
static void snd(uint32_t arg) {
  (void)arg;
  for (;;) {
    uint32_t h = snd_event;
    struct Regs w = {{0xFFFFFFFFu, (uint32_t)&h, 1, 0, 0xFFFFFFFFu, 0}};
    svc_call(0x25, &w);
    struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
    svc_call(0x19, &c);
    s_n = s_n + 1;
    if (s_n == 4091) s_at_4091 = ++seq;
    if (s_order == 0) {
      s_order = ++seq;
      struct Regs s = {{main_event, 0, 0, 0, 0, 0}};
      svc_call(0x18, &s);
    }
  }
}
void test_main(void) {
  dt_setup(1);
  struct Regs c1 = {{0x2F, (uint32_t)rd, 0, (uint32_t)(rd_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c1);
  const uint32_t dsp = dsp_ready(&snd_event);
  dsp_write_pipe(dsp, 2, 0);
  struct Regs c2 = {{0x18, (uint32_t)snd, 0, (uint32_t)(snd_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c2);
  main_event = gsp_new_event();
  struct Regs sl = {{1000000u, 0, 0, 0, 0, 0}};
  svc_call(0x0A, &sl);                                // an idle: the audio grid is on, frame 1 next
  CHECK(s_order == 0 && tick() < 1310740u);
  // (1)
  dt_entry(GSP_QUEUE[0], DT_VRAM, DT_LINEAR, DT_DIM(64, 16), DT_DIM(64, 16), 0x0000);
  GSP_QUEUE[1] = 1;
  CHECK(gsp_trigger(dt_gsp) == 0);
  while (tick() < 1310740u + 2000u) {}
  CHECK(tick() < 4468531u);
  CHECK(wait_ns(main_event, 1000000u) == 0);          // the sound thread's signal, after its frame
  CHECK(s_order != 0);
  CHECK(r_order != 0);
  CHECK(r_order < s_order);                           // the completion before the audio frame
  uint64_t a = tick();
  CHECK(a == 1314920u);
  static uint32_t never;                               // an event nobody signals
  struct Regs ce = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x17, &ce);
  never = ce.r[1];
  CHECK(wait_ns(never, 4871188u) == TIMEOUT);          // ends at tick 2621480 exactly
  CHECK(s_n == 1);                                     // the timeout, not frame 2
  CHECK(tick() == 2621480u + 268u);
  // (3)
  a = tick();
  CHECK(a == 2622016u);
  r_armed = 1;
  CHECK(wait_ns(never, 6886104u) == TIMEOUT);               // ends at tick 4468531 exactly
  CHECK(r_at_armed != 0);                              // the VBlank came first
  CHECK(tick() > 4468531u && tick() < 4468531u + 2000u);
  // (4) a sleep to 19.97 s raises the audio frames and the VBlank pairs due on the way, each on
  // its grid point (round 154, ROADMAP D33); then frame 4091 and VBlank 1200 are both due at 20 s
  // exactly.
  struct Regs sl2 = {{2790130816u, 4u, 0, 0, 0, 0}};
  svc_call(0x0A, &sl2);
  CHECK(tick() < T20 - 268112u && s_n > 4000u && s_n < 4090u);
  CHECK(wait_ns(never, 100000000u) == TIMEOUT);
  CHECK(s_at_4091 != 0 && r_20 != 0);
  CHECK(r_20 < s_at_4091);                             // the VBlank before the audio frame
  PASS("wait_order");
}
