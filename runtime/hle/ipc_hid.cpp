// The input service "hid:USER" (docs/overnight/046-hid-shared-memory.md). Command headers:
// docs/reference/HID Services - 3dbrew.html; request and reply of each command: its own saved
// page, HID_<command> - 3dbrew.html; the shared memory: HID Shared Memory - 3dbrew.html. Input
// is not built yet (PLAN.md §4.6: it will come from the app): nothing writes the shared memory,
// so it reads as no button pressed, the circle pad centred and no touch (ledger A66). Only what
// the game's own run has asked for is answered.
#include <string.h>

#include "handles.h"
#include "ipc.h"

#include "svc_handlers.h"
#include "threads.h"

namespace {

// GetIPCHandles: the shared memory block and the five events, made by the first request. HID
// keeps one reference to each, as GSP does to its block: the input side will write the block
// and signal the events.
KObject* g_shared = nullptr;
KObject* g_events[5] = {};

// HID Shared Memory gives the layout's size as 0x2B0; a block is whole pages, and the game
// reserves one page for it (0x0030DCE8-0x0030DD00, the size 0x2B0 from 0x0041B628).
constexpr uint32_t kSharedSize = 0x1000;

// The gyroscope's calibration is the console's own; none is read from a console here, so these
// are chosen "ideal" values (ledger A67; docs/overnight/048-hid-gyroscope-calibration.md). The
// game computes, per axis, (positive - negative unit point) * (1/936), its constant at
// 0x004367CC, and divides the coefficient by it (0x004366C8-0x004367A8): with the unit points
// +468 and -468 that factor is exactly 1.0, so the game's per-axis rate is the coefficient
// itself. The coefficient 1/16 (exact in binary) makes 16 raw units one degree per second.
constexpr int16_t kUnitPoint = 468;
constexpr float kRawToDps = 0.0625f;
// GyroscopeLowCalibrateParam: nine s16 at offsets 0x0-0x10, in the page's order x, z, y, each
// as zero point, positive unit point, negative unit point; reply words 2-6 (20 bytes), so the
// last halfword is padding, zero.
constexpr int16_t kCalibrate[10] = {0, kUnitPoint, -kUnitPoint, 0, kUnitPoint, -kUnitPoint,
                                    0, kUnitPoint, -kUnitPoint, 0};

}  // namespace

void hid_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x000A0000: {  // GetIPCHandles (docs/reference/HID_GetIPCHandles - 3dbrew.html)
      // No request words. Reply: header, result, the descriptor 0x14000000 (six handles,
      // copied: IPC), the shared memory block, then the events of the PAD/touch sections (two),
      // the accelerometer, the gyroscope and the DebugPad. The game asks once (0x0041B5F0, site
      // 0x00423250), keeps words 3-8 (0x0042325C-0x00423288) and maps the block read-only.
      if (g_shared != nullptr) hle_stop("GetIPCHandles twice");
      g_shared = object_new(ObjKind::memory_block);
      g_shared->a = kSharedSize;   // a memory block's KObject::a is its size
      g_shared->c = 1;             // read-only, as the game maps it (0x0030DD28)
      object_retain(g_shared);
      cmd[0] = ipc_header(0xA, 1, 7);
      cmd[1] = 0;                  // result
      cmd[2] = 0x14000000;         // translate descriptor: six handles, copied
      cmd[3] = handle_open(g_shared);
      for (int i = 0; i < 5; ++i) {
        g_events[i] = object_new(ObjKind::event);
        g_events[i]->a = kResetOneshot;   // clear, ONESHOT: a choice, ledger A66
        object_retain(g_events[i]);
        cmd[4 + i] = handle_open(g_events[i]);
      }
      return;
    }
    case 0x00110000: {  // EnableAccelerometer (docs/reference/HID_EnableAccelerometer - 3dbrew.html)
      // No request words. Reply: header, result. The game sends it once (site 0x004370CC, from
      // 0x002FE094) and ignores the result. No sensor exists here: nothing is written (A66).
      cmd[0] = ipc_header(0x11, 1, 0);
      cmd[1] = 0;                  // result
      return;
    }
    case 0x00130000: {  // EnableGyroscopeLow (docs/reference/HID_EnableGyroscopeLow - 3dbrew.html)
      // No request words. Reply: header, result. The game sends it once (site 0x004232B4, from
      // 0x0041B8D4) and ignores the result. No sensor exists here: nothing is written (A66).
      cmd[0] = ipc_header(0x13, 1, 0);
      cmd[1] = 0;                  // result
      return;
    }
    case 0x00150000: {  // GetGyroscopeLowRawToDpsCoefficient
      // docs/reference/HID_GetGyroscopeLowRawToDpsCoefficient - 3dbrew.html: no request
      // words; reply header, result, word 2 a 32-bit float (ledger A67). The game asks once
      // (site 0x0044A590, from 0x00436724), a failure is fatal (0x00436730), and it divides by
      // the coefficient (0x00436774): it must not be zero.
      cmd[0] = ipc_header(0x15, 2, 0);
      cmd[1] = 0;                  // result
      memcpy(&cmd[2], &kRawToDps, 4);
      return;
    }
    case 0x00160000: {  // GetGyroscopeLowCalibrateParam
      // docs/reference/HID_GetGyroscopeLowCalibrateParam - 3dbrew.html: no request words;
      // reply header, result, words 2-6 the parameters (ledger A67). The game asks once
      // (site 0x0044A548, from 0x004366A4), a failure is fatal (0x004366AC), it copies 18 bytes
      // (0x0044A554-0x0044A560) and divides by each axis's positive - negative unit point.
      cmd[0] = ipc_header(0x16, 6, 0);
      cmd[1] = 0;                  // result
      memcpy(&cmd[2], kCalibrate, sizeof kCalibrate);
      return;
    }
    default:
      hle_stop("service hid:USER command 0x%08x", unsigned(cmd[0]));
  }
}
