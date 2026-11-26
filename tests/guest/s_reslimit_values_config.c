// expect-stop: GetResourceLimitCurrentValues values at 0x1ff80000: read-only memory
#include "guest_test.h"
// Card 071: the values go to r0's buffer; the configuration page is read-only. Before the card
// the store faulted in the handler (exit 139).
void test_main(void) {
  struct Regs a = {{0, 0xFFFF8001u, 0, 0, 0, 0}};
  svc_call(0x38, &a);                                  // GetResourceLimit
  uint32_t name = 1;
  struct Regs b = {{0x1FF80000u, a.r[1], (uint32_t)&name, 1, 0, 0}};
  svc_call(0x3A, &b);                                  // GetResourceLimitCurrentValues
  PASS("s_reslimit_values_config");   // reaching this line is the failure
}
