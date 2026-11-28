// The replay's fragment shaders (card 072-b, S12 card 10; ROADMAP D13, D15): the GLSL ES that
// pica::combiner_glsl() translates, compiled and linked with a vertex shader of vshader::Cache
// into a GL program, kept in a cache keyed by the vertex shader and what the fragment source is
// made from; and the combiner's uniforms of a draw set on a linked program.
#pragma once

#include <stdint.h>

#include "combiner.h"
#include "fog.h"
#include "vshader.h"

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
  // Round 123: `vs_cache` is the cache `vs` came from; with a binary directory set
  // (set_binary_dir) a program is loaded from its saved binary when there is one, and `vs` is
  // compiled only when the program has to be linked from source.
  uint32_t get(const pica::Combiner& c, const pica::VshConfig& v, uint32_t vs,
               const char* textures, uint32_t* program, uint8_t alpha_func = 1,
               bool tag_check = false, vshader::Cache* vs_cache = nullptr);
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

// Round 123: the program-binary cache, process-wide, off (nullptr) by default and so on the host.
// With a directory, a linked program's binary (glGetProgramBinary) is saved there as
// <key>.bin, the key a 64-bit FNV-1a of the vertex shader's GLSL hash, the fragment shader's GLSL
// and the GL_RENDERER and GL_VERSION strings, so a new translation or another driver never loads
// an old binary; the next process loads it with glProgramBinary instead of compiling and
// linking. On the RG DS a cold link of the game's programs takes 1.2-3.6 s each and its driver
// does not keep them between runs (round 123: they are larger than the 64 KB a blob-cache entry
// may hold; the game's vertex program's binary is 77 KB), a binary loads in ~1 ms. A binary the
// driver refuses (glProgramBinary leaves GL_LINK_STATUS false: "a program binary may fail to load
// ... if the implementation has been updated", glProgramBinary - Khronos (OpenGL ES 3).html) is
// linked from source and saved again; a file that cannot be read or written is only a miss.
// The directory must exist; the app passes one in its private storage.
void set_binary_dir(const char* dir);
bool binary_dir_set();
// And the fog's (card 076), on a program made with Combiner::fog: pica_fog_colour (Z flip in w),
// pica_fog_lut, the table's 128 entries two to a vec4.
void set_fog_uniforms(uint32_t program, const pica::Fog& f);

}  // namespace fshader
