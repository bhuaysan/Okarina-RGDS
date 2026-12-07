// The replay's fragment shaders (card 072-b, S12 card 10; ROADMAP D13, D15): the GLSL ES that
// pica::combiner_glsl() translates, compiled and linked into a GL program, joined with a vertex
// shader of vshader::Cache in a program pipeline (round 126), kept in a cache keyed by the vertex
// shader and what the fragment source is made from; and the combiner's uniforms of a draw set on
// a linked program.
#pragma once

#include <stdint.h>

#include "combiner.h"
#include "fog.h"
#include "vshader.h"

namespace fshader {

// Round 126: what a draw binds. The vertex and the fragment shader are linked as two separate
// programs ("A program's GL_PROGRAM_SEPARABLE parameter must be set to GL_TRUE before
// glLinkProgram is called in order for it to be usable with a program pipeline object",
// glProgramParameteri - Khronos (OpenGL ES 3).html) and joined by a program pipeline: "If no
// current program object has been established by glUseProgram, the program objects used for
// each stage and for uniform updates are taken from the bound program pipeline object"
// (glBindProgramPipeline - Khronos (OpenGL ES 3).html). So a fragment shader met the first time
// is linked alone. On the RG DS a program met the first time linked for 2.8-5.3 s (round 123),
// nearly all of it the game's vertex shader, linked again with each fragment shader: the village
// walk meets one vertex shader and 60 fragment shaders (round 126, docs/perf.md). Each stage
// program takes its own uniforms (glProgramUniform - Khronos (OpenGL ES 3).html).
//
// The linked-program lever (pipeline.h kLeverLinked, docs/spikes/S33-mali-draw-floor-bench.md):
// the pair is linked into one program instead, `linked`, drawn with glUseProgram ("glUseProgram
// installs the program object specified by program as part of current rendering state",
// glUseProgram - Khronos (OpenGL ES 3).html); pipeline, vertex and fragment are then 0. On the
// RG DS's driver a draw with a program pipeline object cost 40-41 us of CPU and one with a
// linked program 21-23 us (S33's bench). A linked program holds its own values of both stages'
// uniforms ("All active uniform variables defined in a program object are initialized to 0 when
// the program object is linked successfully. They retain the values assigned to them by a call
// to glUniform until the next successful link", glUniform - Khronos (OpenGL ES 3).html), so none
// is shared with another pair.
struct Program {
  uint32_t pipeline, vertex, fragment;
  uint32_t linked;
  // What identifies the program a draw binds, in either mode (a pipeline's or a program's name;
  // one mode per cache's use, the lever being set before the first draw).
  uint32_t id() const { return linked != 0 ? linked : pipeline; }
};

class Cache {
 public:
  Cache() = default;
  Cache(const Cache&) = delete;
  Cache& operator=(const Cache&) = delete;
  ~Cache();

  // The pipeline of vertex shader `vs` (a shader object of `vs_cache`) and the fragment shader of
  // `c` with the outputs of `v`, in `*program`: from the cache, or made once. `textures` as
  // pica::combiner_glsl() takes it (nullptr until the texture units' card); a program made with
  // it is keyed by its text. Returns pica::kNumRegs, the pica::combiner_glsl() stop, or 0x111
  // when GL does not compile or link a stage or the pipeline does not validate (a failure of
  // ours, not the game's: the info log goes to stderr). Needs a current GLES 3.1 context.
  // `alpha_func` as pica::combiner_glsl() takes it, part of the key (card 075), and so is
  // `count` (pica::kCountNone, or a program that only counts fragments, pica::combiner_glsl()).
  // Round 126: a stage program is made once per cache, the
  // vertex one per vertex shader, the fragment one per fragment source, however many pipelines
  // share it. With a binary directory set (set_binary_dir) a stage program is loaded from its
  // saved binary when there is one, and `vs` is compiled only when its program has to be linked
  // from source.
  //
  // With `linked` (the lever, pipeline.h kLeverLinked) the pair is linked into one program
  // instead (Program::linked; no stage program, no pipeline), one per pair (vertex shader object,
  // fragment source), however many keys share it; `linked` is part of the key. With a binary
  // directory it is loaded from its saved binary (key: "linked", the FNV-1a of the vertex GLSL's
  // and the fragment GLSL's hashes, the driver's strings) when there is one.
  uint32_t get(const pica::Combiner& c, const pica::VshConfig& v, uint32_t vs,
               const char* textures, Program* program, uint8_t alpha_func, uint8_t count,
               vshader::Cache* vs_cache, bool linked = false);
  // How many pipelines were made.
  uint32_t size() const { return n_; }
  // Round 126: how many separate programs were made, vertex and fragment.
  uint32_t vertex_programs() const { return nv_; }
  uint32_t fragment_programs() const { return nf_; }
  // The lever's linked programs made (one per pair), and how many of them were linked from
  // source (not loaded from a binary) and their time of compile, link and save in ms.
  uint32_t linked_programs() const { return np_; }
  uint32_t linked_from_source() const { return np_linked_; }
  double link_ms() const { return link_ms_; }

