// A straight-line ARM block, executed so it can be graded against something that is not us.
// State: sixteen registers, NZCV, one flat window with unaligned access allowed (ARMv6,
// AGENTS.md §1). No floating point. A branch, or any write to pc, is REFUSED BY NAME.
#ifndef RECOMP_INTERP_H
#define RECOMP_INTERP_H

#include <cstddef>
#include <cstdint>

#include "isa.h"

namespace recomp {
// diff_test loads its guest at the same base, so a pc-relative sequence reaches the same
// byte on both sides.
constexpr uint32_t kWindowBase = 0x10000;
constexpr uint32_t kWindowSize = 0x2000;

struct State {
  uint32_t r[16] = {};
  bool n = false, z = false, c = false, v = false;
  uint8_t mem[kWindowSize] = {};
};

enum class Outcome : uint8_t {
  ok,       // the whole block ran
  refused,  // a word this build cannot execute, or one that is not straight-line
  fault,    // a data access outside the window
};
struct RunResult {
  Outcome outcome = Outcome::ok;
  const char* reason = "";  // empty when ok
  uint32_t word = 0;        // the word that stopped the block
  size_t index = 0;         // its position in the block
  uint32_t address = 0;     // the fault address, when outcome == fault
};

// Execute `count` words as one block whose first word sits at `base`. Register 15 is
// base + 4 * index of the next word, so a pc-relative operand sees its own address + 8
// (A8.8.5, A8.8.66). A refusal stops the block before the bad word: that state is partial
// and must not be compared with anything. Accesses outside the window fault.
RunResult run_block(State* state, const uint32_t* words, size_t count, uint32_t base);

}  // namespace recomp
#endif  // RECOMP_INTERP_H
