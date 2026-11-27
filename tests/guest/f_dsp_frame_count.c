// frames: 1200
#include "dsp_test.h"
#include "vblank_test.h"

// Round 101 (ledger A301), the counterpart of f_dsp_frame for the two orders it does not pin:
//  - a tie: audio frame 4091 and VBlank pair 1200 fall due at the same tick, 5362237120
//    (20 s: 4091 x 160 / 32728 = 1200 / 60, the first tie of the two grids). The pair goes
//    first: when main runs after pair 1200, the sound thread has seen 4090 frames, not 4091;
//  - an overdue frame: by then the clock has passed frame 4091's time, so it is raised at the
//    next idle, at once: the clock neither moves back nor on to another grid point.
// --frames 1200 ends the run where pair 1201 would be raised, after 4094 audio frames
// (tests/run.sh checks "dsp: 4094 audio frames"). The counts by the formulas of f_dsp_frame.
static uint32_t snd_event, snd_done;
static volatile uint32_t snd_frames;
static volatile uint64_t snd_tick;
static uint64_t snd_stack[256];

static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}
static void snd_thread(uint32_t arg) {
  (void)arg;
  for (;;) {
    vb_wait(snd_event);
    struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
    svc_call(0x19, &c);                               // ClearEvent: STICKY
    snd_tick = tick();
    snd_frames = snd_frames + 1;
    if (snd_frames == 4091) {
      struct Regs s = {{snd_done, 0, 0, 0, 0, 0}};
      svc_call(0x18, &s);                             // SignalEvent: main looks
    }
  }
}

void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  snd_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  const uint32_t dsp = dsp_ready(&snd_event);
  dsp_write_pipe(dsp, 2, 0);
  dsp_set_semaphore(dsp, 0x4000);
  CHECK(vb_wait(snd_event) == 0);
  struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
  svc_call(0x19, &c);
  struct Regs t = {{0x18, (uint32_t)snd_thread, 0, (uint32_t)(snd_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &t);
  CHECK(t.r[0] == 0);
  for (uint32_t j = 1; j <= 1200; ++j) CHECK(vb_wait(vb_done) == 0);
  const uint64_t pair = 5362237120ull;                // VBlank pair 1200 = audio frame 4091
  const uint64_t now = tick();
  CHECK(now > pair && now < pair + 8u * 268u);        // main runs right after pair 1200
  CHECK(snd_frames == 4090);                          // the tie went to the pair
  CHECK(vb_wait(snd_done) == 0);                      // the next idle: frame 4091, overdue
  CHECK(snd_tick > now && snd_tick < now + 8u * 268u);   // raised at once
  PASS("dsp_frame_count");
  for (;;) vb_wait(vb_done);                          // frames 4092-4094, then END
}
