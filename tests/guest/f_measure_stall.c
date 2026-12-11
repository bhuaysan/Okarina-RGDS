// frames: 4
#include "cfg_test.h"
#include "dma_test.h"

// Spike S43: --measure's STALL line (capture.cpp, stall_check) names a frame whose game time
// reaches 30 ms. Under --capture --measure 1 (tests/guest/run.sh) frame 1 spins in a loop of
// the program's own, far longer than 30 ms under qemu-arm, so it has a STALL line, and its
// process user time is most of its game time (the loop is busy, not blocked). The other frames
// have nothing to do; the check does not ask for their absence, which would depend on the host's
// load. Without --measure no STALL line is printed.

static void dma_and_two_idles(void) {
  dma_entry(GSP_QUEUE[0], DT_LINEAR, DT_VRAM + 0x100, 0x40, 0);
  GSP_QUEUE[1] = 1;
  CHECK(gsp_trigger(dt_gsp) == 0);
  CHECK(vb_wait(vb_done) == 0);                       // the idle that delivers the DMA's end
  CHECK(vb_wait(vb_done) == 0);                       // the idle that raises the VBlank pair
}

void test_main(void) {
  dt_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  dma_and_two_idles();                                // frame 0 ends
  // frame 1: the busy stall, in registers only (a store near the code would make qemu-arm
  // retranslate it at every iteration)
  for (uint32_t i = 0; i < 100000000u; ++i) __asm__ volatile("" : "+r"(i));
  dma_and_two_idles();                                // frame 1 ends
  dma_and_two_idles();                                // frame 2 ends
  PASS("measure_stall");
  for (;;) vb_wait(vb_done);                          // the next idle is the END
}
