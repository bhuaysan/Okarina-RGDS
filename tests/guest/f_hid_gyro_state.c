// frames: 14
#include "hid_test.h"
#include "vblank_test.h"

// Round 210: the gyroscope ring across a savestate (tests/guest/state_services.sh). Turns of 3.05
// and 1.53 value steps a frame (f_hid_gyro_state.input) are written only once the carry holds 5
// steps, so the values at each frame depend on the carry, the index on the update count and the
// held turn on the script's line. Each frame main prints "debug: gyro <index> <w0> <w1> <w2>" (hex)
// of the entry written first in that pair; a load that lost any of them prints other lines.
static char* hex(char* p, uint32_t v) {
  for (int s = 28; s >= 0; s -= 4) *p++ = "0123456789abcdef"[(v >> s) & 15];
  return p;
}

void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  const uint32_t hid = hid_session();
  CHECK(hid_ipc_handles(hid) == 0);
  CHECK(hid_map(t_cmd()[3], 1) == 0);
  t_cmd()[0] = 0x00130000u;                           // EnableGyroscopeLow, before frame 1
  CHECK(hid_send(hid) == 0);
  const volatile uint8_t* g = (const volatile uint8_t*)0x10002000u + 0x158;
  static char line[64] = "gyro ";
  for (uint32_t k = 1; k <= 13; ++k) {
    CHECK(vb_wait(vb_done) == 0);
    const uint32_t index = *(const volatile uint32_t*)(g + 0x10);
    const volatile int16_t* e = (const volatile int16_t*)(g + 0x20 + 6 * ((index + 31) % 32));
    CHECK(index == (2 * k - 1) % 32);
    char* p = hex(line + 5, index);
    for (int w = 0; w < 3; ++w) {
      *p++ = ' ';
      p = hex(p, (uint32_t)(int32_t)e[w]);
    }
    *p = 0;
    t_print(line);
  }
  PASS("hid_gyro_state");
  for (;;) vb_wait(vb_done);
}
