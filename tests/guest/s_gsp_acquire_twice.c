// expect-stop: AcquireRight twice
#include "gsp_test.h"
// Round 039: a second AcquireRight after a correct first one.
void test_main(void) {
  const uint32_t gsp = gsp_session();
  gsp_acquire(gsp, 0, 0, 0xFFFF8001u);
  gsp_acquire(gsp, 0, 0, 0xFFFF8001u);
  PASS("s_gsp_acquire_twice");   // reaching this line is the failure
}
