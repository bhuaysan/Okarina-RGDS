// expect-stop: WaitSynchronizationN handle list 0x00000004
#include "guest_test.h"
// Review 037 N2: no saved page gives the result for a handle list outside guest memory.
void test_main(void) {
  struct Regs w = {{0xFFFFFFFFu, 4, 1, 0, 0xFFFFFFFFu, 0}};
  svc_call(0x25, &w);
  PASS("s_wait_bad_list");      // reaching this line is the failure
}
