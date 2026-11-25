#include "gsp_test.h"

// Round 039: a full queue (count 15, the largest the game lets itself enqueue: it refuses at
// 15 or more already queued, so 15 is the legal top) runs all 15 entries and leaves the index
// where it began. One entry's list ends at its first size 0 although a later pair is bad:
// the list stops there, it does not skip that pair (GSP Shared Memory: size 0 ends the list).
void test_main(void) {
  const uint32_t gsp = gsp_mapped(1);
  for (uint32_t i = 0; i < 15; ++i) GSP_ENTRY(i)[0] = 5;
  volatile uint32_t* e = GSP_ENTRY(4);
  e[1] = 0x10000900u; e[2] = 0;                       // the list ends here
  e[3] = 0; e[4] = 0x10;                              // a buffer at address 0: never looked at
  GSP_QUEUE[1] = 15;
  CHECK(gsp_trigger(gsp) == 0 && t_cmd()[1] == 0);
  CHECK(GSP_QUEUE[0] == 0 && GSP_QUEUE[1] == 0);      // 15 commands, index 15 wraps to 0
  PASS("gsp_queue_full");
}
