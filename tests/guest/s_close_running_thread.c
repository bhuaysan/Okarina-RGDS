// expect-stop: CloseHandle of the last handle of a thread that has not exited
#include "guest_test.h"
// Review 037 N6: closing the last handle of a thread that still runs would end it
// (docs/reference/Multi-threading - 3dbrew.html); that is not implemented, so it stops.
static uint64_t stack[256];
static void low(uint32_t arg) {
  (void)arg;
  for (;;) {
  }
}
void test_main(void) {
  struct Regs c = {{0x31, (uint32_t)low, 0, (uint32_t)(stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c);           // lower priority: ready, not yet run
  struct Regs k = {{c.r[1], 0, 0, 0, 0, 0}};
  svc_call(0x23, &k);
  PASS("s_close_running_thread");   // reaching this line is the failure
}
