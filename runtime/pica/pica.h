// runtime/pica - the PICA200 command processor (ROADMAP D13, D16). It reads the command lists
// the game submits, stores every register write under its byte mask, and ends processing with
// a named stop at any write it has no implementation for. Host code (64-bit); no GL here.
//
// Command format: docs/reference/GPU_Internal Registers - 3dbrew.html, "Overview", "Command
// Header" and "Parameter masking".
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pica {

// Register ids 0x000-0x2FF: the 768 rows of the saved page's register list.
constexpr uint32_t kNumRegs = 0x300;

// Why processing ended. kNone: every list given so far was processed to its end.
enum class Stop : uint8_t {
  kNone,
  kRegister,   // a write to `id` with no implementation: a trigger (pica.cpp), or an id >= kNumRegs
  kTruncated,  // the command starting at word `word` of the list runs past the list's end
  kUnfinalized,  // submit_list(): the list was processed to its end without a FINALIZE write
};

struct Status {
  Stop stop = Stop::kNone;
  uint32_t id = 0;     // kRegister: the register id written
  size_t word = 0;     // kTruncated: index of the command's first word in its list
  uint32_t frame = 0;  // the frame of begin_frame() when it stopped
};

// The STOP line for `s`, without a line break, into `buf` (always terminated); returns `buf`.
// kRegister: "pica: STOP DRAWELEMENTS (0x22F) frame 3", the name (GPUREG_ dropped)
// from the saved 3dbrew page, or "pica: STOP 0x045 frame 3" where the page has none and for ids
// >= kNumRegs. kTruncated: "pica: STOP truncated command at word 5
// frame 3". kUnfinalized: "pica: STOP list without FINALIZE frame 3". kNone: "". The one place
// the line is made, so that register names go in here.
const char* format_stop(const Status& s, char* buf, size_t size);

class Gpu {
 public:
  // The frame number the next STOP line names. Processing state is not changed by it.
  void begin_frame(uint32_t frame) { frame_ = frame; }

  // Processes one command list of `count` 32-bit words in order. Returns status(): kNone if
  // every command was processed. Once stopped, it stays stopped: later lists, and the rest of
  // this one, are not processed.
  Status submit(const uint32_t* words, size_t count);

  // One command list as the game submits it (GX ProcessCommandList): submit(), and a list that
  // was processed to its end without a FINALIZE write stops with kUnfinalized ("Failure to write
  // to this register in any command buffer will result in the GPU hanging", 3dbrew
  // GPUREG_FINALIZE; ledger A106).
  Status submit_list(const uint32_t* words, size_t count);

  const Status& status() const { return status_; }

  // The register file: each id's value as merged by its writes (0 before any write), and the
  // bytes any write has ever written (bit i = byte i, as in the header's parameter mask).
  // Ids >= kNumRegs read as 0.
  uint32_t reg(uint32_t id) const { return id < kNumRegs ? regs_[id] : 0; }
  uint32_t written(uint32_t id) const { return id < kNumRegs ? written_[id] : 0; }

 private:
  bool write(uint32_t id, uint32_t param, uint32_t mask);
  void stop_at(uint32_t id);

  uint32_t regs_[kNumRegs] = {};
  uint8_t written_[kNumRegs] = {};
  uint32_t frame_ = 0;
  bool finalized_ = false;  // the list being processed has written FINALIZE
  Status status_;
};

}  // namespace pica
