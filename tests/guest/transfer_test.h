// Shared setup for the round 051 programs about GX command 3, DisplayTransfer (ledgers A71,
// A72). Header only; every function is static inline. The reader thread is round 050's.
#ifndef TESTS_GUEST_TRANSFER_TEST_H
#define TESTS_GUEST_TRANSFER_TEST_H
#include "vblank_test.h"

#define DT_VRAM 0x1F000000u                           // VRAM, 0x600000 bytes (Memory layout)
#define DT_LINEAR 0x14000000u                         // 0x2000 bytes, committed by dt_setup
#define DT_DIM(w, h) ((uint32_t)(h) << 16 | (uint32_t)(w))
static uint32_t dt_gsp;

// Linear memory, then gsp::Gpu with the rendering rights (if rights), the relay event vb_relay
// registered and the shared memory mapped at 0x10000000, as the game does it.
static inline void dt_setup(int rights) {
  struct Regs l = {{0x10003, 0, 0, 0x2000, 3, 0}};    // ControlMemory: commit linear memory
  svc_call(0x01, &l);
  dt_gsp = gsp_session();
  if (rights) gsp_acquire(dt_gsp, 0, 0, 0xFFFF8001u);
  vb_relay = gsp_new_event();
  gsp_map(gsp_register(dt_gsp, 1, 0, vb_relay));
}
// A DisplayTransfer in GX queue entry n, with the game's header (byte 3 "fail if busy").
static inline void dt_entry(uint32_t n, uint32_t src, uint32_t dst, uint32_t in, uint32_t out,
                            uint32_t flags) {
  volatile uint32_t* e = GSP_ENTRY(n);
  e[0] = 0x01000103u;
  e[1] = src; e[2] = dst; e[3] = in; e[4] = out; e[5] = flags; e[6] = 0; e[7] = 0;
}
// One transfer in entry 0 of a fresh queue, then TriggerCmdReqQueue: for the s_ programs.
static inline void dt_one(uint32_t src, uint32_t dst, uint32_t in, uint32_t out,
                          uint32_t flags) {
  dt_entry(0, src, dst, in, out, flags);
  GSP_QUEUE[1] = 1;
  gsp_trigger(dt_gsp);
}
// A TextureCopy (GX command 4) in GX queue entry n: word 3 the size, 4 and 5 "Line width |
// (gap << 16)" in 16-byte units, 6 the flags (GSP Shared Memory), with the game's header.
#define TC_DIM(width, gap) ((uint32_t)(gap) << 16 | (uint32_t)(width))
static inline void tc_entry(uint32_t n, uint32_t src, uint32_t dst, uint32_t size, uint32_t in,
                            uint32_t out, uint32_t flags) {
  volatile uint32_t* e = GSP_ENTRY(n);
  e[0] = 0x01000104u;
  e[1] = src; e[2] = dst; e[3] = size; e[4] = in; e[5] = out; e[6] = flags; e[7] = 0;
}
static inline void tc_one(uint32_t src, uint32_t dst, uint32_t size, uint32_t in, uint32_t out,
                          uint32_t flags) {
  tc_entry(0, src, dst, size, in, out, flags);
  GSP_QUEUE[1] = 1;
  gsp_trigger(dt_gsp);
}
#endif  // TESTS_GUEST_TRANSFER_TEST_H
