// frames: 6
#include "dsp_test.h"
#include "vblank_test.h"

// Round 055: when no guest thread can run, the VBlank pair is queued and, after it, the event
// the game registered with dsp::DSP for interrupt 2, channel 2 is signalled: the audio frame
// (the owner's rule D9, ledger A78). A sound thread like the game's (priority 0x18, waits for
// the event, clears it, 0x00489A0C-0x00489B48) wakes main once per frame; the reader takes the
// pair. The program never ends by itself: --frames 6 ends it at the first idle after the
// sixth pair, with "guest: END after 6 frames" and exit 4.
static uint32_t snd_event, snd_done;
static volatile uint32_t snd_frames, snd_queued[4];
static uint64_t snd_stack[256];

static void snd_thread(uint32_t arg) {
  (void)arg;
  for (;;) {
    vb_wait(snd_event);
    struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
    svc_call(0x19, &c);                               // ClearEvent: STICKY
    if (snd_frames < 4) snd_queued[snd_frames] = VB_QUEUE[1];
    snd_frames = snd_frames + 1;
    struct Regs s = {{snd_done, 0, 0, 0, 0, 0}};
    svc_call(0x18, &s);                               // SignalEvent: main runs
  }
}

void test_main(void) {
  vb_setup(1);
  CHECK(vb_start_reader() == 0);
  const uint32_t dsp = dsp_ready(&snd_event);
  dsp_write_pipe(dsp, 2, 0);                          // the start-up write starts the DSP
  dsp_set_semaphore(dsp, 0x4000);                     // signals the event once (A59)
  CHECK(vb_wait(snd_event) == 0);
  struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
  svc_call(0x19, &c);                                 // ClearEvent
  snd_done = gsp_new_event();
  struct Regs t = {{0x18, (uint32_t)snd_thread, 0, (uint32_t)(snd_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &t);                                 // CreateThread, priority 0x18
  CHECK(t.r[0] == 0);
  CHECK(snd_frames == 0 && vb_count == 0);            // nothing is raised while a thread runs
  for (uint32_t k = 1; k <= 3; ++k) {
    CHECK(vb_wait(snd_done) == 0);                    // every thread waits: one frame
    CHECK(snd_frames == k);                           // one audio frame per idle
    CHECK(snd_queued[k - 1] == 2);                    // the pair was queued before it
    CHECK(vb_count == 2 * k);                         // and the reader has taken it
    CHECK(vb_seen[2 * k - 2] == 2 && vb_seen[2 * k - 1] == 3);
  }
  PASS("dsp_frame");
  for (;;) vb_wait(snd_done);                         // frames 4 to 6, then END
}
