#include "dma_test.h"
#include "save_test.h"
#include "state_test.h"

// Savestates (docs/savestate.md): the services whose state a save stores and that no other
// program holds across a VBlank pair. Alone an ordinary t_ test; tests/guest/state_services.sh
// saves it at every frame, loads each state in a new process with an empty --save-dir and
// compares the split runs' lines with the uninterrupted run's.
//   gsp::Gpu  a RequestDMA into VRAM at every frame: VRAM's bytes are in the state
//   fs:USER   the save archive open, /st.bin open for writing across the frames (a load reopens it
//             by its name, in the save files the state brought), 4 bytes written at each frame;
//             the RomFS image open, 16 bytes read at each frame; at the end /st.bin read back
//   y2r:u     the driver initialized; finalized at frame 3, initialized again at frame 5 and
//             finalized at frame 7 (either one twice in a row stops: the flag is in the state);
//             the transfer-end event asked for at the start and at frame 6: SignalEvent through
//             the second handle must be seen through the first (y2r's own reference is in the
//             state: a load that lost it would make a new event)
static uint8_t path[32], buf[0x40];
static uint32_t fs, archive, file, romfile, y2r, path_bytes;
static const uint32_t zeros[3] = {0, 0, 0};
static const uint8_t empty[1] = {0};

static uint32_t wait_relay(void) {                    // WaitSynchronizationN, 10 s
  uint32_t h = vb_relay;
  struct Regs w = {{10000000000ull & 0xFFFFFFFFu, (uint32_t)&h, 1, 0, 10000000000ull >> 32, 0}};
  svc_call(0x25, &w);
  return w.r[0];
}
static uint32_t y2r_send(uint32_t header) {
  uint32_t* cmd = t_cmd();
  cmd[0] = header;
  sv_send(y2r);
  return cmd[1];
}
static void file_rw(uint32_t f, uint32_t command, uint32_t at, uint32_t size, void* p) {
  uint32_t* cmd = t_cmd();                            // Read (0x080200C2) or Write (0x08030102)
  cmd[0] = command; cmd[1] = at; cmd[2] = 0; cmd[3] = size;
  if (command == 0x08030102u) {
    cmd[4] = 0x101; cmd[5] = (size << 4) | 0xA; cmd[6] = (uint32_t)p;
  } else {
    cmd[4] = (size << 4) | 0xC; cmd[5] = (uint32_t)p;
  }
  sv_send(f);
  CHECK(cmd[0] == (command & 0xFFFF0000u) + 0x80u && cmd[1] == 0 && cmd[2] == size);
}
static uint32_t open_save(uint32_t flags) {
  sv_open_file(fs, archive, flags, 4, path, path_bytes);
  CHECK(t_cmd()[0] == 0x08020042u && t_cmd()[1] == 0 && t_cmd()[3] != 0);
  return t_cmd()[3];
}
static uint32_t open_romfs(void) {                    // OpenFileDirectly, as t_fs_romfs.c
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x08030204u; cmd[1] = 0; cmd[2] = 3; cmd[3] = 1; cmd[4] = 1; cmd[5] = 2; cmd[6] = 12;
  cmd[7] = 1; cmd[8] = 0; cmd[9] = (1u << 14) | 0x802; cmd[10] = (uint32_t)empty;
  cmd[11] = (12u << 14) | 2; cmd[12] = (uint32_t)zeros;
  sv_send(fs);
  CHECK(cmd[1] == 0 && cmd[3] != 0);
  return cmd[3];
}
static uint32_t vram_sum(void) {
  uint32_t s = 0;
  for (uint32_t i = 0; i < 0x2400; ++i) s = s * 31u + ((volatile uint32_t*)DT_VRAM)[i];
  return s;
}

