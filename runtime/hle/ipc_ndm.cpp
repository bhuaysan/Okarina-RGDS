// The network daemon manager "ndm:u" (docs/overnight/049-ndm-suspend-scheduler.md). Command
// headers: docs/reference/NDM Services - 3dbrew.html; request and reply of each command: its own
// saved page, NDMU_<command> - 3dbrew.html. No network and no daemon exist here, so there is
// nothing to suspend (ledger A68). Only what the game's own run has asked for is answered.
// HLE-STATUS [ndm:u] partial: SuspendScheduler, result 0, no effect (A68)
#include "ipc.h"

#include "svc_handlers.h"

void ndm_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x00080040: {  // SuspendScheduler (docs/reference/NDMU_SuspendScheduler - 3dbrew.html)
      // Request word 1: 0 wait for completion, 1 perform in background. Reply: header, result.
      // The game asks once (0x00416B48, site 0x0041BB58), a failure is fatal (0x00416B4C), and
      // it writes only the low byte of word 1 (0x0041BB4C): the other three are leftovers, so
      // only that byte is read (A68). It asks to wait; with no daemon that is done at once.
      if ((cmd[1] & 0xFF) != 0) {
        hle_stop("ndm:u SuspendScheduler in background (word 1 0x%08x)", unsigned(cmd[1]));
      }
      cmd[0] = ipc_header(8, 1, 0);
      cmd[1] = 0;                  // result
      return;
    }
    default:
      hle_stop("service ndm:u command 0x%08x", unsigned(cmd[0]));
  }
}
