#include "gsp_test.h"
// Round 135: ReleaseRight (docs/reference/GSPGPU_ReleaseRight - 3dbrew.html) after a HOME
// notification: result 0, header 0x00170040; the rights can be taken again with AcquireRight
// (which stops when they are held) and released again.
static void release(uint32_t gsp) {
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00170000u;
  struct Regs r = {{gsp, 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);
  CHECK(r.r[0] == 0 && cmd[0] == 0x00170040u && cmd[1] == 0);
}
void test_main(void) {
  const uint32_t gsp = gsp_session();
  gsp_acquire(gsp, 0, 0, 0xFFFF8001u);
  CHECK(t_cmd()[1] == 0);
  release(gsp);
  gsp_acquire(gsp, 0, 0, 0xFFFF8001u);                // again: allowed once released
  CHECK(t_cmd()[0] == 0x00160040u && t_cmd()[1] == 0);
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00190000u;                               // SaveVramSysArea: the rights are back
  struct Regs q = {{gsp, 0, 0, 0, 0, 0}};
  svc_call(0x32, &q);
  CHECK(q.r[0] == 0 && cmd[1] == 0);
  release(gsp);
  PASS("gsp_release_right");
}
