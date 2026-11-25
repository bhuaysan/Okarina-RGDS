#include "gsp_test.h"

// Round 044: gsp::Gpu FlushDataCache of a buffer in the linear heap, as the game flushes its
// own buffers (0x00453F48): result 0, and the memory is left as it was - there is nothing to
// flush, our GPU reads nothing from guest memory yet (ledger A64).
static uint32_t flush(uint32_t gsp, uint32_t addr, uint32_t size) {
  uint32_t* cmd = t_cmd();
  cmd[0] = 0x00080082u; cmd[1] = addr; cmd[2] = size; cmd[3] = 0; cmd[4] = 0xFFFF8001u;
  struct Regs r = {{gsp, 0, 0, 0, 0, 0}};
  svc_call(0x32, &r);
  return r.r[0];
}

void test_main(void) {
  struct Regs l = {{0x10003, 0, 0, 0x3000, 3, 0}};    // ControlMemory: commit linear memory
  svc_call(0x01, &l);
  CHECK(l.r[0] == 0 && l.r[1] == 0x14000000u);
  volatile uint32_t* word = (volatile uint32_t*)0x14000600u;
  *word = 0x5A5AA5A5u;
  const uint32_t gsp = gsp_session();
  CHECK(flush(gsp, 0x14000600u, 0x2000) == 0);        // the game's offset and size
  CHECK(t_cmd()[0] == 0x00080040u && t_cmd()[1] == 0);   // header, result
  CHECK(flush(gsp, 0x14000000u, 0x3000) == 0);        // all of it, up to its last byte
  CHECK(t_cmd()[0] == 0x00080040u && t_cmd()[1] == 0);
  CHECK(*word == 0x5A5AA5A5u);
  PASS("gsp_flush_data");
}
