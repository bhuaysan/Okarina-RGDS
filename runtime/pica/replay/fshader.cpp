// The replay's fragment shaders (fshader.h).
#include "fshader.h"

#include <GLES3/gl32.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <initializer_list>

#include "profile.h"

namespace fshader {

namespace {

char g_binary_dir[1024] = "";

uint64_t fnv(uint64_t h, const void* p, size_t bytes) {
  for (size_t b = 0; b < bytes; ++b) h = (h ^ static_cast<const uint8_t*>(p)[b]) * 0x100000001B3u;
  return h;
}

// A saved binary: "PICABIN1", the GL binary format, its length, then its bytes.
constexpr char kMagic[8] = {'P', 'I', 'C', 'A', 'B', 'I', 'N', '1'};

void binary_path(char* path, size_t size, uint64_t key) {
  snprintf(path, size, "%s/%016llx.bin", g_binary_dir, (unsigned long long)key);
}

// A program from the binary saved under `key`, or 0.
GLuint load_binary(uint64_t key) {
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
      glProgramBinary(p, format, bytes, GLsizei(length));
      GLint ok = GL_FALSE;
      glGetProgramiv(p, GL_LINK_STATUS, &ok);
      if (ok != GL_TRUE) {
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

}  // namespace

void set_binary_dir(const char* dir) {
  snprintf(g_binary_dir, sizeof g_binary_dir, "%s", dir != nullptr ? dir : "");
}

bool binary_dir_set() { return g_binary_dir[0] != '\0'; }

Cache::~Cache() {
  for (uint32_t i = 0; i < n_; ++i) {
    glDeleteProgram(entries_[i].program);
    glDeleteShader(entries_[i].fs);
  }
  free(entries_);
}

uint32_t Cache::get(const pica::Combiner& c, const pica::VshConfig& v, uint32_t vs,
                    const char* textures, uint32_t* program, uint8_t alpha_func,
                    bool tag_check, vshader::Cache* vs_cache) {
  // The key: 64-bit FNV-1a over the vertex shader, the stages, the sources read, the colour's
  // outputs when a stage reads it, the alpha test's function (card 075) and the texture text;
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
  add(&alpha_func, 1);
  add(&tag_check, 1);
  for (const char* p = textures; p != nullptr && *p != '\0'; ++p) add(p, 1);
  for (uint32_t i = 0; i < n_; ++i) {
    if (entries_[i].key != key) continue;
    *program = entries_[i].program;
    return pica::kNumRegs;
  }
  // Round 111: a miss's translation, compile and link count as the shader stage (profile.h).
  profile::Scope build(profile::kShader);
  char* source;
  const uint32_t stop = pica::combiner_glsl(c, v, textures, &source, alpha_func, tag_check);
  if (stop != pica::kNumRegs) return stop;
  // Round 123: the binary cache (set_binary_dir), when there is one and the vertex shader's
  // source is known.
  const uint64_t vs_hash = vs_cache != nullptr ? vs_cache->source_hash(vs) : 0;
  const bool binary = g_binary_dir[0] != '\0' && vs_hash != 0;
  uint64_t bkey = 0;
  if (binary) {
    bkey = fnv(0xCBF29CE484222325u, &vs_hash, 8);
    bkey = fnv(bkey, source, strlen(source));
    for (GLenum name : {GLenum(GL_RENDERER), GLenum(GL_VERSION)}) {
      const char* t = reinterpret_cast<const char*>(glGetString(name));
      if (t != nullptr) bkey = fnv(bkey, t, strlen(t) + 1);
    }
    // Round 125 (ROADMAP item 92): load_binary() consumes the errors its own calls raise, so one
    // an earlier call of the draw left pending is reported here, as a GL failure (0x111), and
    // not swallowed with them.
    if (glGetError() != GL_NO_ERROR) {
      while (glGetError() != GL_NO_ERROR) {
      }
      free(source);
      return 0x111;
    }
    if (const GLuint p = load_binary(bkey)) {
      free(source);
      if (n_ == cap_) {
        cap_ = cap_ ? 2 * cap_ : 8;
        entries_ = static_cast<Entry*>(realloc(entries_, cap_ * sizeof *entries_));
        if (entries_ == nullptr) abort();
      }
      entries_[n_++] = {key, p, 0};
      *program = p;
      return pica::kNumRegs;
    }
  }
  if (vs_cache != nullptr && !vs_cache->ensure_compiled(vs)) {
    free(source);
    return 0x111;
  }
  const GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
  glShaderSource(fs, 1, &source, nullptr);
  glCompileShader(fs);
  free(source);
  GLint ok = GL_FALSE;
  char log[1024] = "";
  glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
  if (ok != GL_TRUE) {
    glGetShaderInfoLog(fs, sizeof log, nullptr, log);
    fprintf(stderr, "pica-replay: the combiner translation does not compile: %s\n", log);
    glDeleteShader(fs);
    return 0x111;
  }
  const GLuint p = glCreateProgram();
  glAttachShader(p, vs);
  glAttachShader(p, fs);
  if (binary) glProgramParameteri(p, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
  glLinkProgram(p);
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (ok != GL_TRUE) {
    glGetProgramInfoLog(p, sizeof log, nullptr, log);
    fprintf(stderr, "pica-replay: the vertex and fragment shaders do not link: %s\n", log);
    glDeleteProgram(p);
    glDeleteShader(fs);
    return 0x111;
  }
  if (n_ == cap_) {
    cap_ = cap_ ? 2 * cap_ : 8;
    entries_ = static_cast<Entry*>(realloc(entries_, cap_ * sizeof *entries_));
    if (entries_ == nullptr) abort();
  }
  entries_[n_++] = {key, p, fs};
  if (binary) save_binary(p, bkey);
  *program = p;
  return pica::kNumRegs;
}

void set_uniforms(uint32_t program, const pica::Combiner& c) {
  glUniform4fv(glGetUniformLocation(program, "pica_const"), 6, &c.constant[0][0]);
}

void set_fog_uniforms(uint32_t program, const pica::Fog& f) {
  const float colour[4] = {f.colour[0], f.colour[1], f.colour[2], f.flip ? 1.0f : 0.0f};
  glUniform4fv(glGetUniformLocation(program, "pica_fog_colour"), 1, colour);
  glUniform4fv(glGetUniformLocation(program, "pica_fog_lut"), pica::kFogEntries / 2, &f.lut[0][0]);
}

}  // namespace fshader