 private:
  struct Entry {
    uint64_t key;
    Program program;
  };
  struct Stage {
    uint64_t key;      // the vertex shader object's name, or the fragment source's FNV-1a
    uint32_t program;  // its separate program
  };
  Entry* entries_ = nullptr;
  uint32_t n_ = 0, cap_ = 0;
  // Round 152: the texture text of the last get() and its FNV-1a, so that a draw with the same
  // text (most draws) compares it instead of hashing it byte by byte.
  char text_[1024] = {};
  uint64_t text_hash_ = 0;
  bool text_held_ = false;
  Stage* vertex_ = nullptr;
  uint32_t nv_ = 0, capv_ = 0;
  Stage* fragment_ = nullptr;
  uint32_t nf_ = 0, capf_ = 0;
  struct Pair {
    uint32_t vs;       // the vertex shader object
    uint64_t fhash;    // the fragment source's FNV-1a
    uint32_t program;  // the two linked into one program
  };
  Pair* pairs_ = nullptr;
  uint32_t np_ = 0, capp_ = 0, np_linked_ = 0;
  double link_ms_ = 0;
  // The pair's linked program (made once), or 0 when it does not compile or link.
  uint32_t linked_pair(uint32_t vs, const char* source, uint64_t fhash, vshader::Cache* vs_cache);
};

// Sets the combiner's uniforms on `program` (linked, current): pica_const[0-5], the six stages'
// constant colours, and pica_buffer, the combiner buffer's colour (round 145).
void set_uniforms(uint32_t program, const pica::Combiner& c);

// Round 123: the program-binary cache, process-wide, off (nullptr) by default and so on the host.
// With a directory, a linked program's binary (glGetProgramBinary) is saved there as <key>.bin,
// the key a 64-bit FNV-1a of the stage's GLSL (round 126: one file per separate program, the
// vertex shader's by its GLSL hash, the fragment shader's by its GLSL, each with its stage's
// name) and the GL_RENDERER and GL_VERSION strings, so a new translation or another driver never
// loads an old binary, nor one of round 123's linked pairs; the next process loads it with
// glProgramBinary instead of compiling and linking. On the RG DS a cold link of the game's
// programs takes 1.2-3.6 s each and its driver does not keep them between runs (round 123: they
// are larger than the 64 KB a blob-cache entry may hold; the game's vertex program's binary is
// 77 KB), a binary loads in ~1 ms. A binary the driver refuses (glProgramBinary leaves
// GL_LINK_STATUS false: "A program binary may fail to load if the implementation determines that
// there has been a change in hardware or software configuration", glProgramBinary - Khronos
// (OpenGL ES 3).html), or one that does not come back separable, is linked from source and saved
// again; a file that cannot be read or written is only a miss. The directory must exist; the app
// passes one in its private storage.
void set_binary_dir(const char* dir);
bool binary_dir_set();

// ROADMAP item 141 (the program list linked before play, app/jni/shaders.cpp): the stage program
// of `source` (a vertex shader's GLSL when `vertex`, else a fragment shader's) compiled and
// linked as get() does on a miss (separable, binary retrievable) and saved under the key get()
// looks it up by (the stage's name, the 64-bit FNV-1a of `source`, the driver's strings), then
// deleted: a later get() of a draw with that source loads it instead of linking. kCached when
// that file is there already (nothing compiled: its contents are judged by get()'s load, which
// links again a binary the driver refuses), kLinked when it was linked and its file is there
// now, kFailed when it does not compile or link, or its binary cannot be saved. Needs the binary
// directory set and a current GLES 3.1 context. Callers on several threads at once, each with
// its own context, must pass distinct sources (each file is written through its own .part).
enum class Prelinked : uint8_t { kCached, kLinked, kFailed };
Prelinked prelink(bool vertex, const char* source);

// Item 141: every stage program get() links from source (no binary to load: a draw met a source
// the list did not link) is told to `log`, process-wide, nullptr by default: the stage's name,
// the FNV-1a of its GLSL, its binary key (the file name in the binary directory) and the time of
// its compile, link and save in ms. The app logs each such link in play.
using LinkLog = void (*)(const char* stage, uint64_t glsl_hash, uint64_t key, double ms);
void set_link_log(LinkLog log);
// And the fog's (card 076), on a program made with Combiner::fog: pica_fog_colour (Z flip in w),
// pica_fog_lut, the table's 128 entries two to a vec4.
void set_fog_uniforms(uint32_t program, const pica::Fog& f);

}  // namespace fshader
