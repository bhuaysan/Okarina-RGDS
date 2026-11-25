#include "ndm_test.h"

// Round 049: srv: hands out ndm:u (name length 5); SuspendScheduler as the game asks at
// 0x00416B48: word 1's low byte 0 (wait for completion), its other bytes leftovers. Reply:
// header 0x00080040, result 0, nothing beyond word 1 (NDMU_SuspendScheduler; ledger A68).
void test_main(void) {
  const uint32_t ndm = ndm_session();
  uint32_t* cmd = t_cmd();
  CHECK(cmd[0] == 0x00050042u && cmd[1] == 0);        // srv: GetServiceHandle succeeded
  CHECK(ndm != 0);
  for (int i = 0; i < 6; ++i) cmd[i] = 0xA5A5A5A5u;
  CHECK(ndm_suspend(ndm, 0xA5A5A500u) == 0);          // low byte 0, leftovers above it
  CHECK(cmd[0] == 0x00080040u && cmd[1] == 0);        // header, result 0
  CHECK(cmd[2] == 0xA5A5A5A5u);                       // nothing beyond the reply
  CHECK(ndm_suspend(ndm, 0) == 0);                    // a clean word 1 as well
  CHECK(cmd[0] == 0x00080040u && cmd[1] == 0);
  PASS("ndm");
}
