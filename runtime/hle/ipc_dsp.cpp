// The audio service "dsp::DSP" (docs/overnight/040-dsp-load.md). Command headers:
// docs/reference/DSP Services - 3dbrew.html; request and reply of each command: its own saved
// page, DSP_<command> - 3dbrew.html. Audio is not built (PLAN.md §6.1, risk R4): the DSP runs
// nothing. Only the commands the game sends before its first pipe write are answered.
#include "handles.h"
#include "ipc.h"

#include "svc_handlers.h"
#include "threads.h"

namespace {

// LoadComponent was answered: the component counts as loaded (it is answered once).
bool g_loaded = false;

// RegisterInterruptEvents: the game's event for interrupt 2 (pipes), channel 2 (audio). DSP
// keeps one reference, as GSP does to its relay event. Nothing signals it: no DSP runs.
KObject* g_pipe_event = nullptr;

// GetSemaphoreEventHandle: the event of the DSP semaphore, made by the first request. DSP keeps
// one reference; the game gets a handle (ledger A57).
KObject* g_semaphore_event = nullptr;

}  // namespace

void dsp_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x001100C2: {  // LoadComponent (docs/reference/DSP_LoadComponent - 3dbrew.html)
      // Word 1 the size, 2 the program mask, 3 the data mask (both "observed 0x00FF", u16: the
      // game writes only the low half, 0x002FA7F0 and 0x002FA7F8), 4 (size << 4) | 0xA, a
      // mapped buffer the DSP reads (IPC, Buffer Mapping Translation), 5 the component. The
      // game sends its component from its own data, site 0x002FA810 (caller 0x00422E54).
      const uint32_t size = cmd[1], desc = cmd[4], addr = cmd[5];
      if (g_loaded) hle_stop("LoadComponent twice");
      if ((cmd[2] & 0xFFFF) != 0xFF || (cmd[3] & 0xFFFF) != 0xFF || size == 0 ||
          size > 0x0FFFFFFF || desc != ((size << 4) | 0xA))
        hle_stop("LoadComponent size 0x%x masks 0x%x 0x%x descriptor 0x%08x", unsigned(size),
                 unsigned(cmd[2] & 0xFFFF), unsigned(cmd[3] & 0xFFFF), unsigned(desc));
      if (!guest_range_ok(addr, size))
        hle_stop("LoadComponent buffer 0x%08x+0x%x", unsigned(addr), unsigned(size));
      // The component is RSA-signed DSP firmware; it is not read or run here. "Loaded" = 1:
      // with 0 the game's next step fails and ends in its fatal path (0x002FA290, ledger A56).
      g_loaded = true;
      cmd[0] = ipc_header(0x11, 2, 2);
      cmd[1] = 0;               // result
      cmd[2] = 1;               // component loaded
      cmd[3] = desc;            // the buffer descriptor and address come back (the page)
      cmd[4] = addr;
      return;
    }
    case 0x00150082: {  // RegisterInterruptEvents
                        // (docs/reference/DSP_RegisterInterruptEvents - 3dbrew.html)
      // Word 1 the interrupt, 2 the channel, 3 the descriptor 0x0, 4 the event (0 unregisters).
      // "Interrupts with interupt=2 are related to pipes", channel 2 is AUDIO (the page
      // DSP_WriteProcessPipe). The game sends 2, 2 and a STICKY event it has just made (site
      // 0x002DCECC, caller 0x002FA308). Unregistering and every other interrupt or channel stop.
      KObject* event = handle_get(cmd[4], ObjKind::event);
      if (cmd[1] != 2 || cmd[2] != 2 || cmd[3] != 0 || event == nullptr)
        hle_stop("RegisterInterruptEvents interrupt %u channel %u handle 0x%08x",
                 unsigned(cmd[1]), unsigned(cmd[2]), unsigned(cmd[4]));
      if (g_pipe_event != nullptr) hle_stop("RegisterInterruptEvents twice");
      object_retain(event);
      g_pipe_event = event;
      cmd[0] = ipc_header(0x15, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x00160000: {  // GetSemaphoreEventHandle
                        // (docs/reference/DSP_GetSemaphoreEventHandle - 3dbrew.html)
      // The game asks once (site 0x0045386C, caller 0x002FA340) and keeps the handle.
      if (g_semaphore_event != nullptr) hle_stop("GetSemaphoreEventHandle twice");
      g_semaphore_event = object_new(ObjKind::event);
      g_semaphore_event->a = kResetOneshot;   // clear, ONESHOT: a choice, ledger A57
      object_retain(g_semaphore_event);
      cmd[0] = ipc_header(0x16, 1, 2);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // "Zero": descriptor 0x0, one handle, copied (IPC)
      cmd[3] = handle_open(g_semaphore_event);
      return;
    }
    case 0x00170040: {  // SetSemaphoreMask (docs/reference/DSP_SetSemaphoreMask - 3dbrew.html)
      // Word 1 the mask, a halfword: the game writes only the low half (0x00453830). It sends
      // 0x2000 (caller 0x002FA35C) and does not read the result. No DSP reads the mask.
      if ((cmd[1] & 0xFFFF) != 0x2000)
        hle_stop("SetSemaphoreMask 0x%x", unsigned(cmd[1] & 0xFFFF));
      cmd[0] = ipc_header(0x17, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    default:
      hle_stop("service dsp::DSP command 0x%08x", unsigned(cmd[0]));
  }
}
