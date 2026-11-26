#include "vblank_test.h"

// Round 069 (review 136, survivor: kPdcCountMax 0x20 -> 0x1f): "Count (max 0x20 for PDC)": with
// 0x1E entries unread the VBlank pair makes the count 0x1F and then 0x20, both entries are
// written, and nothing stops. s_gsp_vblank_full pins 0x1F unread, where PDC1 would make 0x21.
void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  VB_QUEUE[1] = 0x1E;
  CHECK(vb_wait(vb_done) == 0);                       // every thread waits: a VBlank
  CHECK(vb_count == 0x20);                            // the 0x1E unread ones, PDC0 and PDC1
  CHECK(VB_QUEUE[0xC + 0x1E] == 2 && VB_QUEUE[0xC + 0x1F] == 3);
  CHECK(VB_QUEUE[0] == 0x20 && VB_QUEUE[1] == 0);     // the reader took all of them
  PASS("gsp_vblank_edge");
}
