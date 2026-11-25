// expect-stop: no guest thread can run: every one is waiting or has ended
#include "vblank_test.h"
void test_main(void) {   // flags bit 0 "skip PDC": no VBlank is queued, the reader stays asleep
  vb_setup(1);
  VB_QUEUE[3] = 1;
  vb_start_reader();
  vb_wait(gsp_new_event());                           // nobody signals it
  PASS("s_gsp_vblank_skip");   // reaching this line is the failure
}
