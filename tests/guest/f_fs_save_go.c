// frames: 120
#include "cfg_test.h"
#include "dma_test.h"
#include "save_test.h"

// The save's helper thread (runtime/hle/ipc_fs.cpp, the commit), driven from the host by
// tests/guest/save_helper.sh. Every frame the program opens /go.bin for reading; only the script
// puts savedata/go.bin there (with its own --frames). Once it is there: one change and one commit
// as the game makes them (OpenFile Write|Create /new.bin, SetSize 0x10, Write, Close,
// ControlArchive action 0), "debug: committed", and on with the frames - each still opens
// /go.bin, an fs:USER request. In the f_ loop's own run go.bin never comes: PASS, then --frames
// ends it.
static uint8_t data[0x10];

static int sv_try_open(uint32_t fs, uint32_t archive, const uint8_t* path, uint32_t bytes) {
  sv_open_file(fs, archive, 1, 4, path, bytes);
  uint32_t* cmd = t_cmd();
  if (cmd[1] != 0) return 0;                          // 0xC8804478: not there
  struct Regs h = {{cmd[3], 0, 0, 0, 0, 0}};
  cmd[0] = 0x08080000u;                               // Close, then CloseHandle
  sv_send(h.r[0]);
  svc_call(0x23, &h);
  return 1;
}

void test_main(void) {
  for (uint32_t i = 0; i < sizeof data; ++i) data[i] = (uint8_t)(0x40 + i);
  static uint8_t go[32], name[32];
  const uint32_t go_bytes = sv_utf16(go, 0, "/go.bin");
  const uint32_t name_bytes = sv_utf16(name, 0, "/new.bin");
  dt_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  const uint32_t fs = sv_session();
  const uint32_t archive = sv_save_archive(fs);
  PASS("fs_save_go");
  int done = 0;
  for (;;) {
    if (!done && sv_try_open(fs, archive, go, go_bytes)) {
      sv_open_file(fs, archive, 6, 4, name, name_bytes);
      uint32_t* cmd = t_cmd();
      CHECK(cmd[1] == 0);
      const uint32_t file = cmd[3];
      cmd[0] = 0x08050080u; cmd[1] = sizeof data; cmd[2] = 0;   // SetSize
      sv_send(file);
      CHECK(cmd[1] == 0);
      cmd[0] = 0x08030102u; cmd[1] = 0; cmd[2] = 0; cmd[3] = sizeof data;   // Write
      cmd[4] = 0x101; cmd[5] = (sizeof data << 4) | 0xA; cmd[6] = (uint32_t)data;
      sv_send(file);
      CHECK(cmd[1] == 0);
      cmd[0] = 0x08080000u;
      sv_send(file);
      struct Regs h = {{file, 0, 0, 0, 0, 0}};
      svc_call(0x23, &h);
      static volatile uint8_t in = 0, out = 0;
      cmd[0] = 0x080D0144u; cmd[1] = archive; cmd[2] = 0; cmd[3] = 0; cmd[4] = 1; cmd[5] = 1;
      cmd[6] = 0x1A; cmd[7] = (uint32_t)&in; cmd[8] = 0x1C; cmd[9] = (uint32_t)&out;
      sv_send(fs);                                    // ControlArchive: commit
      CHECK(cmd[1] == 0);
      t_print("committed");
      done = 1;
    } else if (done) {
      sv_try_open(fs, archive, go, go_bytes);
    }
    // A frame ends as in f_measure_stall: a DMA, the idle that delivers its end, the idle that
    // raises the VBlank pair.
    dma_entry(GSP_QUEUE[0], DT_LINEAR, DT_VRAM + 0x100, 0x40, 0);
    GSP_QUEUE[1] = 1;
    CHECK(gsp_trigger(dt_gsp) == 0);
    CHECK(vb_wait(vb_done) == 0);
    CHECK(vb_wait(vb_done) == 0);
  }
}
