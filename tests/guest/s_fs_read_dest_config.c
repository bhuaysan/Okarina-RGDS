// expect-stop: FSFile Read into 0x1ff80000, 0x8 bytes: read-only memory
#include "guest_test.h"
static const uint32_t path[3] = {0, 0, 0};
void test_main(void) {
  static const char port[] = "srv:";
  struct Regs c = {{0, (uint32_t)port, 0, 0, 0, 0}};
  svc_call(0x2D, &c);
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00050100u; cmd[1] = 0x553A7366u; cmd[2] = 0x00524553u; cmd[3] = 7; cmd[4] = 0;
  struct Regs r = {{c.r[1], 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);
  struct Regs q = {{cmd[3], 0, 0, 0, 0, 0}};
  cmd[0] = 0x08030204u; cmd[1] = 0; cmd[2] = 3; cmd[3] = 1; cmd[4] = 1; cmd[5] = 2; cmd[6] = 12;
  cmd[7] = 1; cmd[8] = 0; cmd[9] = 0x4802; cmd[10] = (uint32_t)path; cmd[11] = 0x30002;
  cmd[12] = (uint32_t)path;
  svc_call(0x32, &q);
  struct Regs f = {{cmd[3], 0, 0, 0, 0, 0}};
  cmd[0] = 0x080200C2u; cmd[1] = 0; cmd[2] = 0; cmd[3] = 8; cmd[4] = 0x8C;
  cmd[5] = 0x1FF80000u;   // the read-only configuration page: guest_range_ok accepts it, guest_range_writable does not (card 071)
  svc_call(0x32, &f);
  PASS("s_fs_read_dest_config");  // reaching this line is the failure
}
