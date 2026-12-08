// Shared setup for the programs that talk to the error display port err:f. Header only; every
// function is static inline.
#ifndef TESTS_GUEST_ERR_TEST_H
#define TESTS_GUEST_ERR_TEST_H
#include "guest_test.h"

static inline uint32_t err_session(void) {      // svc 0x2D ConnectToPort("err:f"); the handle
  static const char port[] = "err:f";
  struct Regs c = {{0, (uint32_t)port, 0, 0, 0, 0}};
  svc_call(0x2D, &c);
  CHECK(c.r[0] == 0);
  return c.r[1];
}
static inline uint32_t err_send(uint32_t err) {    // svc 0x32 SendSyncRequest; the result
  struct Regs r = {{err, 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);
  return r.r[0];
}
#endif  // TESTS_GUEST_ERR_TEST_H
