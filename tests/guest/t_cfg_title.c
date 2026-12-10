// title: usa
#include "cfg_test.h"

// The title's cfg:u answers (runtime/guest/title.h, runtime/hle/ipc_cfg.cpp; ROADMAP item 145):
// SecureInfoGetRegion and the language block 0x000A0002, asked as the game asks them
// (0x00422D04, 0x0041B4F8), each reply checked as t_cfg_region and t_cfg_blocks check it, and the
// two bytes printed as "cfg_title region <r> language <l>". run-one.sh runs it as the USA row
// (region 1, language 1); tests/guest/run.sh runs it again with --title eur and jpn, and without
// a row, where the region request must stop naming the image's hash.
void test_main(void) {
  static uint8_t language[4] = {0xA5, 0xA5, 0xA5, 0xA5};
  const uint32_t cfg = cfg_session();
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00020000u; cmd[1] = 0xA5A5A5A5u; cmd[2] = 0xA5A5A5A5u; cmd[3] = 0xA5A5A5A5u;
  CHECK(cfg_send(cfg) == 0);
  CHECK(cmd[0] == 0x00020080u && cmd[1] == 0);        // header, result 0
  CHECK(cmd[2] <= 9 && cmd[3] == 0xA5A5A5A5u);        // a one-digit region, nothing beyond
  const uint32_t region = cmd[2];
  CHECK(cfg_get_block(cfg, 0x000A0002u, 1, (uint32_t)&language[1]) == 0);
  CHECK(cmd[0] == 0x00010040u && cmd[1] == 0);
  CHECK(language[1] <= 9);
  CHECK(language[0] == 0xA5 && language[2] == 0xA5);  // one byte only
  static char line[] = "cfg_title region ? language ?";
  line[17] = (char)('0' + region);
  line[28] = (char)('0' + language[1]);
  t_print(line);
  PASS("cfg_title");
}
