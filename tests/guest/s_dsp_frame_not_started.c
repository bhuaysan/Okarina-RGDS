// expect-stop: no guest thread can run: every one is waiting, and the last VBlank ran only the threads it woke
#include "dsp_test.h"
#include "vblank_test.h"
// A DSP that the start-up pipe write has not started runs no audio frames (ledger A78): the
// registered event is not signalled at idle, the sound thread never wakes main, and the run
// stops once the VBlank has woken only the reader.
static uint32_t snd_event, snd_done;
static uint64_t snd_stack[256];
static void snd_thread(uint32_t arg) {
  (void)arg;
  for (;;) {
    vb_wait(snd_event);
    struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
    svc_call(0x19, &c);                               // ClearEvent
    struct Regs s = {{snd_done, 0, 0, 0, 0, 0}};
    svc_call(0x18, &s);                               // SignalEvent: main would run
  }
}
void test_main(void) {
  vb_setup(1);
  vb_start_reader();
  dsp_ready(&snd_event);                              // registered, no WriteProcessPipe
  snd_done = gsp_new_event();
  struct Regs t = {{0x18, (uint32_t)snd_thread, 0, (uint32_t)(snd_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &t);
  vb_wait(snd_done);
  PASS("s_dsp_frame_not_started");   // reaching this line is the failure
}
