#pragma once
#include <cstdio>
#ifdef __ANDROID__
#include "panel-size.h"
#endif
#include "readback.h"
#include <algorithm>

namespace boss {
// renderer.bin v2, record 5. Slots are dense per screen, in allocation
// order. Store the unscaled guest address and the full direct attachment,
// including pixels outside a title-screen crop and the original alpha.
struct PanelState {
  static constexpr uint32_t record = 5;
  static constexpr unsigned slots = 4;
  uint32_t count[2]{};
  uint32_t address[2][slots]{};
  bool crop[2][slots]{};
  std::vector<Debt> ranges;

#ifdef __ANDROID__
  static uint32_t bytes(int i) {
    return 240 * (i ? 320 : 400) * PanelScale * PanelScale * 4;
  }
#else
  static constexpr uint32_t bytes(int i) {
    return 480 * (i ? 640 : 800) * 4;
  }
#endif
  static constexpr uint32_t max_ranges = 65536;
  uint32_t size() const {
    return 12 + count[0] * (8 + bytes(0)) + count[1] * (8 + bytes(1)) + ranges.size() * 28;
  }
  bool valid(const uint32_t screens[4]) const {
    for (int i = 0; i < 2; ++i) {
      auto a = address[i];
      if (count[i] > slots) return false;
      auto end = a + count[i];
      if (screens[i * 2] && std::find(a, end, screens[i * 2 + 1]) == end) return false;
      for (auto p = a; p != end; ++p)
        if (std::find(a, p, *p) != p) return false;
    }
    uint32_t last = pica::kVramPhysical;
    for (auto &d : ranges) {
      const auto &im = d.image;
      if (unsigned(d.screen) > 1 || d.slot < -1 || d.slot >= int(count[d.screen]) ||
          (im.width != 240 && im.width != 480) || im.height != (d.screen ? 320u : 400u) ||
          im.base < pica::kVramPhysical ||
          uint64_t(im.base) + im.width * im.height * 4 > pica::kVramPhysical + pica::kVramBytes ||
          d.begin < last || d.begin < im.base || d.end <= d.begin || d.end > im.end())
        return false;
      last = d.end;
    }
    return ranges.size() <= max_ranges;
  }

  template<class Pixels>
  bool write(FILE *f, Pixels pixels) const {
    uint32_t head[] = {record, size(), count[0], count[1], uint32_t(ranges.size())};
    if (fwrite(head, 4, 5, f) != 5) return false;
    for (int i = 0; i < 2; ++i)
      for (unsigned j = 0; j < count[i]; ++j) {
        uint32_t slot[] = {address[i][j], crop[i][j]};
        if (fwrite(slot, 4, 2, f) != 2 || !pixels(i, j, bytes(i))) return false;
      }
    for (auto &d : ranges) {
      uint32_t row[] = {d.image.base, d.image.width, d.image.unknown, d.begin, d.end,
                        unsigned(d.screen), unsigned(d.slot + 1)};
      if (fwrite(row, 4, 7, f) != 7) return false;
    }
    return true;
  }

  // Preflight reads every byte without touching live GPU resources.
  template<class Mapped, class Pixels>
  bool read(FILE *f, uint32_t n, const uint32_t screens[4], Mapped mapped, Pixels pixels) {
    uint32_t nr;
    if (fread(count, 4, 2, f) != 2 || fread(&nr, 4, 1, f) != 1 ||
        count[0] > slots || count[1] > slots || nr > max_ranges) return false;
    ranges.resize(nr);
    if (size() != n) return false;
    for (int i = 0; i < 2; ++i)
      for (unsigned j = 0; j < count[i]; ++j) {
        uint32_t slot[2];
        if (fread(slot, 4, 2, f) != 2 || slot[1] > 1 ||
            !mapped(slot[0], 240 * (i ? 320 : 400) * 3)) return false;
        address[i][j] = slot[0];
        crop[i][j] = slot[1];
        if (!pixels(i, j, bytes(i))) return false;
      }
    for (auto &d : ranges) {
      uint32_t row[7];
      if (fread(row, 4, 7, f) != 7 || row[2] > 1 || row[5] > 1 || row[6] > slots)
        return false;
      d = {{row[0], row[1], row[5] ? 320u : 400u, bool(row[2])},
           row[3], row[4], int(row[5]), int(row[6]) - 1};
    }
    return valid(screens);
  }
};
extern bool dual;
const uint8_t *panel_address(int screen, int slot);
void describe_panels(PanelState &state);
bool write_panels(FILE *f, const PanelState &state);
void load_panels(PanelState &state, const uint8_t *address[2][PanelState::slots]);
void upload_panel(int screen, int slot, const uint8_t *rgba);
} // namespace boss
