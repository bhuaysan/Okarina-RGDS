#include "transfer_test.h"
#include "dsp_test.h"
// Falsifier round 140 (ROADMAP D23, D30; t_wait_order): in hand_over's timed branch, with no GX
// completions pending, events go in clock order. Main waits with a timeout past VBlank 1
// (tick 4468531), and audio frames 1-3 (ticks 1310740, 2621480, 3932220) come before it, so the
// sound thread runs three frames before the relay thread sees the VBlank. A timed branch that
// raises the VBlank whenever it is no later than the timeout, ignoring the audio frame, raises it
// first.
#define TIMEOUT 0x09401BFEu
static volatile uint32_t seq, s_n, s_first, r_first, s_n_at_r;
static uint32_t snd_event;
static uint64_t snd_stack[256], rd_stack[256];
static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}
static void rd(uint32_t arg) {
  (void)arg;
  for (;;) {
    vb_wait(vb_relay);
    if (r_first == 0) {
      r_first = ++seq;
      s_n_at_r = s_n;
    }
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
    if (s_first == 0) s_first = ++seq;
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
  struct Regs ce = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x17, &ce);                                 // an event nobody signals
  static uint32_t list[1];
  list[0] = ce.r[1];
  CHECK(s_first == 0 && r_first == 0 && tick() < 1310740u);
  const uint64_t a = tick();
  struct Regs w = {{20000000u, (uint32_t)list, 1, 0, 0, 0}};   // 20 ms: past VBlank 1
  svc_call(0x25, &w);
  CHECK(w.r[0] == TIMEOUT);
  const uint64_t b = tick();                           // the deadline: about a + 5362237
  CHECK(b > a + 5362237u && b < a + 5362237u + 3000u && b > 4468531u);
  CHECK(s_first != 0 && r_first != 0);
  CHECK(s_first < r_first);                            // audio frame 1 before VBlank 1
  CHECK(s_n_at_r == 3);                                // frames 1-3, then the VBlank
  PASS("wait_order_grid");
}
