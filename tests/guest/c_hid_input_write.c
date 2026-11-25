#include "hid_test.h"
#include "vblank_test.h"

// Round 056 (card a): HID's block stays read-only for the game after the PAD write of a frame
// (ledger A81: writable only while no guest thread runs). With tests/guest/c_hid_input_write.input
// the first frame holds A; once the reader has taken that frame, the block has it and a write
// must kill the process (SIGSEGV). tests/run.sh wants exit 139, the c_ kind's line
// "debug: VRAM read" (here: the block was read) and no PASS.
void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  const uint32_t hid = hid_session();
  CHECK(hid_ipc_handles(hid) == 0);
  CHECK(hid_map(t_cmd()[3], 1) == 0);
  volatile uint32_t* shared = (volatile uint32_t*)0x10002000u;
  CHECK(vb_wait(vb_done) == 0);                       // frame 1 has been written
  CHECK(shared[0x1C / 4] == 1);                       // A is held
  t_print("VRAM read");
  shared[0x1C / 4] = 0;
  PASS("c_hid_input_write");   // reaching this line is the failure
}
