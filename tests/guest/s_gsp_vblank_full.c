// expect-stop: GSP VBlank: interrupt queue index 0 count 32
#include "vblank_test.h"
void test_main(void) {   // "max 0x20 for PDC": PDC0 makes the count 0x20, PDC1 would be missed
  vb_setup(1);
  VB_QUEUE[1] = 0x1F;
  vb_start_reader();
  vb_wait(gsp_new_event());                           // nobody signals it
  PASS("s_gsp_vblank_full");   // reaching this line is the failure
}
