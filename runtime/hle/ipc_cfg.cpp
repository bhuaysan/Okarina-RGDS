// The configuration service "cfg:u" (docs/overnight/042-cfg-sound.md). Command headers:
// docs/reference/Config Services - 3dbrew.html; request and reply of each command: its own saved
// page; the blocks: docs/reference/Config Savegame - 3dbrew.html. Only what the game's own run
// has asked for is answered.
// HLE-STATUS [cfg:u] partial: three config blocks and the region (A61); region and language per title (runtime/guest/title.h)
#include <string.h>

#include "ipc.h"
#include "svc_handlers.h"

namespace {

// The blocks the game reads, each with its size and data from Config Savegame (ledger A61).
struct Block {
  uint32_t id;
  uint32_t size;
  const void* data;
};
// 0x00070001, "Sound output mode (mono=0, stereo=1, surround=2)", 1 byte: stereo.
constexpr uint8_t kSoundOutputMode = 1;
// 0x000A0002, "Language", 1 byte (Languages: 0 JP, 1 EN, 2 FR, ...): the title's (cfg_title_set).
uint8_t g_language = 0;
// 0x00050005, "Stereo display settings", 0x20 bytes: eight floats, "All values are hard-coded
// in cfg module", given on the page as these literals. The game reads offsets 0x0C and 0x10
// (0x00300CC0, 0x00418110).
constexpr float kStereoDisplay[8] = {62.0f, 289.0f, 76.80f, 46.08f, 10.0f, 5.0f, 55.58f, 21.57f};
constexpr Block kBlocks[] = {
    {0x00070001, 1, &kSoundOutputMode},                  // from 0x0043719C (audio start-up)
    {0x000A0002, 1, &g_language},                        // from 0x0041B4F8 (0x00419EB8)
    {0x00050005, sizeof kStereoDisplay, kStereoDisplay}, // from 0x004180D0
};

// SecureInfo region (Nandrw_sys_SecureInfo_A: 0 JPN, 1 USA, 2 EUR): the title's (cfg_title_set);
// USA Rev 1's is 1, a USA console (ledger A61).
uint32_t g_region = 0;
// Whether the image has a title row; without one the region and the language stop by name.
bool g_title_known = false;
uint64_t g_image_hash = 0;

void need_title(const char* what) {
  if (!g_title_known)
    hle_stop("cfg:u %s: image 0x%016llx is not a known title (runtime/guest/title.cpp)", what,
             (unsigned long long)g_image_hash);
}

}  // namespace

void cfg_title_set(bool known, uint64_t image_hash, uint8_t region, uint8_t language) {
  g_title_known = known;
  g_image_hash = image_hash;
  g_region = region;
  g_language = language;
}

void cfg_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x00010082: {  // GetConfigInfoBlk2 (docs/reference/CfgS_GetConfigInfoBlk2 - 3dbrew.html)
      // Word 1 the size, 2 the block ID, 3 (size << 4) | 12, 4 the output buffer; "the above
      // input size field must match the size field for the corresponding block entry". Reply:
      // header and result. The game sends it through 0x00435F8C (site 0x00435FC0). Only the
      // blocks in kBlocks are answered, each with its own size.
      const uint32_t size = cmd[1], id = cmd[2], desc = cmd[3], addr = cmd[4];
      const Block* block = nullptr;
      for (const Block& b : kBlocks)
        if (b.id == id) block = &b;
      if (block == nullptr || size != block->size || desc != ((size << 4) | 12))
        hle_stop("GetConfigInfoBlk2 block 0x%08x size 0x%x descriptor 0x%08x", unsigned(id),
                 unsigned(size), unsigned(desc));
      if (!guest_range_ok(addr, size))   // the whole buffer, not only its first byte
        hle_stop("GetConfigInfoBlk2 buffer 0x%08x", unsigned(addr));
      if (!guest_range_writable(addr, size))   // card 071: the copy below would fault
        hle_stop("GetConfigInfoBlk2 buffer 0x%08x: read-only memory", unsigned(addr));
      if (block->data == &g_language) need_title("GetConfigInfoBlk2 language");
      memcpy(reinterpret_cast<void*>(addr), block->data, size);
      cmd[0] = ipc_header(0x1, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x00020000: {  // SecureInfoGetRegion
                        // (docs/reference/Cfg_SecureInfoGetRegion - 3dbrew.html)
      // No request words. Reply: header, result, word 2 the u8 region (SecureInfo offset
      // 0x100; values: docs/reference/Nandrw_sys_SecureInfo_A - 3dbrew.html). The game sends it
      // through 0x00435FD8 (site 0x00435FF8) from 0x00422D04 and reads the byte only when the
      // request succeeded (0x00435FFC-0x00436008).
      need_title("SecureInfoGetRegion");
      cmd[0] = ipc_header(0x2, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = g_region;
      return;
    }
    default:
      hle_stop("service cfg:u command 0x%08x", unsigned(cmd[0]));
  }
}
