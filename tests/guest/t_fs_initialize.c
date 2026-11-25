#include "guest_test.h"

// Round 026: srv: hands out a session to fs:USER, and fs:USER answers Initialize
// (docs/reference/FS_Initialize - 3dbrew.html) with its header and result 0. This is what the
// game does right after the APT lock is free again.
void test_main(void) {
  static const char port[] = "srv:";
  struct Regs c = {{0, (uint32_t)port, 0, 0, 0, 0}};
  svc_call(0x2D, &c);                                 // ConnectToPort
  CHECK(c.r[0] == 0);
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00050100u;                               // GetServiceHandle("fs:USER")
  cmd[1] = 0x553A7366u;
  cmd[2] = 0x00524553u;
  cmd[3] = 7;
  cmd[4] = 0;
  struct Regs r = {{c.r[1], 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);
  CHECK(r.r[0] == 0);
  CHECK(cmd[1] == 0);                                 // result
  const uint32_t fs = cmd[3];
  CHECK(fs != 0 && fs != c.r[1]);

  cmd[0] = 0x08010002u;                               // Initialize
  cmd[1] = 0x20;                                      // ProcessId header
  cmd[2] = 0;                                         // the kernel's word: the process id
  struct Regs q = {{fs, 0, 0, 0, 0, 0}};
  svc_call(0x32, &q);
  CHECK(q.r[0] == 0);
  CHECK(cmd[0] == 0x08010040u);                       // command 0x801, 1 normal word
  CHECK(cmd[1] == 0);                                 // result
  PASS("fs_initialize");
}
