// The other direction: a check that is false must print FAIL and must not print PASS.
// tests/run.sh requires exactly that of this file; if it ever "passes", CHECK is broken.
#include "guest_test.h"

void test_main(void) {
  volatile uint32_t one = 1;
  CHECK(one == 2);
  PASS("x_fail");
}
