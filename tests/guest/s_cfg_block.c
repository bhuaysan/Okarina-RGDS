// expect-stop: GetConfigInfoBlk2 block 0x000a0002 size 0x1 descriptor 0x0000001c
#include "cfg_test.h"
void test_main(void) {   // the language block: on the page, not asked for yet
  static uint8_t buffer[4];
  cfg_get_block(cfg_session(), 0x000A0002u, 1, (uint32_t)buffer);
  PASS("s_cfg_block");   // reaching this line is the failure
}
