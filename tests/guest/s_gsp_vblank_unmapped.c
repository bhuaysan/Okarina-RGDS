// expect-stop: no guest thread can run: every one is waiting or has ended
#include "vblank_test.h"
void test_main(void) {   // relay event registered, shared memory never mapped: no queue
  vb_setup(0);
  vb_wait(vb_relay);
  PASS("s_gsp_vblank_unmapped");   // reaching this line is the failure
}
