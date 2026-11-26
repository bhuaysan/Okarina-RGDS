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

// The vertex shader's uploaded memory (card 066; GPU_Internal Registers - 3dbrew.html, "Shader
// registers"): program code and operand descriptors as written through their transfer registers,
// and the 96 float uniforms c0-c95. Its configuration (bool and int uniforms, entry point, input
// and output maps, attribute counts) is in the register file, as written. Nothing is decoded.
// Sizes: "there may not be more than 512 instructions and 128 operand descriptors in a shader"
// (GPU_Shader Instruction Set - 3dbrew.html); "the 96 float uniform registers (C0..C95)"
// (3DS GPU - gbatek.html); ledger A118.
constexpr uint32_t kShaderCodeWords = 512, kShaderOpdescs = 128, kFloatUniforms = 96;

// One float uniform as written: each component's bits, float1.8.23 when `f32`, else
// float1.7.16 in bits 0-23 ("Transfer mode (0 = float1.7.16, 1 = float1.8.23)", 3dbrew).
struct FloatUniform {
  uint32_t x, y, z, w;
  bool f32;
};

struct ShaderMemory {
  uint32_t code[kShaderCodeWords];
  uint32_t opdesc[kShaderOpdescs];
  FloatUniform f[kFloatUniforms];
};

class Gpu;
// The handler of the vertex shader's transfer registers (pica.cpp).
bool vsh_transfer(Gpu& gpu, uint32_t id, uint32_t param, uint32_t mask);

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

  // The vertex shader's memory (0 before any write), and the hash a shader cache keys on: 64-bit
  // FNV-1a over the bytes of `code`, then of `opdesc`, as they stand (little-endian words).
  const ShaderMemory& vsh() const { return vsh_; }
  uint64_t vsh_program_hash() const;

 private:
  friend bool vsh_transfer(Gpu& gpu, uint32_t id, uint32_t param, uint32_t mask);
  bool write(uint32_t id, uint32_t param, uint32_t mask);
  void stop_at(uint32_t id);

  uint32_t regs_[kNumRegs] = {};
  uint8_t written_[kNumRegs] = {};
  uint32_t frame_ = 0;
  bool finalized_ = false;  // the list being processed has written FINALIZE
  Status status_;
  ShaderMemory vsh_ = {};
  // The transfer cursors: the next code word, descriptor and float uniform written, the mode of
  // the uniform transfer, and the words of the uniform not yet complete.
  uint32_t code_at_ = 0, opdesc_at_ = 0, float_at_ = 0, pending_n_ = 0;
  bool float32_ = false;
  uint32_t pending_[4] = {};
};

}  // namespace pica
