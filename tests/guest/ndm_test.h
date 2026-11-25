// Shared setup for the round 049 programs that talk to ndm:u. Header only; every function is
// static inline.
#ifndef TESTS_GUEST_NDM_TEST_H
#define TESTS_GUEST_NDM_TEST_H
#include "guest_test.h"

static inline uint32_t ndm_send(uint32_t ndm) {       // svc 0x32 SendSyncRequest; the result
  struct Regs r = {{ndm, 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);
  return r.r[0];
}
static inline uint32_t ndm_session(void) {            // GetServiceHandle("ndm:u"), length 5
  static const char port[] = "srv:";
  struct Regs c = {{0, (uint32_t)port, 0, 0, 0, 0}};
  svc_call(0x2D, &c);
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00050100u; cmd[1] = 0x3A6D646Eu; cmd[2] = 0x00000075u; cmd[3] = 5; cmd[4] = 0;
  ndm_send(c.r[1]);
  return cmd[3];
}
// SuspendScheduler as the game sends it (0x0041BB34): it writes only the low byte of word 1,
// so the other three bytes are whatever the buffer held.
static inline uint32_t ndm_suspend(uint32_t ndm, uint32_t word1) {
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00080040u;
  cmd[1] = word1;
  return ndm_send(ndm);
}
#endif  // TESTS_GUEST_NDM_TEST_H
