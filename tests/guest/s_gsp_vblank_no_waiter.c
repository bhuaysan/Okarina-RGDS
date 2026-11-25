// expect-stop: no guest thread can run: every one is waiting or has ended
#include "vblank_test.h"
void test_main(void) {   // relay event registered and memory mapped, but nobody waits for it
  vb_setup(1);
  vb_wait(gsp_new_event());                           // nobody signals it
  PASS("s_gsp_vblank_no_waiter");   // reaching this line is the failure
}
