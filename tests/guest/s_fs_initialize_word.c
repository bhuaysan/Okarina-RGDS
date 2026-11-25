// expect-stop: fs:USER Initialize word 1 0x00000000
#include "guest_test.h"
void test_main(void) {
  static const char port[] = "srv:";
  struct Regs c = {{0, (uint32_t)port, 0, 0, 0, 0}};
  svc_call(0x2D, &c);
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00050100u; cmd[1] = 0x553A7366u; cmd[2] = 0x00524553u; cmd[3] = 7; cmd[4] = 0;
  struct Regs r = {{c.r[1], 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);
  const uint32_t fs = cmd[3];
  cmd[0] = 0x08010002u; cmd[1] = 0; cmd[2] = 0;        // Initialize without the ProcessId header
  struct Regs q = {{fs, 0, 0, 0, 0, 0}};
  svc_call(0x32, &q);
  PASS("s_fs_initialize_word");  // reaching this line is the failure
}
