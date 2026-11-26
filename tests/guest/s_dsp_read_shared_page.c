// expect-stop: ReadPipeIfPossible buffer 0x1ff81000+0x2: read-only memory
#include "dsp_edge_test.h"
// Card 071: the shared page is read-only to the game. Before the card the pipe's copy faulted in
// the handler (exit 139).
void test_main(void) {
  uint32_t event;
  const uint32_t dsp = dsp_ready(&event);
  dsp_write_pipe(dsp, 2, 0);
  dsp_read_raw(dsp, 2, 0, 2, (2u << 14) | 2, 0x1FF81000u);
  PASS("s_dsp_read_shared_page");   // reaching this line is the failure
}
