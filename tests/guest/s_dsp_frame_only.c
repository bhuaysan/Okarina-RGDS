// expect-stop: no guest thread can run: every one is waiting, and the last VBlank ran only the threads it woke
#include "dsp_test.h"
#include "vblank_test.h"
// The threads the audio frame wakes count as woken by the idle, like the VBlank's (ledger A78):
// a sound thread that only waits for the next frame, and a reader that only takes the pair, do
// not keep the run going while main waits for something nobody signals.
static uint32_t snd_event;
static uint64_t snd_stack[256];
static void snd_thread(uint32_t arg) {
  (void)arg;
  for (;;) {
    vb_wait(snd_event);
    struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
    svc_call(0x19, &c);                               // ClearEvent
  }
}
void test_main(void) {
  vb_setup(1);
  vb_start_reader();
  const uint32_t dsp = dsp_ready(&snd_event);
  dsp_write_pipe(dsp, 2, 0);
  struct Regs t = {{0x18, (uint32_t)snd_thread, 0, (uint32_t)(snd_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &t);
  vb_wait(gsp_new_event());                           // nobody signals it
  PASS("s_dsp_frame_only");   // reaching this line is the failure
}
