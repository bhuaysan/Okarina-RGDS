// Shared setup for the round 054 programs about VRAM (ledger A76) and GX command 0, RequestDMA
// (ledger A77). Header only; every function is static inline. Setup and reader are round 051's.
#ifndef TESTS_GUEST_DMA_TEST_H
#define TESTS_GUEST_DMA_TEST_H
#include "transfer_test.h"

// A RequestDMA in GX queue entry n, with the game's header (byte 3 "fail if busy").
static inline void dma_entry(uint32_t n, uint32_t src, uint32_t dst, uint32_t size,
                             uint32_t flush) {
  volatile uint32_t* e = GSP_ENTRY(n);
  e[0] = 0x01000100u;
  e[1] = src; e[2] = dst; e[3] = size; e[4] = 0; e[5] = 0; e[6] = 0; e[7] = flush;
}
// One RequestDMA in entry 0 of a fresh queue, then TriggerCmdReqQueue: for the s_ programs.
static inline void dma_one(uint32_t src, uint32_t dst, uint32_t size, uint32_t flush) {
  dma_entry(0, src, dst, size, flush);
  GSP_QUEUE[1] = 1;
  gsp_trigger(dt_gsp);
}
#endif  // TESTS_GUEST_DMA_TEST_H
