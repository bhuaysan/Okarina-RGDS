// frames: 6
#include "apt_home_test.h"

// Round 132: the script's "3 HOME" (f_apt_notify.input) signals the notification event of APT
// Initialize at the idle of VBlank pair 3, with HID's events, after GSP's relay event (threads.cpp
// idle_vblank). Main counts the pairs by the reader's vb_done; a thread like the game's APT
// thread (0x0041BE2C, priority 0x2F) waits for the notification event and notes main's count:
// woken in the idle of pair 3, before main has counted that pair, it notes 2.
static volatile uint32_t frame, seen, count;
static uint64_t stack[256];

static void notified(uint32_t arg) {
  (void)arg;
  for (;;) {
    vb_wait(ah_notification);
    ah_clear(ah_notification);                        // STICKY (A44): cleared by the game
    seen = frame;
    count = count + 1;
  }
}

void test_main(void) {
  ah_setup(1);
  struct Regs t = {{0x2F, (uint32_t)notified, 0, (uint32_t)(stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &t);                                 // CreateThread
  CHECK(t.r[0] == 0);
  while (frame < 4) {
    vb_wait(vb_done);
    frame = frame + 1;
  }
  CHECK(count == 1 && seen == 2);
  PASS("apt_notify");
  for (;;) vb_wait(vb_done);
}
