// title: usa
#include "cfg_test.h"

// Round 045: cfg:u SecureInfoGetRegion, as the game asks at 0x00422D04 (wrapper 0x00435FD8):
// no request words; the reply is the header, result 0 and the u8 region in word 2. USA, 1
// (Nandrw_sys_SecureInfo_A; ledger A61).
void test_main(void) {
  const uint32_t cfg = cfg_session();
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00020000u; cmd[1] = 0xA5A5A5A5u; cmd[2] = 0xA5A5A5A5u; cmd[3] = 0xA5A5A5A5u;
  CHECK(cfg_send(cfg) == 0);
  CHECK(cmd[0] == 0x00020080u && cmd[1] == 0);        // header, result 0
  CHECK(cmd[2] == 1);                                 // USA, the byte's neighbours zero
  CHECK(cmd[3] == 0xA5A5A5A5u);                       // nothing beyond the reply
  PASS("cfg_region");
}
