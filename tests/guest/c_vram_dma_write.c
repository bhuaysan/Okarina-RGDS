#include "dma_test.h"

// Round 054: a RequestDMA leaves VRAM read-only for the game (ledger A76): GSP writes it, the
// game may not. After a DMA, a write by the game must still kill the process (SIGSEGV), as on a
// console; tests/run.sh wants exit 139, the line "debug: VRAM read" and no PASS.
void test_main(void) {
  volatile uint32_t* vram = (volatile uint32_t*)DT_VRAM;
  CHECK(vram[0] == 0 && vram[0x17FFFF] == 0);         // the first and the last word read
  dt_setup(1);
  volatile uint32_t* mem = (volatile uint32_t*)DT_LINEAR;
  mem[0] = 0x12345678u;
  dma_one(DT_LINEAR, DT_VRAM, 4, 1);
  CHECK(t_cmd()[1] == 0 && vram[0] == 0x12345678u);   // GSP wrote it
  t_print("VRAM read");
  vram[0x100] = 1;
  PASS("c_vram_dma_write");   // reaching this line is the failure
}
