// The transfer engine's DisplayTransfer (card 067-b): the copy that turns the GPU's tiled colour
// buffer into the linear framebuffer the screens show. Memory to memory, no GL. Pages:
// docs/reference/GPU_External Registers - 3dbrew.html ("Transfer Engine", "Tiled to linear"),
// 3DS GPU - gbatek.html (GPU_MEMCOPY_*), GSP Shared Memory - 3dbrew.html ("DisplayTransfer").
#pragma once

#include <stdint.h>

namespace pica {

// The GX command's words 3-5: the input and output dimensions, each "width (bits 0-15) and
// height (bits 16-31)", and the transfer flags. "Width" is the buffer's first axis: the one
// FRAMEBUFFER_DIM's bits 0-10 give and along which a row of tiles runs (ledger A121); gbatek
// names the same fields the other way round (A125), so below they are the first and second axis.
struct Transfer {
  uint32_t in_w, in_h, out_w, out_h, flags;
};

// What is implemented, the game's three kinds (ledger A125): tiled RGBA8 in, linear RGB8 out
// (flags bits 8-10 input format 0, 12-14 output format 1), with no other flag but bit 2 (crop:
// the output keeps the first out_w of each in_w pixels along the first axis, out_h == in_h) or
// bits 24-25 = 1 (the 2x1 box-filter downscale: out == in, the first axis halved), not both;
// otherwise out == in. Sizes: the first axis a multiple of 16 and >= 64, also when halved, the
// second a multiple of 8 and >= 16 ("Width dimensions must be >= 64", "Height dimensions must be
// >= 16", "aligned to 16 bytes when doing RGB8 transfers", read as pixels), neither above 2048.
// Returns true with the bytes it reads and writes, else false.
bool transfer_sizes(const Transfer& t, uint32_t* in_bytes, uint32_t* out_bytes);

// Performs a transfer that transfer_sizes() accepted: `in` and `out` hold its byte counts and do
// not overlap. Output row y (the second axis) is at out + y * 3 * its width; a pixel is the
// bytes B, G, R ("Color components are laid out in reverse byte order", GPU_External Registers).
void display_transfer(const Transfer& t, const uint8_t* in, uint8_t* out);

}  // namespace pica
