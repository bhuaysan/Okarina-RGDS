// expect-stop: DSP input 0: buffer format 0x0006 (only mono PCM8, PCM16 and ADPCM are mixed)
#include "dsp_mix_test.h"
// Round 098: a stereo buffer (format bits 0-1 = 2, docs/reference/DSP Memory Region -
// 3dbrew.html) is not mixed: the game was not seen to play one (ledger A248). It stops by name.
void test_main(void) {
  dv_setup();
  dm_start(0, 0x20000000u, 64, 6, 0, 0, 0, 0, DV_F32_1);   // stereo PCM16
  dv_frame();
  PASS("dsp_mix_stereo");
}
