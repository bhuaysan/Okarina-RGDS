// The replay's fragment shaders (fshader.h).
#include "fshader.h"

#include <GLES3/gl32.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <initializer_list>

#include "profile.h"

namespace fshader {

namespace {

char g_binary_dir[1024] = "";
std::atomic<LinkLog> g_link_log{nullptr};

double now_ms() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return double(t.tv_sec) * 1e3 + double(t.tv_nsec) / 1e6;
}

uint64_t fnv(uint64_t h, const void* p, size_t bytes) {
  for (size_t b = 0; b < bytes; ++b) h = (h ^ static_cast<const uint8_t*>(p)[b]) * 0x100000001B3u;
  return h;
}

// A saved binary: "PICABIN1", the GL binary format, its length, then its bytes.
constexpr char kMagic[8] = {'P', 'I', 'C', 'A', 'B', 'I', 'N', '1'};

void binary_path(char* path, size_t size, uint64_t key) {
  snprintf(path, size, "%s/%016llx.bin", g_binary_dir, (unsigned long long)key);
}

// A separate program from the binary saved under `key`, or 0. Round 126: the program is made
// separable before the binary is loaded, and one that does not come back separable is refused
// (the pages do not say whether a binary keeps the flag). With `separable` false (a linked pair,
// the lever) the flag is left off, and a program that comes back separable is refused.
GLuint load_binary(uint64_t key, bool separable_wanted = true) {
  char path[1200];
  binary_path(path, sizeof path, key);
  const int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return 0;
  char head[16];
  uint32_t format = 0, length = 0;
  void* bytes = nullptr;
  GLuint p = 0;
  if (read(fd, head, 16) == 16 && memcmp(head, kMagic, 8) == 0) {
    memcpy(&format, head + 8, 4);
    memcpy(&length, head + 12, 4);
    if (length > 0 && length <= (16u << 20) && (bytes = malloc(length)) != nullptr &&
        read(fd, bytes, length) == ssize_t(length)) {
      p = glCreateProgram();
      if (separable_wanted) glProgramParameteri(p, GL_PROGRAM_SEPARABLE, GL_TRUE);
      glProgramBinary(p, format, bytes, GLsizei(length));
      GLint ok = GL_FALSE, separable = GL_FALSE;
      glGetProgramiv(p, GL_LINK_STATUS, &ok);
      glGetProgramiv(p, GL_PROGRAM_SEPARABLE, &separable);
      if (ok != GL_TRUE || separable != (separable_wanted ? GL_TRUE : GL_FALSE)) {
        glDeleteProgram(p);
        p = 0;
      }
    }
  }
  free(bytes);
  close(fd);
  while (glGetError() != GL_NO_ERROR) {
  }  // a refused binary sets INVALID_ENUM or INVALID_OPERATION: ours, handled, not the game's
  return p;
}

void save_binary(GLuint p, uint64_t key) {
  GLint length = 0;
  glGetProgramiv(p, GL_PROGRAM_BINARY_LENGTH, &length);
  if (length <= 0) return;
  void* bytes = malloc(size_t(length));
  if (bytes == nullptr) return;
  GLenum format = 0;
  GLsizei got = 0;
  glGetProgramBinary(p, length, &got, &format, bytes);
  char path[1200], part[1210];
  binary_path(path, sizeof path, key);
  snprintf(part, sizeof part, "%s.part", path);
  const int fd = got > 0 ? open(part, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) : -1;
  if (fd >= 0) {
    char head[16];
    const uint32_t f = format, n = uint32_t(got);
    memcpy(head, kMagic, 8);
    memcpy(head + 8, &f, 4);
    memcpy(head + 12, &n, 4);
    const bool ok = write(fd, head, 16) == 16 && write(fd, bytes, n) == ssize_t(n);
    if (close(fd) == 0 && ok) rename(part, path);   // whole or not at all
    else unlink(part);
  }
  free(bytes);
}

// The binary cache's key of a stage program: its stage's name, `hash` (the FNV-1a of its GLSL),
// the driver's strings.
uint64_t binary_key(const char* stage, uint64_t hash) {
  uint64_t k = fnv(0xCBF29CE484222325u, stage, strlen(stage) + 1);
  k = fnv(k, &hash, 8);
  for (GLenum name : {GLenum(GL_RENDERER), GLenum(GL_VERSION)}) {
    const char* t = reinterpret_cast<const char*>(glGetString(name));
    if (t != nullptr) k = fnv(k, t, strlen(t) + 1);
  }
  return k;
}

// A separate program of `shader` (compiled), linked; 0 and the info log on stderr when it does
// not link. The shader is detached again: the program keeps its executable (glUseProgram -
// Khronos (OpenGL ES 3).html: detaching "will not affect the executables").
GLuint link_separate(GLuint shader, bool retrievable, const char* what) {
  const GLuint p = glCreateProgram();
  glProgramParameteri(p, GL_PROGRAM_SEPARABLE, GL_TRUE);
  if (retrievable) glProgramParameteri(p, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
  glAttachShader(p, shader);
  glLinkProgram(p);
  glDetachShader(p, shader);
  GLint ok = GL_FALSE;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (ok == GL_TRUE) return p;
  char log[1024] = "";
  glGetProgramInfoLog(p, sizeof log, nullptr, log);
  fprintf(stderr, "pica-replay: the %s shader does not link alone: %s\n", what, log);
  glDeleteProgram(p);
  return 0;
}

// The fragment shader of `source`, compiled; 0 and the info log on stderr when it does not.
GLuint compile_fragment(const char* source) {
  const GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
  glShaderSource(fs, 1, &source, nullptr);
  glCompileShader(fs);
  GLint ok = GL_FALSE;
  glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
  if (ok == GL_TRUE) return fs;
  char log[1024] = "";
  glGetShaderInfoLog(fs, sizeof log, nullptr, log);
  fprintf(stderr, "pica-replay: the combiner translation does not compile: %s\n", log);
  glDeleteShader(fs);
  return 0;
}

// The lever's program of vertex shader `vs` and fragment shader `fs` (both compiled), linked
// into one (not separable); 0 and the info log on stderr when it does not link. Both are
// detached again, as in link_separate().
GLuint link_pair(GLuint vs, GLuint fs, bool retrievable) {
  const GLuint p = glCreateProgram();
  if (retrievable) glProgramParameteri(p, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
  glAttachShader(p, vs);
  glAttachShader(p, fs);
  glLinkProgram(p);
  glDetachShader(p, vs);
  glDetachShader(p, fs);
  GLint ok = GL_FALSE;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (ok == GL_TRUE) return p;
  char log[1024] = "";
  glGetProgramInfoLog(p, sizeof log, nullptr, log);
  fprintf(stderr, "pica-replay: the vertex and fragment shaders do not link: %s\n", log);
  glDeleteProgram(p);
  return 0;
}

template <typename T>
void grow(T** list, uint32_t n, uint32_t* cap) {
  if (n < *cap) return;
  *cap = *cap ? 2 * *cap : 8;
  *list = static_cast<T*>(realloc(*list, *cap * sizeof **list));
  if (*list == nullptr) abort();
}

}  // namespace

void set_binary_dir(const char* dir) {
  snprintf(g_binary_dir, sizeof g_binary_dir, "%s", dir != nullptr ? dir : "");
}

bool binary_dir_set() { return g_binary_dir[0] != '\0'; }

void set_link_log(LinkLog log) { g_link_log.store(log); }

Prelinked prelink(bool vertex, const char* source) {
  if (g_binary_dir[0] == '\0') return Prelinked::kFailed;
  const char* stage = vertex ? "vertex" : "fragment";
  const uint64_t key = binary_key(stage, fnv(0xCBF29CE484222325u, source, strlen(source)));
  char path[1200];
  binary_path(path, sizeof path, key);
  if (access(path, F_OK) == 0) return Prelinked::kCached;
  const GLuint s = glCreateShader(vertex ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER);
  glShaderSource(s, 1, &source, nullptr);
  glCompileShader(s);
  GLint ok = GL_FALSE;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  GLuint p = 0;
  if (ok != GL_TRUE) {
    char log[1024] = "";
    glGetShaderInfoLog(s, sizeof log, nullptr, log);
    fprintf(stderr, "pica-replay: the %s shader of the list does not compile: %s\n", stage, log);
  } else {
    p = link_separate(s, true, stage);
  }
  glDeleteShader(s);
  if (p == 0) return Prelinked::kFailed;
  save_binary(p, key);
  glDeleteProgram(p);
  return access(path, F_OK) == 0 ? Prelinked::kLinked : Prelinked::kFailed;
}

Cache::~Cache() {
  for (uint32_t i = 0; i < n_; ++i) glDeleteProgramPipelines(1, &entries_[i].program.pipeline);
  for (uint32_t i = 0; i < nv_; ++i) glDeleteProgram(vertex_[i].program);
  for (uint32_t i = 0; i < nf_; ++i) glDeleteProgram(fragment_[i].program);
  for (uint32_t i = 0; i < np_; ++i) glDeleteProgram(pairs_[i].program);
  free(pairs_);
  free(entries_);
  free(vertex_);
  free(fragment_);
}

uint32_t Cache::get(const pica::Combiner& c, const pica::VshConfig& v, uint32_t vs,
                    const char* textures, Program* program, uint8_t alpha_func,
                    uint8_t count, vshader::Cache* vs_cache, bool linked) {
  *program = {};
  // The key: 64-bit FNV-1a over the vertex shader, the stages, the sources read, the colour's
  // outputs when a stage reads it, the buffer inputs when a stage reads the buffer, the alpha
  // test's function (card 075) and the texture text;
  // the constants and the alpha test's reference are uniforms.
  uint64_t key = 0xCBF29CE484222325u;
  auto add = [&key](const void* p, size_t bytes) {
    for (size_t b = 0; b < bytes; ++b)
      key = (key ^ static_cast<const uint8_t*>(p)[b]) * 0x100000001B3u;
  };
  add(&vs, 4);
  add(c.stage, sizeof c.stage);
  add(&c.sources, 4);
  add(&c.fog, 1);
  if (c.sources & 1u << pica::kSrcPrimary) add(v.colour, 4);
  // Round 145: the buffer inputs when a stage reads the buffer (its colour is a uniform).
  if (c.sources & 1u << pica::kSrcPreviousBuffer) add(c.buffer_input, 2);
  // Source 1 the lighting's colour (a uniform) rather than A291's stand-in: only where it is, so
  // that every other draw's key stays as it was.
  if (c.lit) add(&c.lit, 1);
  // Round 238: the texture sources read as (0, 0, 0, 0) (a unit that is off), only where there
  // are any; sources 1 and 2 with lighting off were already the same text (vec4(0.0)).
  if (c.zeros & ~(1u << pica::kSrcFragPrimary | 1u << pica::kSrcFragSecondary)) add(&c.zeros, 4);
  // With it, the quaternion's outputs where they are all mapped: the text reads them then
  // (pica::combiner_glsl), the lights' values being uniforms.
  if (c.lit && (v.semantics >> 4 & 0xF) == 0xF) add(v.normquat, 4);
  // And what of the lighting the text computes (pica::Combiner::lit_shape), with the view
  // vector's outputs where it reads them; 0 for source 1 alone as before, so that those draws'
  // keys stay as they were.
  if (c.lit && c.lit_shape != pica::kLitPrimary) {
    add(&c.lit_shape, 4);
    if (pica::lit_needs_view(c.lit_shape)) add(v.view, 3);
  }
  add(&alpha_func, 1);
  add(&count, 1);  // kCountNone and kCountTagged the bytes of the bool this was (0, 1)
  // Round 152: the texture text's own FNV-1a (0 for none), held for the text of the last call:
  // on the host replay of the sword route's heavy stretch hashing it byte by byte on every draw
  // was most of this function's time. The key is this cache's own, kept in memory only.
  uint64_t text_hash = 0;
  if (textures != nullptr && *textures != '\0') {
    if (text_held_ && strcmp(textures, text_) == 0) {
      text_hash = text_hash_;
    } else {
      text_hash = fnv(0xCBF29CE484222325u, textures, strlen(textures));
      text_held_ = strlen(textures) < sizeof text_;
      if (text_held_) memcpy(text_, textures, strlen(textures) + 1), text_hash_ = text_hash;
    }
  }
  add(&text_hash, 8);
  if (linked) add(&linked, 1);  // only with the lever: every other key stays as it was
  for (uint32_t i = 0; i < n_; ++i) {
    if (entries_[i].key != key) continue;
    *program = entries_[i].program;
    return pica::kNumRegs;
  }
  // Round 111: a miss's translation, compile and link count as the shader stage (profile.h).
  profile::Scope build(profile::kShader);
  if (vs_cache == nullptr) return 0x111;
  char* source;
  const uint32_t stop = pica::combiner_glsl(c, v, textures, &source, alpha_func, count);
  if (stop != pica::kNumRegs) return stop;
  const bool binary = g_binary_dir[0] != '\0';
  // Round 125 (ROADMAP item 92): load_binary() consumes the errors its own calls raise, so one
  // an earlier call of the draw left pending is reported here, as a GL failure (0x111), and not
  // swallowed with them.
  if (binary && glGetError() != GL_NO_ERROR) {
    while (glGetError() != GL_NO_ERROR) {
    }
    free(source);
    return 0x111;
  }
  if (linked) {
    const uint64_t fhash = fnv(0xCBF29CE484222325u, source, strlen(source));
    const GLuint lp = linked_pair(vs, source, fhash, vs_cache);
    free(source);
    if (lp == 0) return 0x111;
    grow(&entries_, n_, &cap_);
    entries_[n_++] = {key, {0, 0, 0, lp}};
    *program = {0, 0, 0, lp};
    return pica::kNumRegs;
  }
  // The vertex program: one per vertex shader object.
  GLuint vp = 0;
  for (uint32_t i = 0; i < nv_ && vp == 0; ++i)
    if (vertex_[i].key == vs) vp = vertex_[i].program;
  if (vp == 0) {
    const uint64_t hash = vs_cache->source_hash(vs);
    const uint64_t bkey = binary_key("vertex", hash);
    if (binary && hash != 0) vp = load_binary(bkey);
    if (vp == 0) {
      const double t0 = now_ms();
      if (!vs_cache->ensure_compiled(vs) || (vp = link_separate(vs, binary, "vertex")) == 0) {
        free(source);
        return 0x111;
      }
      if (binary && hash != 0) save_binary(vp, bkey);
      if (const LinkLog log = g_link_log.load()) log("vertex", hash, bkey, now_ms() - t0);
    }
    grow(&vertex_, nv_, &capv_);
    vertex_[nv_++] = {vs, vp};
  }
  // The fragment program: one per fragment source.
  const uint64_t fhash = fnv(0xCBF29CE484222325u, source, strlen(source));
  GLuint fp = 0;
  for (uint32_t i = 0; i < nf_ && fp == 0; ++i)
    if (fragment_[i].key == fhash) fp = fragment_[i].program;
  if (fp == 0) {
    const uint64_t bkey = binary_key("fragment", fhash);
    if (binary) fp = load_binary(bkey);
    if (fp == 0) {
      const double t0 = now_ms();
      const GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
      glShaderSource(fs, 1, &source, nullptr);
      glCompileShader(fs);
      GLint ok = GL_FALSE;
      glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
      if (ok != GL_TRUE) {
        char log[1024] = "";
        glGetShaderInfoLog(fs, sizeof log, nullptr, log);
        fprintf(stderr, "pica-replay: the combiner translation does not compile: %s\n", log);
      } else {
        fp = link_separate(fs, binary, "fragment");
      }
      glDeleteShader(fs);   // flagged; the program keeps its executable
      if (fp == 0) {
        free(source);
        return 0x111;
      }
      if (binary) save_binary(fp, bkey);
      if (const LinkLog log = g_link_log.load()) log("fragment", fhash, bkey, now_ms() - t0);
    }
    grow(&fragment_, nf_, &capf_);
    fragment_[nf_++] = {fhash, fp};
  }
  free(source);
  // The pipeline of the two, checked once: "glValidateProgramPipeline instructs the
  // implementation to validate the shader executables contained in pipeline against the current
  // GL state" (glValidateProgramPipeline - Khronos (OpenGL ES 3).html); an interface the stages
  // do not share fails here by name instead of as an error of the draw.
  GLuint pipe = 0;
  glGenProgramPipelines(1, &pipe);
  glUseProgramStages(pipe, GL_VERTEX_SHADER_BIT, vp);
  glUseProgramStages(pipe, GL_FRAGMENT_SHADER_BIT, fp);
  glBindProgramPipeline(pipe);
  glValidateProgramPipeline(pipe);
  GLint valid = GL_FALSE;
  glGetProgramPipelineiv(pipe, GL_VALIDATE_STATUS, &valid);
  if (valid != GL_TRUE || glGetError() != GL_NO_ERROR) {
    char log[1024] = "";
    glGetProgramPipelineInfoLog(pipe, sizeof log, nullptr, log);
    fprintf(stderr, "pica-replay: the vertex and fragment programs do not make a pipeline: %s\n",
            log);
    glDeleteProgramPipelines(1, &pipe);
    return 0x111;
  }
  grow(&entries_, n_, &cap_);
  entries_[n_++] = {key, {pipe, vp, fp, 0}};
  *program = {pipe, vp, fp, 0};
  return pica::kNumRegs;
}

uint32_t Cache::linked_pair(uint32_t vs, const char* source, uint64_t fhash,
                            vshader::Cache* vs_cache) {
  for (uint32_t i = 0; i < np_; ++i)
    if (pairs_[i].vs == vs && pairs_[i].fhash == fhash) return pairs_[i].program;
  const bool binary = g_binary_dir[0] != '\0';
  // The binary's key: both stages' GLSL by their hashes (a vertex shader this cache's vs_cache
  // did not make has none: never saved or loaded then).
  const uint64_t vhash = vs_cache->source_hash(vs);
  uint64_t pair = fnv(0xCBF29CE484222325u, &vhash, 8);
  pair = fnv(pair, &fhash, 8);
  const uint64_t bkey = binary_key("linked", pair);
  const bool keyed = binary && vhash != 0;
  GLuint lp = keyed ? load_binary(bkey, false) : 0;
  if (lp == 0) {
    const double t0 = now_ms();
    if (!vs_cache->ensure_compiled(vs)) return 0;
    const GLuint fs = compile_fragment(source);
    if (fs == 0) return 0;
    lp = link_pair(vs, fs, binary);
    glDeleteShader(fs);  // flagged; the program keeps its executable
    if (lp == 0) return 0;
    if (keyed) save_binary(lp, bkey);
    const double ms = now_ms() - t0;
    ++np_linked_;
    link_ms_ += ms;
    if (const LinkLog log = g_link_log.load()) log("linked", pair, bkey, ms);
  }
  grow(&pairs_, np_, &capp_);
  pairs_[np_++] = {vs, fhash, lp};
  return lp;
}

void set_uniforms(uint32_t program, const pica::Combiner& c) {
  glUniform4fv(glGetUniformLocation(program, "pica_const"), 6, &c.constant[0][0]);
  // Round 145: only a program whose stages read the buffer declares it (-1 otherwise, ignored).
  glUniform4fv(glGetUniformLocation(program, "pica_buffer"), 1, c.buffer_colour);
}

void set_fog_uniforms(uint32_t program, const pica::Fog& f) {
  const float colour[4] = {f.colour[0], f.colour[1], f.colour[2], f.flip ? 1.0f : 0.0f};
  glUniform4fv(glGetUniformLocation(program, "pica_fog_colour"), 1, colour);
  glUniform4fv(glGetUniformLocation(program, "pica_fog_lut"), pica::kFogEntries / 2, &f.lut[0][0]);
}

}  // namespace fshader
