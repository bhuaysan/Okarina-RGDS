// expect-stop: err:f Throw: the game reports a fatal error, type 0, result 0xc8a04554, pc 0x00123458
#include "err_test.h"
// Throw (ERR_Throw - 3dbrew.html) with a FatalErrInfo as the game's handler 0x00422E80 fills it:
// type 0 (Generic) in byte 0, the result at +0x4, the PC at +0x8, the process ID at +0xC.
// Synthetic values; the other words are left as found.
void test_main(void) {
  const uint32_t err = err_session();
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00010800u;
  cmd[1] = 0x12340000u;    // type 0, revision bytes above it
  cmd[2] = 0xC8A04554u;    // result
  cmd[3] = 0x00123458u;    // PC
  cmd[4] = 0x28u;          // process ID
  err_send(err);
  PASS("s_err_throw");     // reaching this line is the failure
}
