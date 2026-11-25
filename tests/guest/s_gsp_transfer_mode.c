// expect-stop: DisplayTransfer 64x16 to 64x16 flags 0x01001000
#include "transfer_test.h"
void test_main(void) {   // bit 24, a 2x1 downscale: another mode
  dt_setup(1);
  dt_one(DT_VRAM, DT_LINEAR, DT_DIM(64, 16), DT_DIM(64, 16), 0x01001000);
  PASS("s_gsp_transfer_mode");   // reaching this line is the failure
}
