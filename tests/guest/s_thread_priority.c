// expect-stop: CreateThread priority 0x17
#include "guest_test.h"
// Priorities below 0x18 are reserved for the system; no saved page gives the result for them.
static uint64_t stack[16];
void test_main(void) {
  struct Regs c = {{0x17, 0x00100000, 0, (uint32_t)(stack + 16), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c);
  PASS("s_thread_priority");    // reaching this line is the failure
}
