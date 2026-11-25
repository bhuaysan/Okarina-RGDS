// expect-stop: SetInternalPriorities 0x10 0x11
#include "gsp_test.h"
// 0x10 and 0x11 are the values the game's code would send in its other mode (0x0041BD54); the
// game's run sends 0x19 and 0x1A, and only those are answered.
void test_main(void) {
  const uint32_t gsp = gsp_session();
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x001E0080u; cmd[1] = 0x10; cmd[2] = 0x11;
  struct Regs r = {{gsp, 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);
  PASS("s_gsp_priorities");      // reaching this line is the failure
}
