// The YUV-to-RGB converter "y2r:u" (round 135). Command headers: docs/reference/Camera Services
// - 3dbrew.html, section y2r:u; request and reply of each command: its own saved page,
// Y2R_<command> - 3dbrew.html. The game opens it only on its wake-up from the Home Menu (the
// main loop's HOME handler sub_0031BEBC, through 0x002DB3B8, unless it is open already) and
// closes it at the next HOME (0x002DB500); it converts nothing in the frames seen. Only what
// the game's own run has asked for is answered.
// HLE-STATUS [y2r:u] partial: PingProcess, DriverInitialize, DriverFinalize; no conversion; savestate: stored
#include "ipc.h"
#include "state.h"

#include "svc_handlers.h"

namespace {
bool g_driver = false;   // DriverInitialize was answered and DriverFinalize has not come yet
}

void y2r_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x002A0000:  // PingProcess (docs/reference/Y2R_PingProcess - 3dbrew.html)
      // No words; reply word 2 "u8, Connected Number". The game asks right after opening the
      // service (0x0047DE3C from 0x002DB454), reads the byte, and goes on to DriverInitialize
      // only when it is 0 or 1 (0x002DB4A0-0x002DB4A8); otherwise it closes the session again.
      // ASSUMPTION: the Connected Number counts the processes connected to y2r, here only the
      // game: 1; flips if a 3DS is seen to answer an application's ping otherwise.
      cmd[0] = ipc_header(0x2A, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = 1;               // Connected Number
      return;
    case 0x002B0000:  // DriverInitialize (docs/reference/Y2R_DriverInitialize - 3dbrew.html)
      // No words; the reply is the result. The game sends it after the ping (0x0047DEAC from
      // 0x002DB4C8) and marks the service open on success. Nothing is converted here: no state
      // but the flag.
      if (g_driver) hle_stop("y2r:u DriverInitialize twice");
      g_driver = true;
      cmd[0] = ipc_header(0x2B, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x002C0000:  // DriverFinalize (docs/reference/Y2R_DriverFinalize - 3dbrew.html)
      // No words; the reply is the result. The game sends it before it closes the session at
      // HOME (0x0047DE7C from 0x002DB518).
      if (!g_driver) hle_stop("y2r:u DriverFinalize before DriverInitialize");
      g_driver = false;
      cmd[0] = ipc_header(0x2C, 1, 0);
      cmd[1] = 0;               // result
      return;
    default:
      hle_stop("service y2r:u command 0x%08x", unsigned(cmd[0]));
  }
}

// --- savestates (state.h, docs/savestate.md): the driver's flag is all y2r:u keeps -----------
void y2r_state_save(StateY2r* s) { s->driver = g_driver; }
const char* y2r_state_check(const StateY2r& s) { return s.driver <= 1 ? nullptr : "the y2r:u record is malformed"; }
void y2r_state_load(const StateY2r& s) { g_driver = s.driver != 0; }
