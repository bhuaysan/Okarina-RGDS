// The replay's fragment shaders (fshader.h).
#include "fshader.h"

#include <GLES3/gl32.h>
#include <stdio.h>
#include <stdlib.h>

#include "profile.h"

namespace fshader {

Cache::~Cache() {
  for (uint32_t i = 0; i < n_; ++i) {
    glDeleteProgram(entries_[i].program);
    glDeleteShader(entries_[i].fs);
  }
  free(entries_);
}

uint32_t Cache::get(const pica::Combiner& c, const pica::VshConfig& v, uint32_t vs,
                    const char* textures, uint32_t* program, uint8_t alpha_func,
                    bool tag_check) {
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
