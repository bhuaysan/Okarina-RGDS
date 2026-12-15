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
  // With `instances` above 0 the program's instanced variant (instanced_source()),
  // a shader of its own in the cache.
  uint32_t get(const pica::Gpu& gpu, const pica::VshConfig& v, uint32_t* shader,
               uint32_t* inputs, uint32_t instances = 0);
  // How many programs were translated and compiled.
  uint32_t size() const { return n_; }
  // Round 123 (the program-binary cache, fshader.h set_binary_dir): with `lazy` set, get() gives
  // the shader object its source but does not compile it; ensure_compiled() does, once, when a
  // program has to be linked from source (on the RG DS the game's vertex shader takes ~0.6 s to
  // compile, which a program loaded from its binary never needs). False, the info log on stderr,
  // when it does not compile. source_hash(): 64-bit FNV-1a of the shader's GLSL, 0 for a shader
  // this cache did not make.
  void set_lazy(bool lazy) { lazy_ = lazy; }
  bool ensure_compiled(uint32_t shader);
  uint64_t source_hash(uint32_t shader) const;
  // The `instances` the shader was made with: 0 for a program itself (and for a shader this cache
  // did not make), else its instanced variant's.
  uint32_t instances(uint32_t shader) const;

 private:
  struct Entry {
    uint64_t key;
    uint32_t shader, inputs;
    uint64_t source_hash;
    bool compiled;
    uint32_t instances;
  };
  bool lazy_ = false;
  Entry* entries_ = nullptr;
  uint32_t n_ = 0, cap_ = 0;
};

// Repeats (pipeline.h): the instanced variant of pica::vsh_glsl()'s `source` (malloc'd,
// the caller frees it; nullptr when `source` is not of that form): c0-c95 are not the uniform
// array `c` but instance gl_InstanceID's 96 vec4s of the std140 uniform block pica_cb at binding
// kInstanceBinding, `instances` sets of them one after another. Each read of c[k] becomes a read
// of pica_cs[pica_ci + k], pica_ci = gl_InstanceID * 96 set first in main(); nothing else changes,
// so instance i computes what the program computes with uniform c = set i: gl_InstanceID "holds
// the integer instance number of the current primitive in an instanced draw command"
// (gl_InstanceID - Khronos (OpenGL ES 3).html).
constexpr uint32_t kInstanceBinding = 0;
char* instanced_source(const char* source, uint32_t instances);
// The instances one draw of the variant holds on the current context: GL_MAX_UNIFORM_BLOCK_SIZE
// / 1536 (96 vec4s, std140), at most kMaxInstances; 0 when that is below 2, when
// GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT is not positive (glBindBufferRange - Khronos (OpenGL ES
// 3).html) or on a GL error. The renderer (Pipeline) and the links before play (app/jni/
// shaders.cpp) both take the variant of this many, so that the binary saved before play is the
// one a draw asks for.
constexpr uint32_t kMaxInstances = 32;
uint32_t instance_slots(uint32_t* align = nullptr);

// Sets the draw's uniforms on `program` (linked from a Cache shader, current): c0-c95 as
// `v.c`, pica_b = b0-b15 (bit N for bN), pica_depth = (depth scale, depth offset) of `d`, and
// pica_squash = `squash`, (a - 1, b) of x' = a x + b w (pica::vsh_glsl; kNoSquash leaves the
// position as the program gives it).
constexpr float kNoSquash[2] = {0.0f, 0.0f};
void set_uniforms(uint32_t program, const pica::VshConfig& v, const pica::Draw& d,
                  const float squash[2] = kNoSquash);

}  // namespace vshader
