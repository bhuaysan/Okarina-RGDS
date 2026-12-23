#include "readback.h"
#include "transfer.h"
#include "texture.h"
#include <cassert>
#include <vector>

int main() {
  constexpr unsigned base = pica::kVramPhysical;
  std::vector<boss::Debt> owed{{{base, 240, 320, false}, base, base + 307200, 1, 0}};
  boss::replace_range(owed, base + 32, 16);
  assert(owed.size() == 2 && owed[0].end == base + 32 && owed[1].begin == base + 48);
  boss::replace_range(owed, base + 16, 48);
  assert(owed.size() == 2 && owed[0].end == base + 16 && owed[1].begin == base + 64);
  boss::replace_range(owed, base + 307200, 16);
  assert(owed.size() == 2 && owed[1].end == base + 307200);
  boss::replace_range(owed, base, 307200);
  assert(owed.empty());

  for (unsigned w : {240u, 480u}) {
    for (unsigned h : {320u, 400u}) {
      std::vector<uint32_t> pixels(480 * 2 * h);
      for (unsigned i = 0; i < pixels.size(); ++i)
        pixels[i] = 0x13572468u + i * 31337;
      std::vector<uint8_t> vram(w * h * 4);
      boss::tile_colour(vram.data(), pixels.data(), w, h);
      for (unsigned i = 0; i < w * h; ++i) {
        unsigned x = i / 64 % (w / 8) * 8 + (i & 1) + (i >> 1 & 2) + (i >> 2 & 4);
        unsigned y = i / (w * 8) * 8 + (i >> 1 & 1) + (i >> 2 & 2) + (i >> 3 & 4);
        unsigned value = pixels[(2 * (h - y) - 1) * 480 + (w == 240 ? x * 2 + 1 : x)];
        for (unsigned j = 0; j < 4; ++j)
          assert(vram[i * 4 + j] == uint8_t(value >> (24 - 8 * j)));
      }
      pica::TextureCopy part{192, 3 + (1 << 16), 4 + (2 << 16), 12};
      uint32_t src_size, dst_size;
      assert(pica::texture_copy_sizes(part, &src_size, &dst_size));
      assert(src_size == 240 && dst_size == 256);
      std::vector<uint8_t> slice(dst_size, 23);
      pica::texture_copy(part, vram.data() + 16, slice.data());
      for (unsigned i = 0; i < dst_size; ++i) {
        unsigned byte = i / 96 * 64 + i % 96;
        assert(slice[i] == (i % 96 < 64 ? vram[16 + byte + byte / 48 * 16] : 23));
      }
      std::vector<uint8_t> dst(512 * 512 * 4, 17);
      pica::TextureCopy c{w * h * 4, w * 2, w * 2 + ((512 - w) * 2 << 16), 12};
      uint32_t in, out;
      assert(pica::texture_copy_sizes(c, &in, &out));
      assert(in == vram.size() && out == ((h / 8 - 1) * 512 + w) * 32);
      // Ending recording 20261219-154903-card-played at GX 4, frame 91200:
      // destination 0x183e3300 in the texture starting at 0x183ab300.
      const unsigned offset = (512 - h) * 512 * 4;
      pica::texture_copy(c, vram.data(), dst.data() + offset);
      std::vector<uint8_t> expected(dst.size()), actual(dst.size());
      assert(pica::texture_decode(pica::kTexRGBA8, 512, 512, dst.data(), dst.size(),
                                  expected.data(), true) == pica::TexResult::kOk);
      boss::decode_colour(actual.data(), dst.data(), 512, 512);
      assert(actual == expected);
      for (unsigned i = 0; i < dst.size(); ++i) {
        unsigned row = (i - offset) / (512 * 32), col = i % (512 * 32);
        assert(dst[i] == (row < h / 8 && col < w * 32 ? vram[row * w * 32 + col] : 17));
      }
    }
  }
}
