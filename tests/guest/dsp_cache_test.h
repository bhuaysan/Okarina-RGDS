// Shared setup for the programs about dsp::DSP FlushDataCache (0x00130082) and
// InvalidateDCache (0x00140082): docs/reference/DSP_FlushDataCache - 3dbrew.html and
// DSP_InvalidateDCache - 3dbrew.html.
// Header only; every function is static inline.
#ifndef TESTS_GUEST_DSP_CACHE_TEST_H
#define TESTS_GUEST_DSP_CACHE_TEST_H
#include "dsp_test.h"

#define DC_LINEAR 0x14000000u                         // 0x2000 bytes, committed by dc_linear
static inline void dc_linear(void) {                  // ControlMemory: commit linear memory
  struct Regs l = {{0x10003, 0, 0, 0x2000, 3, 0}};
  svc_call(0x01, &l);
}
// Word 1 the address, 2 the size, 3 "Value zero", 4 the KProcess handle; the reply in t_cmd().
static inline uint32_t dc_call(uint32_t dsp, uint32_t header, uint32_t addr, uint32_t size,
                               uint32_t word3, uint32_t process) {
  uint32_t* cmd = t_cmd();
  cmd[0] = header; cmd[1] = addr; cmd[2] = size; cmd[3] = word3; cmd[4] = process;
  return dsp_send(dsp);
}
#endif  // TESTS_GUEST_DSP_CACHE_TEST_H
