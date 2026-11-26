// The replay's vertex shaders (card 070-b, S12 card 7; ROADMAP D13, D15): the GLSL ES that
// pica::vsh_glsl() translates, compiled into GL shader objects and kept in a cache keyed by the
// program (pica::Gpu::vsh_program_hash()) and the configuration the source depends on, and the
// uniforms of a draw set on a linked program.
#pragma once

#include <stdint.h>

#include "pica.h"
#include "vsh.h"

namespace vshader {

class Cache {
 public:
  Cache() = default;
  Cache(const Cache&) = delete;
  Cache& operator=(const Cache&) = delete;
  ~Cache();

  // The compiled vertex shader of the draw's program and configuration in `*shader`, and the
  // input registers it reads in `*inputs` (bit N for vN): from the cache, or translated and
  // compiled once. Returns pica::kNumRegs, the pica::vsh_glsl() stop, or 0x111 when GL does
  // not compile the translation (a failure of ours, not the game's: its info log goes to
  // stderr). Needs a current GLES context.
  uint32_t get(const pica::Gpu& gpu, const pica::VshConfig& v, uint32_t* shader,
               uint32_t* inputs);
  // How many programs were translated and compiled.
  uint32_t size() const { return n_; }

 private:
  struct Entry {
    uint64_t key;
    uint32_t shader, inputs;
  };
  Entry* entries_ = nullptr;
  uint32_t n_ = 0, cap_ = 0;
};

// Sets the draw's uniforms on `program` (linked from a Cache shader, current): c0-c95 as
// `v.c`, pica_b = b0-b15 (bit N for bN), and pica_depth = (depth scale, depth offset) of `d`.
void set_uniforms(uint32_t program, const pica::VshConfig& v, const pica::Draw& d);

}  // namespace vshader
