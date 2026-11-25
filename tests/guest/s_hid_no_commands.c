// expect-stop: service hid:USER command 0x00160000
#include "hid_test.h"
void test_main(void) {   // GetGyroscopeLowCalibrateParam: the console's own values, not chosen
  const uint32_t hid = hid_session();
  t_cmd()[0] = 0x00160000u;
  hid_send(hid);
  PASS("s_hid_no_commands");   // reaching this line is the failure
}
