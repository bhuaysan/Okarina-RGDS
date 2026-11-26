// expect-stop: ArbitrateAddress address 0x1f000000: read-only memory
#include "guest_test.h"
// Card 071 (reviews 059, 079, 104): ArbitrateAddress type 2 (DecrementAndWaitIfLessThan) writes
// the word back. VRAM is mapped read-only (ledger A76): before the card the write faulted in the
// handler (exit 139).
void test_main(void) {
  struct Regs a = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x21, &a);                                  // CreateAddressArbiter
  struct Regs s = {{a.r[1], 0x1F000000u, 2, 0, 0, 0}};
  svc_call(0x22, &s);                                  // type 2 on the first word of VRAM
  PASS("s_arbitrate_vram");   // reaching this line is the failure
}