void test_main(void) {
  dt_setup(1);                                        // linear memory, rights, relay, block
  volatile uint8_t* mem = (volatile uint8_t*)DT_LINEAR;
  for (uint32_t i = 0; i < 0x2000; ++i) mem[i] = (uint8_t)(i * 13 + 5);
  path_bytes = sv_utf16(path, 0, "/st.bin");
  fs = sv_session();
  archive = sv_save_archive(fs);
  file = open_save(6);                                // Write|Create: made, empty
  t_cmd()[0] = 0x08050080u; t_cmd()[1] = 0x40; t_cmd()[2] = 0;   // SetSize
  sv_send(file);
  CHECK(t_cmd()[1] == 0);
  romfile = open_romfs();
  static const char port[] = "srv:";
  struct Regs c = {{0, (uint32_t)port, 0, 0, 0, 0}};
  svc_call(0x2D, &c);
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00050100u; cmd[1] = 0x3A723279u; cmd[2] = 0x00000075u; cmd[3] = 5; cmd[4] = 0;
  struct Regs r = {{c.r[1], 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);                                 // GetServiceHandle("y2r:u")
  CHECK(r.r[0] == 0 && cmd[1] == 0);
  y2r = cmd[3];
  CHECK(y2r_send(0x002B0000u) == 0);                  // DriverInitialize
  cmd = t_cmd();
  cmd[0] = 0x000D0040u; cmd[1] = 1;                   // SetTransferEndInterrupt(enable)
  sv_send(y2r);
  CHECK(cmd[1] == 0);
  CHECK(y2r_send(0x000F0000u) == 0);                  // GetTransferEndEvent
  const uint32_t end1 = t_cmd()[3];
  st_report("start", vram_sum(), archive, 0);
  uint32_t frame = 0;
  while (frame < 8) {
    CHECK(wait_relay() == 0);
    const uint32_t pairs = st_drain();
    if (pairs == 0) continue;                         // a RequestDMA's completion
    frame += pairs;
    dma_entry(GSP_QUEUE[0], DT_LINEAR + 0x40 * frame, DT_VRAM + 0x1000 * frame + 4 * frame, 0x40, 0);
    GSP_QUEUE[1] = 1;
    CHECK(gsp_trigger(dt_gsp) == 0);
    uint32_t word = frame * 0x01010101u;
    file_rw(file, 0x08030102u, 4 * frame, 4, &word);
    file_rw(romfile, 0x080200C2u, 16 * frame, 16, buf);
    uint32_t rs = 0;
    for (uint32_t i = 0; i < 16; ++i) rs = rs * 31u + buf[i];
    if (frame == 3 || frame == 7) CHECK(y2r_send(0x002C0000u) == 0);   // DriverFinalize
    if (frame == 5) CHECK(y2r_send(0x002B0000u) == 0);                 // DriverInitialize
    if (frame == 6) {
      CHECK(y2r_send(0x000F0000u) == 0);              // GetTransferEndEvent again
      struct Regs sig = {{t_cmd()[3], 0, 0, 0, 0, 0}};
      svc_call(0x18, &sig);                           // SignalEvent through the new handle
      uint32_t h = end1;
      struct Regs w = {{0, (uint32_t)&h, 1, 0, 0, 0}};
      svc_call(0x25, &w);                             // seen through the first one
      st_report("y2r event", sig.r[0], w.r[0], 0);
      CHECK(sig.r[0] == 0 && w.r[0] == 0);
    }
    st_report("frame", frame, vram_sum(), rs);
  }
  cmd = t_cmd();
  cmd[0] = 0x08080000u;                               // Close the written file
  sv_send(file);
  CHECK(cmd[1] == 0);
  const uint32_t back = open_save(1);
  file_rw(back, 0x080200C2u, 0, 4 * (frame + 1), buf);
  uint32_t same = 1;
  for (uint32_t f = 1; f <= frame; ++f) {
    uint32_t w;
    __builtin_memcpy(&w, buf + 4 * f, 4);
    same &= w == f * 0x01010101u;
  }
  st_report("read back", same, frame, 0);
  CHECK(same);
  PASS("state_services");
  t_exit();
}
