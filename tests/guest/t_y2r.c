#include "guest_test.h"
// Round 135: y2r:u as the game uses it on its wake-up from the Home Menu (ipc_y2r.cpp):
// GetServiceHandle, PingProcess (Connected Number 1, the game goes on when it is 0 or 1),
// DriverInitialize; at the next HOME DriverFinalize. Headers: docs/reference/Y2R_*.
// The Sheikah stone's vision (sub_004934D0): SetTransferEndInterrupt(1), then GetTransferEndEvent,
// a STICKY event y2r keeps: asked again, it names the same event. Before each conversion it
// sends StopConversion and asks IsBusyConversion until 0 (sub_0049FD00), then the settings with
// the game's values: input format 1, output format 1, rotation 0, block alignment 1, the line
// width and lines, standard coefficient 2, alpha 0xFF, the Y, U and V buffers and the output.
static uint32_t y2r;
static uint32_t send1(uint32_t header, uint32_t word) {
  uint32_t* cmd = t_cmd();
  cmd[0] = header;
  cmd[1] = word;
  struct Regs q = {{y2r, 0, 0, 0, 0, 0}};
  svc_call(0x32, &q);
  return q.r[0];
}
static uint32_t send(uint32_t header) { return send1(header, 0); }
static uint32_t transfer(uint32_t header, const void* addr, uint32_t size, uint32_t unit,
                         uint32_t gap) {   // SetSendingY/U/V, SetReceiving
  uint32_t* cmd = t_cmd();
  cmd[0] = header; cmd[1] = (uint32_t)addr; cmd[2] = size; cmd[3] = unit; cmd[4] = gap;
  cmd[5] = 0; cmd[6] = 0xFFFF8001u;
  struct Regs q = {{y2r, 0, 0, 0, 0, 0}};
  svc_call(0x32, &q);
  return q.r[0];
}
static uint8_t plane_y[24 * 16], plane_u[12 * 8], plane_v[12 * 8];   // 16x16 in rows 24 apart
static uint8_t texture[32 * 16 * 3];                                  // a 32-wide RGB8 texture
static uint32_t wait0(uint32_t handle) {             // WaitSynchronizationN, timeout 0
  uint32_t h = handle;
  struct Regs w = {{0, (uint32_t)&h, 1, 0, 0, 0}};
  svc_call(0x25, &w);
  return w.r[0];
}
void test_main(void) {
  static const char port[] = "srv:";
  struct Regs c = {{0, (uint32_t)port, 0, 0, 0, 0}};
  svc_call(0x2D, &c);
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00050100u; cmd[1] = 0x3A723279u; cmd[2] = 0x00000075u; cmd[3] = 5; cmd[4] = 0;
  struct Regs r = {{c.r[1], 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);                                 // GetServiceHandle("y2r:u")
  CHECK(r.r[0] == 0 && cmd[1] == 0 && cmd[3] != 0);
  y2r = cmd[3];
  CHECK(send(0x002A0000u) == 0);                      // PingProcess
  CHECK(cmd[0] == 0x002A0080u && cmd[1] == 0 && (cmd[2] & 0xFF) == 1);
  CHECK(send(0x002B0000u) == 0);                      // DriverInitialize
  CHECK(cmd[0] == 0x002B0040u && cmd[1] == 0);
  CHECK(send(0x002C0000u) == 0);                      // DriverFinalize
  CHECK(cmd[0] == 0x002C0040u && cmd[1] == 0);
  CHECK(send(0x002B0000u) == 0);                      // again on the next wake-up
  CHECK(cmd[1] == 0);
  CHECK(send1(0x000D0040u, 1) == 0);                  // SetTransferEndInterrupt(enable)
  CHECK(cmd[0] == 0x000D0040u && cmd[1] == 0);
  CHECK(send(0x000F0000u) == 0);                      // GetTransferEndEvent
  CHECK(cmd[0] == 0x000F0042u && cmd[1] == 0 && cmd[2] == 0 && cmd[3] != 0);
  const uint32_t e1 = cmd[3];
  CHECK(send(0x000F0000u) == 0);                      // again: another handle, the same event
  CHECK(cmd[0] == 0x000F0042u && cmd[1] == 0 && cmd[3] != 0 && cmd[3] != e1);
  const uint32_t e2 = cmd[3];
  CHECK(wait0(e2) == 0x09401BFEu);                    // clear at first: the wait times out
  struct Regs sig = {{e1, 0, 0, 0, 0, 0}};
  svc_call(0x18, &sig);                               // SignalEvent through the first handle
  CHECK(sig.r[0] == 0);
  CHECK(wait0(e2) == 0 && wait0(e2) == 0);            // seen through the second; STICKY stays
  struct Regs clr = {{e2, 0, 0, 0, 0, 0}};
  svc_call(0x19, &clr);                               // ClearEvent, as the game does
  CHECK(clr.r[0] == 0 && wait0(e1) == 0x09401BFEu);
  CHECK(send1(0x000D0040u, 0) == 0 && cmd[1] == 0);   // disable
  CHECK(send(0x00270000u) == 0);                      // StopConversion
  CHECK(cmd[0] == 0x00270040u && cmd[1] == 0);
  cmd[2] = 0xAAu;
  CHECK(send(0x00280000u) == 0);                      // IsBusyConversion: not busy
  CHECK(cmd[0] == 0x00280080u && cmd[1] == 0 && (cmd[2] & 0xFF) == 0);
  static const uint32_t words[][2] = {
      {0x00010040u, 1},  {0x00030040u, 1},  {0x00050040u, 0},  {0x00070040u, 1},
      {0x001A0040u, 16}, {0x001C0040u, 16}, {0x00200040u, 2},  {0x00220040u, 0xFF}};
  for (unsigned i = 0; i < sizeof words / sizeof words[0]; ++i) {
    CHECK(send1(words[i][0], words[i][1]) == 0);
    CHECK(cmd[0] == ((words[i][0] & 0xFFFF0000u) | 0x40u) && cmd[1] == 0);
  }
  CHECK(transfer(0x00100102u, plane_y, 16 * 16, 16, 24 - 16) == 0);   // SetSendingY
  CHECK(cmd[0] == 0x00100040u && cmd[1] == 0);
  CHECK(transfer(0x00110102u, plane_u, 8 * 8, 8, 12 - 8) == 0);       // SetSendingU
  CHECK(cmd[0] == 0x00110040u && cmd[1] == 0);
  CHECK(transfer(0x00120102u, plane_v, 8 * 8, 8, 12 - 8) == 0);       // SetSendingV
  CHECK(cmd[0] == 0x00120040u && cmd[1] == 0);
  CHECK(transfer(0x00180102u, texture, 16 * 16 * 3, 16 * 3 * 8, (32 - 16) * 3 * 8) == 0);
  CHECK(cmd[0] == 0x00180040u && cmd[1] == 0);                         // SetReceiving
  PASS("y2r");
}
