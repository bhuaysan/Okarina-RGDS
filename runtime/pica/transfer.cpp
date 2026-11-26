// DisplayTransfer (transfer.h).
#include "transfer.h"

#include <stddef.h>

#include "pica.h"

namespace pica {

bool transfer_sizes(const Transfer& t, uint32_t* in_bytes, uint32_t* out_bytes) {
  const bool crop = (t.flags & 4) != 0, half = (t.flags >> 24 & 3) == 1;
  if ((t.flags & ~0x01000004u) != 0x1000 || (crop && half) || t.in_w > 2048 || t.in_h > 2048)
    return false;
  if (crop ? t.out_w > t.in_w || t.out_h != t.in_h : t.out_w != t.in_w || t.out_h != t.in_h)
    return false;
  const uint32_t out_w = half ? t.out_w / 2 : t.out_w;
  if (t.in_w % 16 != 0 || t.in_w < 64 || out_w % 16 != 0 || out_w < 64) return false;
  if (t.in_h % 8 != 0 || t.in_h < 16) return false;
  *in_bytes = t.in_w * t.in_h * 4;
  *out_bytes = out_w * t.out_h * 3;
  return true;
}

// An input pixel is the bytes A, B, G, R (COLORBUFFER_FORMAT, "reverse byte order"); the output
// keeps B, G, R. The 2x1 downscale is "a box filter": each output channel is the mean of the two
// input pixels next to each other along the first axis, rounded down (no page gives the
// rounding; ledger A125).
void display_transfer(const Transfer& t, const uint8_t* in, uint8_t* out) {
  const bool half = (t.flags >> 24 & 3) == 1;
  const uint32_t out_w = half ? t.out_w / 2 : t.out_w;
  for (uint32_t y = 0; y < t.out_h; ++y)
    for (uint32_t x = 0; x < out_w; ++x) {
      uint8_t* o = out + (size_t(y) * out_w + x) * 3;
      const uint8_t* a = in + 4 * size_t(tiled_index(half ? 2 * x : x, y, t.in_w));
      const uint8_t* b = half ? in + 4 * size_t(tiled_index(2 * x + 1, y, t.in_w)) : a;
      for (int c = 0; c < 3; ++c) o[c] = uint8_t((a[1 + c] + b[1 + c]) / 2);
    }
}

}  // namespace pica
