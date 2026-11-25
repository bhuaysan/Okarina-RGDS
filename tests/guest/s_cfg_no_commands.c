// expect-stop: service cfg:u command 0x00020000
#include "cfg_test.h"
void test_main(void) {   // SecureInfoGetRegion: not asked for yet, not answered
  const uint32_t cfg = cfg_session();
  t_cmd()[0] = 0x00020000u;
  cfg_send(cfg);
  PASS("s_cfg_no_commands");   // reaching this line is the failure
}
