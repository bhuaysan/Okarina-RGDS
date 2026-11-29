// expect-stop: InquireNotification with no notification queued
#include "apt_home_test.h"
// Round 132: InquireNotification with nothing queued. The game reads NOTIFICATION_NONE (0) as an
// error (jump table 0x0041C104), and what NS answers then is on no page.
void test_main(void) {
  ah_setup(1);
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x000B0040u; cmd[1] = 0x300;
  ah_send();
  PASS("s_apt_inquire_none");   // reaching this line is the failure
}
