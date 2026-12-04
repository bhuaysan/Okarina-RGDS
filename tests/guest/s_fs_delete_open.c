// expect-stop: DeleteFile /busy.bin: still open as a file
#include "save_test.h"
static void del(uint32_t fs, uint32_t a, const uint8_t* p, uint32_t type, uint32_t bytes) {
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x08040142u; cmd[1] = 0; cmd[2] = a; cmd[3] = 0; cmd[4] = type; cmd[5] = bytes;
  cmd[6] = (bytes << 14) | 2; cmd[7] = (uint32_t)p;
  sv_send(fs);
}
void test_main(void) {   // a file session is still open on it
  static uint8_t path[32];
  const uint32_t fs = sv_session();
  const uint32_t a = sv_save_archive(fs);
  const uint32_t n = sv_utf16(path, 0, "/busy.bin");
  sv_open_file(fs, a, 6, 4, path, n);
  del(fs, a, path, 4, n);
  PASS("s_fs_delete_open");   // reaching this line is the failure
}
