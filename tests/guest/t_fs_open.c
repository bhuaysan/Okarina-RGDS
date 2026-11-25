#include "guest_test.h"

// Round 028: fs:USER OpenFileDirectly opens the RomFS level-3 image (archive 0x3, an empty
// archive path, a 0xC-byte binary file path of zeros, read), as the game sends it, and replies
// with the words of docs/reference/FS_OpenFileDirectly - 3dbrew.html. tests/run.sh passes
// --romfs; without it the same program must stop at the open.
static const uint32_t zeros[3] = {0, 0, 0};
static const uint8_t empty[1] = {0};

static uint32_t open_romfs(uint32_t fs) {
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x08030204u;
  cmd[1] = 0;                                         // transaction
  cmd[2] = 3;                                         // archive 0x3, SelfNCCH
  cmd[3] = 1;                                         // archive path EMPTY, 1 byte
  cmd[4] = 1;
  cmd[5] = 2;                                         // file path BINARY, 12 bytes
  cmd[6] = 12;
  cmd[7] = 1;                                         // open flags: read
  cmd[8] = 0;                                         // attributes
  cmd[9] = (1u << 14) | 0x802;
  cmd[10] = (uint32_t)empty;
  cmd[11] = (12u << 14) | 2;
  cmd[12] = (uint32_t)zeros;
  struct Regs q = {{fs, 0, 0, 0, 0, 0}};
  svc_call(0x32, &q);
  CHECK(q.r[0] == 0);
  CHECK(cmd[0] == 0x08030042u);                       // command 0x803, 1 normal, 2 translate
  CHECK(cmd[1] == 0);                                 // result
  CHECK(cmd[2] == 0x10u);                             // one handle, moved
  CHECK(cmd[3] != 0 && cmd[3] != fs);
  return cmd[3];
}

void test_main(void) {
  static const char port[] = "srv:";
  struct Regs c = {{0, (uint32_t)port, 0, 0, 0, 0}};
  svc_call(0x2D, &c);                                 // ConnectToPort
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00050100u;                               // GetServiceHandle("fs:USER")
  cmd[1] = 0x553A7366u;
  cmd[2] = 0x00524553u;
  cmd[3] = 7;
  cmd[4] = 0;
  struct Regs r = {{c.r[1], 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);
  CHECK(r.r[0] == 0);
  const uint32_t fs = cmd[3];

  const uint32_t file = open_romfs(fs);
  struct Regs h = {{file, 0, 0, 0, 0, 0}};
  svc_call(0x23, &h);                                 // CloseHandle, as the game does
  CHECK(h.r[0] == 0);
  const uint32_t again = open_romfs(fs);              // the game opens it a second time
  CHECK(again != file);
  PASS("fs_open");
}
