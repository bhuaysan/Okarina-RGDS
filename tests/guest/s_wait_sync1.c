// expect-stop: unimplemented svc 0x24 WaitSynchronization1
// svc 0x24 has no handler and must stop by name. The game never issues it: no svc 0x24 word
// in code.elf, no Thumb code there, every wait goes through the one WaitSynchronizationN
// wrapper at 0x0030DBD4 (runtime/hle/svc_list.inc). Its register interface is on no saved page
// (docs/reference/SVC - 3dbrew.html gives the C signature only), so an answer would be a guess.
#include "guest_test.h"

void test_main(void) {
  struct Regs a = {{0xFFFF8000u, 0, 0, 0, 0, 0}};   // the current-thread alias, timeout 0
  svc_call(0x24, &a);
  PASS("s_wait_sync1");  // reaching this line is the failure
}
