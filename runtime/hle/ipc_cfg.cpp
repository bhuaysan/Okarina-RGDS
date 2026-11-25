// The configuration service "cfg:u" (docs/overnight/042-cfg-sound.md). Command headers:
// docs/reference/Config Services - 3dbrew.html; request and reply of each command: its own saved
// page; the blocks: docs/reference/Config Savegame - 3dbrew.html. Only what the game's own run
// has asked for is answered.
#include "ipc.h"

#include "svc_handlers.h"

namespace {

// Block 0x00070001, "Sound output mode (mono=0, stereo=1, surround=2)", 1 byte (Config
// Savegame). The emulated console is set to stereo (ledger A61).
constexpr uint8_t kSoundOutputMode = 1;

}  // namespace

void cfg_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x00010082: {  // GetConfigInfoBlk2 (docs/reference/CfgS_GetConfigInfoBlk2 - 3dbrew.html)
      // Word 1 the size, 2 the block ID, 3 (size << 4) | 12, 4 the output buffer; "the above
      // input size field must match the size field for the corresponding block entry". Reply:
      // header and result. The game sends it through 0x00435F8C (site 0x00435FC0) and reads
      // only the result. Only block 0x00070001 (size 1) is answered, asked from 0x0043719C.
      const uint32_t size = cmd[1], id = cmd[2], desc = cmd[3], addr = cmd[4];
      if (id != 0x00070001 || size != 1 || desc != ((1u << 4) | 12))
        hle_stop("GetConfigInfoBlk2 block 0x%08x size 0x%x descriptor 0x%08x", unsigned(id),
                 unsigned(size), unsigned(desc));
      if (!guest_range_ok(addr, 1)) hle_stop("GetConfigInfoBlk2 buffer 0x%08x", unsigned(addr));
      *reinterpret_cast<uint8_t*>(addr) = kSoundOutputMode;
      cmd[0] = ipc_header(0x1, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    default:
      hle_stop("service cfg:u command 0x%08x", unsigned(cmd[0]));
  }
}
