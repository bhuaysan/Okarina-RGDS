#pragma once
#include "pica.h"
#include <cstring>
#include <vector>

namespace boss {
struct Colour {
  uint32_t base, width, height;
  bool unknown;
  uint32_t end() const { return base + width * height * 4; }
};
// A later CPU write or draw can replace just part of an older image.
// Keep disjoint intervals so resolving one never rolls back newer bytes.
struct Debt {
  Colour image;
  uint32_t begin, end;
  int screen, slot;
};
inline void replace_range(std::vector<Debt> &debts, uint32_t begin, uint32_t bytes) {
  if (!bytes || begin >= pica::kVramPhysical + pica::kVramBytes)
    return;
  uint64_t end = uint64_t(begin) + bytes;
  for (size_t i = debts.size(); i--;) {
    auto &d = debts[i];
    if (begin >= d.end || end <= d.begin)
      continue;
    if (begin > d.begin) {
      auto tail = d;
      d.end = begin;
      if (end < tail.end) {
        tail.begin = uint32_t(end);
        debts.push_back(tail);
      }
    } else if (end < d.end)
      d.begin = uint32_t(end);
    else {
      d = debts.back();
      debts.pop_back();
    }
  }
}

// Same centre samples as Targets::read_colour at the selected scale. Direct
// attachments have GL row order. DisplayTransfer cropping and alpha
// replacement apply only to presentation, never to the guest bytes.
inline void tile_colour(uint8_t *dst, const uint32_t *rgba, uint32_t w, uint32_t h,
                        unsigned scale = 2) {
  const unsigned stride = 240 * scale;
  for (unsigned y = 0; y < h; ++y) {
    const auto *row = rgba + ((h - 1 - y) * scale + scale / 2) * stride;
    for (unsigned x = 0; x < w; x += 8) {
      auto *tile = dst + 4 * pica::tiled_index(x, y, w);
      for (unsigned i = 0; i < 8; ++i) {
        uint32_t abgr = __builtin_bswap32(row[((2 * (x + i) + 1) * stride) / (2 * w)]);
        std::memcpy(tile + 4 * pica::tiled_index(i, 0, 8), &abgr, 4);
      }
    }
  }
}

// A large copied RGBA8 texture includes the untouched rows and gaps.
// Decode the actual bytes, including those margins, eight pixels at
// a time. This also handles later writes between GX 4 and sampling.
inline void decode_colour(uint8_t *dst, const uint8_t *src, unsigned w, unsigned h) {
  for (unsigned y = h; y--;) {
    for (unsigned x = 0; x < w; x += 8) {
      const auto *tile = src + 4 * pica::tiled_index(x, y, w);
      for (unsigned i = 0; i < 8; ++i) {
        uint32_t abgr;
        std::memcpy(&abgr, tile + 4 * pica::tiled_index(i, 0, 8), 4);
        uint32_t rgba = __builtin_bswap32(abgr);
        std::memcpy(dst, &rgba, 4);
        dst += 4;
      }
    }
  }
}
} // namespace boss
