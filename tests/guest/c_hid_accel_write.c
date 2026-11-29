#include "hid_test.h"
#include "vblank_test.h"

// Falsifier of round 146: HID's block stays read-only for the game after the accelerometer's
// update of a frame too (ledger A81: writable only while no guest thread runs), also without an
// input source, where that update is the only write of the frame. After EnableAccelerometer and
// two frames the section at +0x108 holds a tick; then a write must kill the process (SIGSEGV).
// tests/run.sh wants exit 139, the c_ kind's line "debug: VRAM read" and no PASS.
void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  const uint32_t hid = hid_session();
  CHECK(hid_ipc_handles(hid) == 0);
  CHECK(hid_map(t_cmd()[3], 1) == 0);
  volatile uint32_t* shared = (volatile uint32_t*)0x10002000u;
  t_cmd()[0] = 0x00110000u;                           // EnableAccelerometer
  CHECK(hid_send(hid) == 0);
  CHECK(vb_wait(vb_done) == 0);
  CHECK(vb_wait(vb_done) == 0);                       // two frames: the section was written
  CHECK((shared[0x108 / 4] | shared[0x10C / 4]) != 0);
  t_print("VRAM read");
  shared[0x108 / 4] = 0;
  PASS("c_hid_accel_write");   // reaching this line is the failure
}
