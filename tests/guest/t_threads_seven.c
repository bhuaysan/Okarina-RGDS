#include "guest_test.h"

// Round 047: the main thread and seven CreateThread calls are the eight thread-local blocks
// of the page, and all seven calls succeed with every thread alive (s_threads_ninth shows that
// the next one stops). The slot-limit stop prints the constant 8, so a limit one too low stops
// with the same text and is seen only by a program that gets this far - as the real run does.
static uint64_t stacks[7][64];
static uint32_t event;
static void blocker(uint32_t arg) {
  (void)arg;
  struct Regs w = {{0xFFFFFFFFu, (uint32_t)&event, 1, 0, 0xFFFFFFFFu, 0}};
  svc_call(0x25, &w);                                 // nobody signals it: the thread stays
}
void test_main(void) {
  struct Regs e = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x17, &e);
  event = e.r[1];
  uint32_t handles[7];
  for (uint32_t i = 0; i < 7; ++i) {
    struct Regs c = {{0x2F, (uint32_t)blocker, i, (uint32_t)(stacks[i] + 64), 0xFFFFFFFEu, 0}};
    svc_call(0x08, &c);                               // runs at once (outranks main), then waits
    CHECK(c.r[0] == 0 && c.r[1] != 0);
    handles[i] = c.r[1];
    for (uint32_t j = 0; j < i; ++j) CHECK(handles[j] != handles[i]);
  }
  PASS("threads_seven");
}
