// expect-stop: CreateEvent reset type 3
#include "guest_test.h"
// A reset type past PULSE (2) names no reset type at all (docs/reference/SVC - 3dbrew.html, enum
// ResetType: ONESHOT, STICKY, PULSE), so it stops like PULSE does: the guard in svc_create_event
// accepts exactly 0 and 1, not "everything except 2".
void test_main(void) {
  struct Regs e = {{0, 3, 0, 0, 0, 0}};
  svc_call(0x17, &e);
  PASS("s_event_reset_bad");    // reaching this line is the failure
}
