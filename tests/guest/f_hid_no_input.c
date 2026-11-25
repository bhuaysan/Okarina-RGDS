// frames: 4
#include "hid_test.h"
#include "vblank_test.h"

// Round 056 (card a): without --input-script HID writes nothing at a frame and signals no event
// (ledger A66 unchanged, A81): after three VBlank pairs the mapped block still reads as zeros.
void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  const uint32_t hid = hid_session();
  CHECK(hid_ipc_handles(hid) == 0);
  CHECK(hid_map(t_cmd()[3], 1) == 0);
  const volatile uint32_t* shared = (const volatile uint32_t*)0x10002000u;
  for (uint32_t k = 1; k <= 3; ++k) {
    CHECK(vb_wait(vb_done) == 0);                     // the reader took frame k's pair
    for (int i = 0; i < 0x400; ++i) CHECK(shared[i] == 0);
  }
  PASS("hid_no_input");
  for (;;) vb_wait(vb_done);                          // frame 4, then END
}
