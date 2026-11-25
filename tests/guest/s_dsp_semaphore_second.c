// expect-stop: no guest thread can run
#include "dsp_test.h"
void test_main(void) {   // a second SetSemaphore 0x4000 signals nothing: the wait never ends
  uint32_t event;
  const uint32_t dsp = dsp_ready(&event);
  dsp_write_pipe(dsp, 2, 0);
  dsp_set_semaphore(dsp, 0x4000);                     // signals the pipe event
  struct Regs c = {{event, 0, 0, 0, 0, 0}};
  svc_call(0x19, &c);                                 // ClearEvent
  dsp_set_semaphore(dsp, 0x4000);
  uint32_t h = event;
  struct Regs w = {{0xFFFFFFFFu, (uint32_t)&h, 1, 0, 0xFFFFFFFFu, 0}};
  svc_call(0x25, &w);
  PASS("s_dsp_semaphore_second");   // reaching this line is the failure
}
