// expect-stop: WaitSynchronizationN with a timeout of 1000000 ns
#include "guest_test.h"
void test_main(void) {
  struct Regs e = {{0, 1, 0, 0, 0, 0}};
  svc_call(0x17, &e);                                 // a STICKY event
  struct Regs s = {{e.r[1], 0, 0, 0, 0, 0}};
  svc_call(0x18, &s);                                 // signalled: a wait would return at once
  uint32_t h = e.r[1];
  struct Regs w = {{1000000, (uint32_t)&h, 1, 0, 0, 0}};   // but with a timeout of 1 ms
  svc_call(0x25, &w);
  PASS("s_wait_timeout");       // reaching this line is the failure
}
