// expect-stop: DSP input 1: filter enable 0x1 (no filter is applied)
#include "dsp_mix_test.h"
// Round 098: the simple filter enabled (+58 bit 0, dirty bit 22, 0x0047DBE0) on a playing input:
// no filter is made (the game was not seen to enable one, ledger A248). It stops by name.
void test_main(void) {
  dv_setup();
  dm_start(1, 0x20000000u, 64, DM_PCM16, 0, 0, 0, 0, DV_F32_1);
  volatile uint8_t* c = DV_CONFIG(dv_area(), 1);
  dv_w16(c + 58, 1);
  dv_dirty(c, DV_FILTER);
  dv_frame();
  PASS("dsp_mix_filter");
}
