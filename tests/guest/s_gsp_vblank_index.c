// expect-stop: GSP VBlank: interrupt queue index 52 count 0
#include "vblank_test.h"
void test_main(void) {   // the queue's index byte is 0x34 (one past the list) when a VBlank is due
  vb_setup(1);
  VB_QUEUE[0] = 0x34;
  vb_wait(gsp_new_event());                           // nobody signals it
  PASS("s_gsp_vblank_index");   // reaching this line is the failure
}
