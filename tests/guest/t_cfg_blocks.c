// title: usa
#include "cfg_test.h"

// Round 045: cfg:u GetConfigInfoBlk2 of the two blocks the game reads after the region (Config
// Savegame): 0x000A0002, the language, 1 byte, English 1 (0x0041B4F8; ledger A61), and
// 0x00050005, the stereo display settings, 0x20 bytes, the page's eight floats (0x004180D0).
static const float stereo[8] = {62.0f, 289.0f, 76.80f, 46.08f, 10.0f, 5.0f, 55.58f, 21.57f};

void test_main(void) {
  static uint8_t language[4] = {0xA5, 0xA5, 0xA5, 0xA5};
  static uint32_t display[10];
  const uint32_t cfg = cfg_session();
  uint32_t* cmd = t_cmd();
  CHECK(cfg_get_block(cfg, 0x000A0002u, 1, (uint32_t)&language[2]) == 0);   // unaligned
  CHECK(cmd[0] == 0x00010040u && cmd[1] == 0);        // header, result 0
  CHECK(language[2] == 1);                            // EN
  CHECK(language[0] == 0xA5 && language[1] == 0xA5 && language[3] == 0xA5);   // one byte only
  for (int i = 0; i < 10; ++i) display[i] = 0xA5A5A5A5u;
  CHECK(cfg_get_block(cfg, 0x00050005u, 0x20, (uint32_t)&display[1]) == 0);
  CHECK(cmd[0] == 0x00010040u && cmd[1] == 0);
  const uint32_t* bits = (const uint32_t*)stereo;
  for (int i = 0; i < 8; ++i) CHECK(display[1 + i] == bits[i]);   // the page's values, in order
  CHECK(display[0] == 0xA5A5A5A5u && display[9] == 0xA5A5A5A5u);  // 0x20 bytes only
  PASS("cfg_blocks");
}
