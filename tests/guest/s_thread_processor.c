// expect-stop: CreateThread on processor 1
#include "guest_test.h"
// Only processor id -2 (the default) is implemented; any other id stops.
static uint64_t stack[16];
void test_main(void) {
  struct Regs c = {{0x2F, 0x00100000, 0, (uint32_t)(stack + 16), 1, 0}};
  svc_call(0x08, &c);
  PASS("s_thread_processor");   // reaching this line is the failure
}
