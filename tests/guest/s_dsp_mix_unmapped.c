// expect-stop: DSP input 4: buffer at physical 0x202ffc00 of 2000 samples is not in guest memory
#include "dsp_mix_test.h"
// Round 098: a buffer that runs past the end of the linear memory (0x300000 bytes from physical
// 0x20000000): 2000 PCM16 samples are 4000 bytes, 0x400 of them mapped. The mixer checks the
// whole buffer before it reads a sample of it (AGENTS.md §3) and stops by name.
void test_main(void) {
  dv_setup();
  dm_start(4, 0x202FFC00u, 2000, DM_PCM16, 0, 0, 0, 0, DV_F32_1);
  dv_frame();
  PASS("dsp_mix_unmapped");
}
