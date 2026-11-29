#include "guest_test.h"
// Round 135: y2r:u as the game uses it on its wake-up from the Home Menu (ipc_y2r.cpp):
// GetServiceHandle, PingProcess (Connected Number 1, the game goes on when it is 0 or 1),
// DriverInitialize; at the next HOME DriverFinalize. Headers: docs/reference/Y2R_*.
static uint32_t y2r;
static uint32_t send(uint32_t header) {
  uint32_t* cmd = t_cmd();
  cmd[0] = header;
  struct Regs q = {{y2r, 0, 0, 0, 0, 0}};
  svc_call(0x32, &q);
  return q.r[0];
}
void test_main(void) {
  static const char port[] = "srv:";
  struct Regs c = {{0, (uint32_t)port, 0, 0, 0, 0}};
  svc_call(0x2D, &c);
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00050100u; cmd[1] = 0x3A723279u; cmd[2] = 0x00000075u; cmd[3] = 5; cmd[4] = 0;
  struct Regs r = {{c.r[1], 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);                                 // GetServiceHandle("y2r:u")
  CHECK(r.r[0] == 0 && cmd[1] == 0 && cmd[3] != 0);
  y2r = cmd[3];
  CHECK(send(0x002A0000u) == 0);                      // PingProcess
  CHECK(cmd[0] == 0x002A0080u && cmd[1] == 0 && (cmd[2] & 0xFF) == 1);
  CHECK(send(0x002B0000u) == 0);                      // DriverInitialize
  CHECK(cmd[0] == 0x002B0040u && cmd[1] == 0);
  CHECK(send(0x002C0000u) == 0);                      // DriverFinalize
  CHECK(cmd[0] == 0x002C0040u && cmd[1] == 0);
  CHECK(send(0x002B0000u) == 0);                      // again on the next wake-up
  CHECK(cmd[1] == 0);
  PASS("y2r");
}
