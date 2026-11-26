// Replays a --capture recording (docs/pica-capture.md) through runtime/pica (ROADMAP D13, D16).
#pragma once

#include <stdint.h>

// The screens to write (card 067-b): at the end of frame `frame`, the top screen's image to
// `path[0]` and the bottom's to `path[1]` (PNG), as GSP last loaded them from the framebuffer
// info, turned the way the 3DS held normally shows them (card 077: 400x240 and 320x240, ledger
// A164), each with the line "pica-replay: wrote <path> <rows>x240".
struct Shot {
  uint32_t frame;
  const char* path[2];
};

// Replays the recording in directory `dir`, frame by frame, and prints its result:
//   "pica-replay: memory VRAM crc32 <8 hex> linear heap crc32 <8 hex>", the image of VRAM and the
//   linear heap rebuilt from the MEMORY records at the end of the replay, then the last line:
//   "pica: END after <n> frames" (exit 0), n the number of frame records; or the STOP line of the
//   first thing the replay has no implementation for (exit 3): a register (pica::format_stop), a
//   GX command ("pica: STOP GX DisplayTransfer frame 2"), or memory it cannot place.
// A recording that breaks docs/pica-capture.md ends with "pica-replay: FAIL <what>" (exit 2), and
// so does a `shot` (or nullptr) for a frame the recording does not have or that has no screen
// loaded yet.
int replay(const char* dir, const Shot* shot);
