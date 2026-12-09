// save-file: kill first
#include "save_test.h"

// The save archive's commit (ControlArchive action 0) when the first change after a commit is a
// SetSize of a file that already exists, or a DeleteFile: each must make the undo copy itself
// (no OpenFile made a file before it). tests/guest/save_kill_first.sh kills it at every step
// (OOT3D_FS_KILL_AT). From savedata/read.bin ("kill first\n", 11 bytes):
//   commit 0  nothing changed: the commit answers 0 and leaves the archive as it is
//   commit 1  read.bin opened as it is (Write|Create), SetSize 4: "kill"
//   commit 2  read.bin deleted: the archive is empty
// Before commit 2, an OpenFile for reading finds the deleted file gone.
static void sv_commit(uint32_t fs, uint32_t archive) {   // as the game sends it (ledger A82)
  static volatile uint8_t in = 0xA5, out = 0xA5;
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x080D0144u; cmd[1] = archive; cmd[2] = 0; cmd[3] = 0; cmd[4] = 1; cmd[5] = 1;
  cmd[6] = 0x1A; cmd[7] = (uint32_t)&in; cmd[8] = 0x1C; cmd[9] = (uint32_t)&out;
  sv_send(fs);
  CHECK(cmd[0] == 0x080D0040u && cmd[1] == 0);
}
static void sv_close(uint32_t file) {                 // Close, then CloseHandle
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x08080000u;
  sv_send(file);
  CHECK(cmd[0] == 0x08080040u && cmd[1] == 0);
  struct Regs h = {{file, 0, 0, 0, 0, 0}};
  svc_call(0x23, &h);
  CHECK(h.r[0] == 0);
}

void test_main(void) {
  static uint8_t path[32];
  const uint32_t fs = sv_session();
  const uint32_t archive = sv_save_archive(fs);

  sv_commit(fs, archive);                             // commit 0: nothing to commit

  sv_open_file(fs, archive, 6, 4, path, sv_utf16(path, 0, "/read.bin"));   // commit 1
  uint32_t* cmd = t_cmd();
  CHECK(cmd[0] == 0x08020042u && cmd[1] == 0 && cmd[3] != 0);
  uint32_t file = cmd[3];
  cmd = t_cmd();
  cmd[0] = 0x08050080u; cmd[1] = 4; cmd[2] = 0;        // SetSize 4
  sv_send(file);
  CHECK(cmd[0] == 0x08050040u && cmd[1] == 0);
  sv_close(file);
  sv_commit(fs, archive);

  const uint32_t bytes = sv_utf16(path, 0, "/read.bin");   // commit 2
  cmd = t_cmd();
  cmd[0] = 0x08040142u; cmd[1] = 0; cmd[2] = archive; cmd[3] = 0; cmd[4] = 4; cmd[5] = bytes;
  cmd[6] = (bytes << 14) | 2; cmd[7] = (uint32_t)path;
  sv_send(fs);                                        // DeleteFile read.bin
  CHECK(cmd[0] == 0x08040040u && cmd[1] == 0);
  sv_open_file(fs, archive, 1, 4, path, sv_utf16(path, 0, "/read.bin"));
  CHECK(t_cmd()[1] == 0xC8804478u);                   // gone before the commit
  sv_commit(fs, archive);
  sv_close_archive(fs, archive);
  CHECK(t_cmd()[1] == 0);
  PASS("fs_save_kill_first");
}
