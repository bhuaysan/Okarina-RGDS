// expect-stop: CreateEvent reset type 2
#include "guest_test.h"
// Reset type 2 (pulse) is not implemented; only oneshot (0) and sticky (1). No saved page defines
// a PULSE event and the game never creates one (runtime/hle/svc_sync.cpp, svc_create_event).
void test_main(void) {
  struct Regs e = {{0, 2, 0, 0, 0, 0}};
  svc_call(0x17, &e);
  PASS("s_event_pulse");        // reaching this line is the failure
}
