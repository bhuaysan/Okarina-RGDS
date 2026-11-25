// Shared setup for the round 050 programs about the VBlank that GSP raises when no guest thread
// can run (ledger A69). Header only; every function is static inline.
#ifndef TESTS_GUEST_VBLANK_TEST_H
#define TESTS_GUEST_VBLANK_TEST_H
#include "gsp_test.h"

#define VB_QUEUE ((volatile uint8_t*)0x10000000u)    // client 0's interrupt queue
static uint32_t vb_relay;                             // the relay event
static uint32_t vb_done;                              // signalled by the reader, if not 0
static volatile uint32_t vb_seen[8], vb_count;        // the ids the reader took, in order
static uint64_t vb_stack[256];

static inline uint32_t vb_wait(uint32_t event) {      // WaitSynchronizationN, one, no timeout
  uint32_t h = event;
  struct Regs w = {{0xFFFFFFFFu, (uint32_t)&h, 1, 0, 0xFFFFFFFFu, 0}};
  svc_call(0x25, &w);
  return w.r[0];
}
// gsp::Gpu with the relay event registered (no rendering rights: "PDC interrupts are sent to
// all processes") and, if map, the shared memory mapped at 0x10000000 as the game maps it.
static inline void vb_setup(int map) {
  const uint32_t gsp = gsp_session();
  vb_relay = gsp_new_event();
  const uint32_t block = gsp_register(gsp, 1, 0, vb_relay);
  if (map) gsp_map(block);
}
// The game's interrupt thread in small (0x00401C24-0x00401DDC): wait for the relay event, take
// every queued id from the index on (index + 1 modulo 0x34, count - 1), then signal vb_done.
static inline void vb_reader(uint32_t arg) {
  (void)arg;
  for (;;) {
    vb_wait(vb_relay);
    while (VB_QUEUE[1] != 0) {
      const uint32_t i = VB_QUEUE[0];
      if (vb_count < 8) vb_seen[vb_count] = VB_QUEUE[0xC + i];
      vb_count = vb_count + 1;
      VB_QUEUE[0] = (uint8_t)(i + 1 == 0x34 ? 0 : i + 1);
      VB_QUEUE[1] = (uint8_t)(VB_QUEUE[1] - 1);
    }
    if (vb_done != 0) {
      struct Regs s = {{vb_done, 0, 0, 0, 0, 0}};
      svc_call(0x18, &s);                             // SignalEvent
    }
  }
}
static inline uint32_t vb_start_reader(void) {        // CreateThread; it runs at once and waits
  struct Regs c = {{0x2F, (uint32_t)vb_reader, 0, (uint32_t)(vb_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c);
  return c.r[0];
}
#endif  // TESTS_GUEST_VBLANK_TEST_H
