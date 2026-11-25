// expect-stop: service ndm:u command 0x00090000
#include "ndm_test.h"
void test_main(void) {   // ResumeScheduler: the game has not asked for it
  const uint32_t ndm = ndm_session();
  t_cmd()[0] = 0x00090000u;
  ndm_send(ndm);
  PASS("s_ndm_no_commands");   // reaching this line is the failure
}
