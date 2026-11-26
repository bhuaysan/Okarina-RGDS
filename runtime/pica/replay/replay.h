// Replays a --capture recording (docs/pica-capture.md) through runtime/pica (ROADMAP D13, D16).
#pragma once

// Replays the recording in directory `dir`, frame by frame, and prints its result:
//   "pica-replay: memory VRAM crc32 <8 hex> linear heap crc32 <8 hex>", the image of VRAM and the
//   linear heap rebuilt from the MEMORY records at the end of the replay, then the last line:
//   "pica: END after <n> frames" (exit 0), n the number of frame records; or the STOP line of the
//   first thing the replay has no implementation for (exit 3): a register (pica::format_stop), a
//   GX command ("pica: STOP GX DisplayTransfer frame 2"), or memory it cannot place.
// A recording that breaks docs/pica-capture.md ends with "pica-replay: FAIL <what>" (exit 2).
int replay(const char* dir);
