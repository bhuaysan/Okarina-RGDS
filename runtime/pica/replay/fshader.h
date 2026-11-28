// The replay's fragment shaders (card 072-b, S12 card 10; ROADMAP D13, D15): the GLSL ES that
// pica::combiner_glsl() translates, compiled and linked with a vertex shader of vshader::Cache
// into a GL program, kept in a cache keyed by the vertex shader and what the fragment source is
// made from; and the combiner's uniforms of a draw set on a linked program.
#pragma once

#include <stdint.h>

#include "combiner.h"
#include "fog.h"

namespace fshader {

class Cache {
 public:
  Cache() = default;
  Cache(const Cache&) = delete;
  Cache& operator=(const Cache&) = delete;
  ~Cache();

  // The program of vertex shader `vs` and the fragment shader of `c` with the outputs of `v`, in
  // `*program`: from the cache, or translated, compiled and linked once. `textures` as
  // pica::combiner_glsl() takes it (nullptr until the texture units' card); a program made with
  // it is keyed by its text. Returns pica::kNumRegs, the pica::combiner_glsl() stop, or 0x111
  // when GL does not compile or link (a failure of ours, not the game's: the info log goes to
  // stderr). Needs a current GLES context. `alpha_func` as pica::combiner_glsl() takes it, part
  // of the key (card 075), and so is `tag_check` (round 118: the program that counts the
  // fragments that would read an alpha left unknown, pica::combiner_glsl()).
  uint32_t get(const pica::Combiner& c, const pica::VshConfig& v, uint32_t vs,
               const char* textures, uint32_t* program, uint8_t alpha_func = 1,
               bool tag_check = false);
  // How many programs were made.
  uint32_t size() const { return n_; }

 private:
  struct Entry {
    uint64_t key;
    uint32_t program, fs;
  };
  Entry* entries_ = nullptr;
  uint32_t n_ = 0, cap_ = 0;
};

// Sets the combiner's uniforms on `program` (from a Cache, current): pica_const[0-5], the six
// stages' constant colours.
void set_uniforms(uint32_t program, const pica::Combiner& c);
// And the fog's (card 076), on a program made with Combiner::fog: pica_fog_colour (Z flip in w),
// pica_fog_lut, the table's 128 entries two to a vec4.
void set_fog_uniforms(uint32_t program, const pica::Fog& f);

}  // namespace fshader
