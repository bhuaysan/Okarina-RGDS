// The YUV-to-RGB converter "y2r:u" (round 135). Command headers: docs/reference/Camera Services
// - 3dbrew.html, section y2r:u; request and reply of each command: its own saved page,
// Y2R_<command> - 3dbrew.html. The game opens it on its wake-up from the Home Menu (the
// main loop's HOME handler sub_0031BEBC, through 0x002DB3B8, unless it is open already) and
// closes it at the next HOME (0x002DB500). Its movie player (a Sheikah stone's vision) opens it
// too and sets up the transfer-end event (sub_004934D0). Only what the game's own run has asked
// for is answered.
// HLE-STATUS [y2r:u] partial: PingProcess, DriverInitialize, DriverFinalize, SetTransferEndInterrupt, GetTransferEndEvent, StopConversion, IsBusyConversion (never busy); no conversion; savestate: stored
#include "ipc.h"
#include "state.h"

#include "handles.h"
#include "svc_handlers.h"
#include "threads.h"

namespace {
bool g_driver = false;   // DriverInitialize was answered and DriverFinalize has not come yet
bool g_end_interrupt = false;   // SetTransferEndInterrupt: signal the event when a transfer ends
// GetTransferEndEvent: the event y2r signals at a transfer's end, made by the first request. y2r
// keeps one reference to it, as DSP does to its semaphore event.
KObject* g_end_event = nullptr;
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
    case 0x000D0040:  // SetTransferEndInterrupt (docs/reference/Y2R_SetTransferEndInterrupt - 3dbrew.html)
      // Word 1 "u8, 0 = Disable, 1 = Enable". The game enables it right after DriverInitialize
      // (0x004A40E8 from 0x002C1AB4, sub_004934D0) and again before every conversion
      // (sub_0049FD00); it then waits on the transfer-end event.
      if ((cmd[1] & 0xFF) > 1) hle_stop("y2r:u SetTransferEndInterrupt %u", unsigned(cmd[1] & 0xFF));
      g_end_interrupt = (cmd[1] & 0xFF) == 1;
      cmd[0] = ipc_header(0x0D, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x000F0000:  // GetTransferEndEvent (docs/reference/Y2R_GetTransferEndEvent - 3dbrew.html)
      // No words; reply word 3 "Event Handle" (word 2 the handle descriptor, a copy: 0, as the
      // other services' event replies). The game asks once after DriverInitialize
      // (sub_00497DC8 from sub_004934D0), closes a handle it had, keeps the new one and clears the
      // event (svc ClearEvent); it clears it again before each conversion (sub_0049FD00) and
      // waits on it after StartConversion (sub_004983EC).
      // ASSUMPTION: the event is STICKY; flips if the game is seen to wait on it twice for one
      // conversion without a ClearEvent between (its explicit clears suggest STICKY).
      if (g_end_event == nullptr) {
        g_end_event = object_new(ObjKind::event);
        g_end_event->a = kResetSticky;
        object_retain(g_end_event);
      }
      cmd[0] = ipc_header(0x0F, 1, 2);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // handle descriptor: one handle, copied
      cmd[3] = handle_open(g_end_event);
      return;
    case 0x00270000:  // StopConversion (docs/reference/Y2R_StopConversion - 3dbrew.html)
      // No words; the reply is the result. The game stops before setting up each conversion
      // (0x004A3F68 from sub_0049FD00) and then asks IsBusyConversion until it is 0. A
      // conversion here runs whole inside StartConversion, so none is ever under way.
      cmd[0] = ipc_header(0x27, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00280000:  // IsBusyConversion (docs/reference/Y2R_IsBusyConversion - 3dbrew.html)
      // No words; reply word 2 "u8, 0 = Not Busy, 1 = Busy". The game loops on it after
      // StopConversion (0x004A4014 from sub_0049FD00) until it reads 0. Never busy here: a
      // conversion is done when StartConversion's reply is written.
      cmd[0] = ipc_header(0x28, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // not busy
      return;
    default:
      hle_stop("service y2r:u command 0x%08x", unsigned(cmd[0]));
  }
}

// --- savestates (state.h, docs/savestate.md): the driver's flag, the transfer-end flag, and the
// transfer-end event (y2r's own reference, as an index) ------------------------------------
void y2r_state_account() { object_account(g_end_event); }
void y2r_state_save(StateY2r* s, StateY2rEvent* e) {
  s->driver = g_driver;
  e->end_interrupt = g_end_interrupt;
  e->end_event = state_index(g_end_event);
}
const char* y2r_state_check(const StateY2r& s, const StateY2rEvent& e, const StateObject* objects,
                            uint32_t n) {
  // The flags are bools; the event, made STICKY by GetTransferEndEvent, if there is one.
  const bool ok = s.driver <= 1 && e.end_interrupt <= 1 &&
                  state_index_ok(e.end_event, objects, n, ObjKind::event) &&
                  (e.end_event == kStateNone || objects[e.end_event].a == kResetSticky);
  return ok ? nullptr : "the y2r:u record is malformed";
}
void y2r_state_load(const StateY2r& s, const StateY2rEvent& e, KObject* const* objects) {
  g_driver = s.driver != 0;
  g_end_interrupt = e.end_interrupt != 0;
  g_end_event = state_object(e.end_event, objects);
}
