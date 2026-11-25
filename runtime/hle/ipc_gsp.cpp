// The graphics service "gsp::Gpu" (docs/overnight/035-gsp-acquire-relay.md). Command headers:
// docs/reference/GSP Services - 3dbrew.html; request and reply of each command: its own saved
// page. Only the commands the game's own run has asked for are answered.
#include "handles.h"
#include "ipc.h"

#include "svc_handlers.h"

namespace {

// AcquireRight was answered: this process holds the rendering rights (it is answered once).
bool g_right = false;

// RegisterInterruptRelayQueue: the game's event, which GSP signals when it has written an
// interrupt into the shared memory, and that shared memory block. GSP keeps one reference to
// each, as APT does to its events. Nothing signals the event yet. The block gets its memory
// when the game maps it (svc_map_memory_block); g_shared->b is then that address.
KObject* g_interrupt_event = nullptr;
KObject* g_shared = nullptr;

// The block holds the areas of up to four clients; the last command queue ends at
// 0x800 + 4 * 0x200 (docs/reference/GSP Shared Memory - 3dbrew.html, GSP Services: "a maximum
// of 4 processes"). The game maps 0x1000 bytes (0x00401AB0).
constexpr uint32_t kSharedSize = 0x1000;

}  // namespace

void gsp_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x00160042: {  // AcquireRight (docs/reference/GSPGPU_AcquireRight - 3dbrew.html)
      // Word 1 the flag ("normally zero"; non-zero asks for more hardware initialization),
      // 2 the descriptor 0x0, 3 the process handle. The game sends 0 and the current process
      // (site 0x0030DDD0). Only one process exists here, so nobody else holds the rights.
      if (g_right) hle_stop("AcquireRight twice");
      if (cmd[1] != 0 || cmd[2] != 0 || cmd[3] != kHandleCurrentProcess)
        hle_stop("AcquireRight flag 0x%x process 0x%08x", unsigned(cmd[1]), unsigned(cmd[3]));
      g_right = true;
      cmd[0] = ipc_header(0x16, 1, 0);
      cmd[1] = 0;               // result; the game does not read it (0x004017A8)
      return;
    }
    case 0x00130042: {  // RegisterInterruptRelayQueue
                        // (docs/reference/GSPGPU_RegisterInterruptRelayQueue - 3dbrew.html)
      // Word 1 the flags, 2 the descriptor 0x0, 3 the event handle. The game sends flags 1
      // and an event it has just made (sites 0x0040211C, 0x00401A00).
      if (g_interrupt_event != nullptr) hle_stop("RegisterInterruptRelayQueue twice");
      KObject* event = handle_get(cmd[3], ObjKind::event);
      if (cmd[1] != 1 || cmd[2] != 0 || event == nullptr)
        hle_stop("RegisterInterruptRelayQueue flags 0x%x handle 0x%08x", unsigned(cmd[1]),
                 unsigned(cmd[3]));
      object_retain(event);
      g_interrupt_event = event;
      g_shared = object_new(ObjKind::memory_block);
      g_shared->a = kSharedSize;   // a memory block's KObject::a is its size
      object_retain(g_shared);
      // Result 0 and thread index 0, the first and only client (ledger A52). The game takes
      // the index as its client id in the shared memory and maps the block next.
      cmd[0] = ipc_header(0x13, 2, 2);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // GSP module thread index
      cmd[3] = 0;               // translate descriptor 0x0: one handle, copied (reference, IPC)
      cmd[4] = handle_open(g_shared);
      return;
    }
    default:
      hle_stop("service gsp::Gpu command 0x%08x", unsigned(cmd[0]));
  }
}
