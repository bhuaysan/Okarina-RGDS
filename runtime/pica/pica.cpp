// The PICA200 command processor: command-list parser, register file, handler table (pica.h).
#include "pica.h"

#include <stdio.h>

namespace pica {
namespace {

// A handler runs after a write has been stored. It returns false when the write asks for
// something with no implementation: processing then stops, naming the id (ROADMAP D16).
using Handler = bool (*)(Gpu& gpu, uint32_t id, uint32_t param, uint32_t mask);

// Configuration and data-transfer registers, the 11 ids without a name on the page among them
// (D16, spike S12): stored, no effect. A data-transfer register (a FIFO such as
// GPUREG_VSH_FLOATUNIFORM_DATAi) keeps only its last value here; the card that implements the
// feature that reads it adds its handler.
bool store(Gpu&, uint32_t, uint32_t, uint32_t) { return true; }

struct Table {
  Handler h[kNumRegs];
};
constexpr Table make_table() {
  Table t{};
  for (uint32_t id = 0; id < kNumRegs; ++id) t.h[id] = store;
  return t;
}
constexpr Table kHandlers = make_table();

// "Parameter masking": header bit 16 + i set means byte i of the parameter is written.
constexpr uint32_t byte_mask(uint32_t mask) {
  return ((mask & 1) ? 0x000000FFu : 0) | ((mask & 2) ? 0x0000FF00u : 0) |
         ((mask & 4) ? 0x00FF0000u : 0) | ((mask & 8) ? 0xFF000000u : 0);
}

}  // namespace

const char* format_stop(const Status& s, char* buf, size_t size) {
  if (size == 0) return buf;
  switch (s.stop) {
    case Stop::kRegister:
      snprintf(buf, size, "pica: STOP 0x%03X frame %u", s.id, s.frame);
      break;
    case Stop::kTruncated:
      snprintf(buf, size, "pica: STOP truncated command at word %zu frame %u", s.word, s.frame);
      break;
    case Stop::kNone:
      buf[0] = '\0';
      break;
  }
  return buf;
}

bool Gpu::write(uint32_t id, uint32_t param, uint32_t mask) {
  if (id < kNumRegs) {
    const uint32_t bytes = byte_mask(mask);
    regs_[id] = (regs_[id] & ~bytes) | (param & bytes);
    written_[id] |= uint8_t(mask);
    if (kHandlers.h[id](*this, id, param, mask)) return true;
  }
  status_.stop = Stop::kRegister;
  status_.id = id;
  status_.frame = frame_;
  return false;
}

// "Command Header": bits 0-15 the register id, 16-19 the parameter mask, 20-27 the number of
// extra parameters, 31 consecutive writing mode. A command is the first parameter, the header,
// the extra parameters, and a padding word when that is an odd number of words: "Each command
// is at least 8 bytes wide ... (potentially including a padding word to align commands to
// multiples of 8 bytes)". In consecutive mode the id increments after each parameter; otherwise
// every parameter goes to the same id ("Overview").
Status Gpu::submit(const uint32_t* words, size_t count) {
  size_t i = 0;
  while (status_.stop == Stop::kNone && i < count) {
    const uint32_t header = count - i >= 2 ? words[i + 1] : 0;
    const uint32_t extra = (header >> 20) & 0xFF;
    const size_t size = 2 + extra + (extra & 1);
    if (count - i < size) {
      status_.stop = Stop::kTruncated;
      status_.word = i;
      status_.frame = frame_;
      break;
    }
    const uint32_t id = header & 0xFFFF, mask = (header >> 16) & 0xF;
    const bool consecutive = (header >> 31) != 0;
    for (uint32_t k = 0; k <= extra; ++k) {
      if (!write(consecutive ? id + k : id, k == 0 ? words[i] : words[i + 1 + k], mask)) break;
    }
    i += size;
  }
  return status_;
}

}  // namespace pica
