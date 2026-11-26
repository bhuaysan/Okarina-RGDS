// frames: 3
#include "dsp_test.h"
#include "vblank_test.h"

// Round 065 (review 107, M02, M03 and M09), the counterpart of f_dsp_frame for three things it
// does not pin:
//  - the exact count: --frames 3 ends the run at the first idle after the THIRD pair, so the
//    program sees three audio frames and no fourth (a run ended one pair early never reaches
//    PASS, one ended one pair late wakes main a fourth time, which fails the CHECK in the loop);
//  - the order of the two signals of a frame (ledger A78, chosen, no page): the relay event is
//    signalled first, so with the sound thread at the reader's priority the reader runs first and
//    has taken the pair when the sound thread looks (the queue holds 0 entries, not 2).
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
  CHECK(vb_start_reader() == 0);                      // the reader's priority is 0x2F
  const uint32_t dsp = dsp_ready(&snd_event);
  dsp_write_pipe(dsp, 2, 0);
  dsp_set_semaphore(dsp, 0x4000);
  CHECK(vb_wait(snd_event) == 0);
  struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
  svc_call(0x19, &c);
  snd_done = gsp_new_event();
  struct Regs t = {{0x2F, (uint32_t)snd_thread, 0, (uint32_t)(snd_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &t);                                 // CreateThread, the reader's priority
  CHECK(t.r[0] == 0);
  for (uint32_t k = 1; k <= 3; ++k) {
    CHECK(vb_wait(snd_done) == 0);
    CHECK(snd_frames == k);
    CHECK(snd_queued[k - 1] == 0);                    // the reader ran first
    CHECK(vb_count == 2 * k);
  }
  PASS("dsp_frame_count");
  for (;;) {                                          // the next idle is the END: no fourth frame
    vb_wait(snd_done);
    CHECK(snd_frames == 3);
  }
}
