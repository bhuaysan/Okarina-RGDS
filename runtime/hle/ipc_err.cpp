// The error display port "err:f" (ErrDisp). docs/reference/IPC - 3dbrew.html: "The two global
// ports usually found on retail are "srv:" (service manager) and "err:f" (ErrDisp)"; the game
// reaches it with ConnectToPort, not through srv: (svc_ipc.cpp). Request and reply of Throw:
// docs/reference/ERR_Throw - 3dbrew.html.
// The game connects to it only to report a fatal error: its handler 0x00422E80 connects on its
// first use (site 0x00422F10 -> ConnectToPort at 0x002FA7BC) and is entered from 0x003351B4,
// which stores type 0 (Generic), the failed result at +4 and the caller's lr as the PC at +8.
// ErrDisp then shows the error screen and the program does not go on: here that is a STOP naming
// what the game reported, never a reply the game would continue from.
// HLE-STATUS [err:f] partial: Throw stops with the reported type, result and PC
#include "ipc.h"

#include "svc_handlers.h"

void err_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x00010800: {  // Throw (docs/reference/ERR_Throw - 3dbrew.html)
      // Words 1-32: FatalErrInfo. Byte 0 the FatalErrType (0 Generic ... 5 Logged), word at
      // +0x4 the result code, word at +0x8 the PC address.
      const uint32_t type = cmd[1] & 0xFF, result = cmd[2], pc = cmd[3];
      hle_stop("err:f Throw: the game reports a fatal error, type %u, result 0x%08x, pc 0x%08x",
               unsigned(type), unsigned(result), unsigned(pc));
    }
    default:
      hle_stop("service err:f command 0x%08x", unsigned(cmd[0]));
  }
}
