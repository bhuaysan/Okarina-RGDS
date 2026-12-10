// title: usa
#include "cfg_test.h"

// The language block 0x000A0002 asked before the region (falsify round 277): the language's own
// title check in runtime/hle/ipc_cfg.cpp, which t_cfg_title (region first) never reaches without a
// row. As a row (run-one.sh's --title usa) it prints the language byte and passes; without a row
// (tests/guest/run.sh "title rows") its first request must stop naming the image's hash, never
// answer a language.
void test_main(void) {
  static uint8_t language[4] = {0xA5, 0xA5, 0xA5, 0xA5};
  const uint32_t cfg = cfg_session();
  uint32_t* cmd = t_cmd();
  CHECK(cfg_get_block(cfg, 0x000A0002u, 1, (uint32_t)&language[1]) == 0);
  CHECK(cmd[0] == 0x00010040u && cmd[1] == 0);
  CHECK(language[1] <= 9);
  CHECK(language[0] == 0xA5 && language[2] == 0xA5);  // one byte only
  static char line[] = "cfg_title_language language ?";
  line[28] = (char)('0' + language[1]);
  t_print(line);
  PASS("cfg_title_language");
}
