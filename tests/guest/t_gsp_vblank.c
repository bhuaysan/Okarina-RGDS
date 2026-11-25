#include "vblank_test.h"

// Round 050: when no guest thread can run, GSP queues PDC0 (id 2), then PDC1 (id 3), the
// VBlank of the top and the bottom screen, after the unread entries of client 0's interrupt
// queue, and signals the relay event (ledger A69). A reader thread like the game's takes them
// and wakes main, which waits for that; main's next wait raises the next pair.
void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  CHECK(vb_count == 0 && VB_QUEUE[1] == 0);           // none is raised while main can run
  CHECK(vb_wait(vb_done) == 0);                       // every thread waits: a VBlank
  CHECK(vb_count == 2 && vb_seen[0] == 2 && vb_seen[1] == 3);   // PDC0, then PDC1
  CHECK(VB_QUEUE[0] == 2 && VB_QUEUE[1] == 0);        // the reader took both
  CHECK(VB_QUEUE[2] == 0 && VB_QUEUE[3] == 0);        // missed others, flags: untouched
  for (uint32_t i = 4; i < 0xC; ++i) CHECK(VB_QUEUE[i] == 0);   // the missed-PDC counters
  VB_QUEUE[0] = 0x33;                                 // as if 0x33 entries had been read
  CHECK(vb_wait(vb_done) == 0);                       // main ran in between: the next one
  CHECK(vb_count == 4 && vb_seen[2] == 2 && vb_seen[3] == 3);
  CHECK(VB_QUEUE[0xC + 0x33] == 2 && VB_QUEUE[0xC] == 3);   // the last entry, then 0x34 wraps
  CHECK(VB_QUEUE[0] == 1 && VB_QUEUE[1] == 0);
  PASS("gsp_vblank");
}
