#include "guest_test.h"

// Round 029: the file OpenFileDirectly opened (the RomFS level-3 image) answers Read and Close.
// tests/run.sh passes --romfs romfs.bin:0x1000:0x1800; romfs.bin is synthetic, byte p of the
// file is (p ^ (p >> 8)) & 0xFF (tests/guest/build.sh), so byte o of the image is that of
// p = 0x1000 + o.
static uint8_t buf[0x40];
static const uint32_t zeros[3] = {0, 0, 0};
static const uint8_t empty[1] = {0};

static uint32_t image_byte(uint32_t o) {
  const uint32_t p = 0x1000u + o;
  return (p ^ (p >> 8)) & 0xFFu;
}
static uint32_t open_romfs(uint32_t fs) {             // as t_fs_open.c, which checks the reply
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x08030204u;
  cmd[1] = 0;
  cmd[2] = 3;
  cmd[3] = 1;
  cmd[4] = 1;
  cmd[5] = 2;
  cmd[6] = 12;
  cmd[7] = 1;
  cmd[8] = 0;
  cmd[9] = (1u << 14) | 0x802;
  cmd[10] = (uint32_t)empty;
  cmd[11] = (12u << 14) | 2;
  cmd[12] = (uint32_t)zeros;
  struct Regs q = {{fs, 0, 0, 0, 0, 0}};
  svc_call(0x32, &q);
  CHECK(q.r[0] == 0 && cmd[1] == 0);
  return cmd[3];
}
static uint32_t read_into_buf(uint32_t file, uint32_t offset, uint32_t size) {   // FSFile Read
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x080200C2u;
  cmd[1] = offset;
  cmd[2] = 0;
  cmd[3] = size;
  cmd[4] = (size << 4) | 0xC;
  cmd[5] = (uint32_t)buf;
  struct Regs q = {{file, 0, 0, 0, 0, 0}};
  svc_call(0x32, &q);
  CHECK(q.r[0] == 0);
  CHECK(cmd[0] == 0x08020080u);                       // command 0x802, 2 normal words
  CHECK(cmd[1] == 0);                                 // result
  return cmd[2];                                      // total read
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
  for (uint32_t i = 0; i < 0x40; ++i) buf[i] = 0xA5;
  CHECK(read_into_buf(file, 0, 0x28) == 0x28);        // the game's first read: the header
  for (uint32_t i = 0; i < 0x28; ++i) CHECK(buf[i] == image_byte(i));
  CHECK(buf[0x28] == 0xA5);                           // and not one byte more
  CHECK(read_into_buf(file, 0x17F0, 0x10) == 0x10);   // the last 16 bytes of the image
  for (uint32_t i = 0; i < 0x10; ++i) CHECK(buf[i] == image_byte(0x17F0 + i));
  cmd[0] = 0x08080000u;                               // Close
  struct Regs z = {{file, 0, 0, 0, 0, 0}};
  svc_call(0x32, &z);
  CHECK(z.r[0] == 0);
  CHECK(cmd[0] == 0x08080040u);                       // command 0x808, 1 normal word
  CHECK(cmd[1] == 0);
  const uint32_t again = open_romfs(fs);              // a second open reads like the first
  CHECK(read_into_buf(again, 0x100, 4) == 4);
  CHECK(buf[0] == image_byte(0x100));
  PASS("fs_romfs");
}
