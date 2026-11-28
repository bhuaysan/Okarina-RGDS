// expect-stop: DSP aux 0 enable 2
#include "dsp_mix_test.h"
// Falsify round 121: an aux bus's enable (structure 5 +40, +42, dirty bits 8, 9; the game's setter
// 0x002E1E3C) is 0 or 1; 2 stops by name (runtime/hle/ipc_dsp.cpp, dsp_config_apply).
void test_main(void) {
  dv_setup();
  volatile uint8_t* c5 = DV_CONFIG5(dv_area());
  dv_w16(c5 + 40, 2);
  dv_dirty(c5, 1u << 8);
  dv_frame();
  PASS("dsp_aux_enable");
}
