// expect-stop: ndm:u SuspendScheduler in background (word 1 0xa5a5a501)
#include "ndm_test.h"
void test_main(void) {   // low byte 1, perform in background: the game asks to wait (0)
  const uint32_t ndm = ndm_session();
  ndm_suspend(ndm, 0xA5A5A501u);
  PASS("s_ndm_suspend_background");   // reaching this line is the failure
}
