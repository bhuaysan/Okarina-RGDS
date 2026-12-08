// expect-stop: service err:f command 0x00020042
#include "err_test.h"
void test_main(void) {   // a command other than Throw: the game has not sent one
  const uint32_t err = err_session();
  t_cmd()[0] = 0x00020042u;
  err_send(err);
  PASS("s_err_command");   // reaching this line is the failure
}
