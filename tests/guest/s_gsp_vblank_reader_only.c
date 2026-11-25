// expect-stop: no guest thread can run: every one is waiting, and the last VBlank ran only the threads it woke
#include "vblank_test.h"
void test_main(void) {   // the reader takes each VBlank, but main waits for something else
  vb_setup(1);
  vb_start_reader();
  vb_wait(gsp_new_event());                           // nobody signals it
  PASS("s_gsp_vblank_reader_only");   // reaching this line is the failure
}
