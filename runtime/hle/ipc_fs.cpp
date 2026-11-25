// The file system service "fs:USER" (docs/overnight/026-mutex-recursion.md). Command headers:
// docs/reference/Filesystem services - 3dbrew.html; request and reply of each command: its own
// saved page. Only the commands the game's own run has asked for are answered.
#include "ipc.h"

#include "svc_handlers.h"

void fs_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x08010002:  // Initialize (docs/reference/FS_Initialize - 3dbrew.html)
      // Request word 1 "Must be value 32 (ProcessId Header)": descriptor 0x20, "Let kernel set
      // value to calling process ProcessID" in word 2 (docs/reference/IPC - 3dbrew.html,
      // Handle Translation). The reply is the header and the result code (the page, Response).
      if (cmd[1] != 0x20) hle_stop("fs:USER Initialize word 1 0x%08x", unsigned(cmd[1]));
      cmd[0] = ipc_header(0x801, 1, 0);
      cmd[1] = 0;   // result
      return;
    default:
      hle_stop("service fs:USER command 0x%08x", unsigned(cmd[0]));
  }
}
