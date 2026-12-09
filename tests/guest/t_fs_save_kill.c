// save-file: kill 270
#include "save_test.h"

// The save archive's commit (ControlArchive action 0): two commits over several files, the
// program tests/guest/save_kill.sh kills at every step (OOT3D_FS_KILL_AT) to show that the next
// run finds the files of the last commit, never a mix. From savedata/read.bin ("kill 270\n"):
//   commit 1  a.bin made, SetSize 0x100, Write of 0x100 bytes (byte i: i * 5 + 1), then 4 more at
//             0x10 (bytes 0x10-0x13: 0xEE); b.bin made, SetSize 0x40, Write (byte i: 0xB0 + i)
//   commit 2  a.bin (opened as it is) written over (byte i: i * 3 + 7); b.bin deleted
// Between them, and before commit 2, reads see the uncommitted writes. The archive is closed
// last, after the commit. The host files afterwards: read.bin, a.bin of commit 2, no b.bin.
static uint8_t a1[0x100], a2[0x100], b1[0x40], back[0x100];

static void sv_rw(uint32_t file, uint32_t command, uint32_t at, uint32_t size, const void* p) {
  uint32_t* cmd = t_cmd();                            // Read (0x080200C2) or Write (0x08030102)
  cmd[0] = command; cmd[1] = at; cmd[2] = 0; cmd[3] = size;
  if (command == 0x08030102u) {
    cmd[4] = 0x101; cmd[5] = (size << 4) | 0xA; cmd[6] = (uint32_t)p;
  } else {
    cmd[4] = (size << 4) | 0xC; cmd[5] = (uint32_t)p;
  }
  sv_send(file);
  CHECK(cmd[0] == (command & 0xFFFF0000u) + 0x80u && cmd[1] == 0 && cmd[2] == size);
}
static uint32_t sv_open(uint32_t fs, uint32_t archive, uint32_t flags, const char* name) {
  static uint8_t path[32];
  sv_open_file(fs, archive, flags, 4, path, sv_utf16(path, 0, name));
  uint32_t* cmd = t_cmd();
  CHECK(cmd[0] == 0x08020042u && cmd[1] == 0 && cmd[2] == 0x10u && cmd[3] != 0);
  return cmd[3];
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
static void sv_set_size(uint32_t file, uint32_t size) {
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x08050080u; cmd[1] = size; cmd[2] = 0;
  sv_send(file);
  CHECK(cmd[0] == 0x08050040u && cmd[1] == 0);
}
static void sv_commit(uint32_t fs, uint32_t archive) {   // as the game sends it (ledger A82)
  static volatile uint8_t in = 0xA5, out = 0xA5;
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x080D0144u; cmd[1] = archive; cmd[2] = 0; cmd[3] = 0; cmd[4] = 1; cmd[5] = 1;
  cmd[6] = 0x1A; cmd[7] = (uint32_t)&in; cmd[8] = 0x1C; cmd[9] = (uint32_t)&out;
  sv_send(fs);
  CHECK(cmd[0] == 0x080D0040u && cmd[1] == 0);
}
static uint32_t same(const uint8_t* a, const uint8_t* b, uint32_t n) {
  uint32_t s = 1;
  for (uint32_t i = 0; i < n; ++i) s &= a[i] == b[i];
  return s;
}

void test_main(void) {
  for (uint32_t i = 0; i < sizeof a1; ++i) {
    a1[i] = (uint8_t)(i * 5 + 1);
    a2[i] = (uint8_t)(i * 3 + 7);
  }
  for (uint32_t i = 0; i < sizeof b1; ++i) b1[i] = (uint8_t)(0xB0 + i);
  static const uint8_t ee[4] = {0xEE, 0xEE, 0xEE, 0xEE};
  const uint32_t fs = sv_session();
  const uint32_t archive = sv_save_archive(fs);

  uint32_t file = sv_open(fs, archive, 6, "/a.bin");   // commit 1
  sv_set_size(file, 0x100);
  sv_rw(file, 0x08030102u, 0, 0x100, a1);
  sv_rw(file, 0x08030102u, 0x10, 4, ee);
  sv_close(file);
  file = sv_open(fs, archive, 6, "/b.bin");
  sv_set_size(file, 0x40);
  sv_rw(file, 0x08030102u, 0, 0x40, b1);
  sv_close(file);
  file = sv_open(fs, archive, 1, "/a.bin");            // uncommitted, and read back
  sv_rw(file, 0x080200C2u, 0, 0x100, back);
  sv_close(file);
  for (uint32_t i = 0; i < 4; ++i) a1[0x10 + i] = 0xEE;
  CHECK(same(back, a1, 0x100));
  sv_commit(fs, archive);

  file = sv_open(fs, archive, 6, "/a.bin");            // commit 2
  sv_rw(file, 0x08030102u, 0, 0x100, a2);
  sv_close(file);
  uint32_t* cmd = t_cmd();
  static uint8_t path[32];
  const uint32_t bytes = sv_utf16(path, 0, "/b.bin");
  cmd[0] = 0x08040142u; cmd[1] = 0; cmd[2] = archive; cmd[3] = 0; cmd[4] = 4; cmd[5] = bytes;
  cmd[6] = (bytes << 14) | 2; cmd[7] = (uint32_t)path;
  sv_send(fs);                                        // DeleteFile b.bin
  CHECK(cmd[0] == 0x08040040u && cmd[1] == 0);
  file = sv_open(fs, archive, 1, "/a.bin");
  sv_rw(file, 0x080200C2u, 0, 0x100, back);
  sv_close(file);
  CHECK(same(back, a2, 0x100));
  sv_commit(fs, archive);
  sv_close_archive(fs, archive);
  CHECK(t_cmd()[1] == 0);
  PASS("fs_save_kill");
}
