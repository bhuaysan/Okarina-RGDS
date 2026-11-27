// The colour and depth buffers as GL objects (targets.h).
#include "targets.h"

#include <GLES3/gl32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "profile.h"

namespace targets {
namespace {

// A pixel in VRAM and in GL, as 32-bit little-endian words. Colour: "Color components are laid
// out in reverse byte order in memory, with the most significant bits used first"
// (GPUREG_COLORBUFFER_FORMAT, GPU_Internal Registers - 3dbrew.html): an RGBA8 pixel is the bytes
// A, B, G, R, and GL's RGBA / UNSIGNED_BYTE is R, G, B, A. Depth: GL's DEPTH_STENCIL /
// UNSIGNED_INT_24_8 word holds depth in bits 8-31 and stencil in 0-7; a D24S8 pixel in VRAM is
// taken as depth in bits 0-23 and stencil in 24-31 (no page says; ledger A124).
uint32_t to_gl(uint32_t v, bool colour) { return colour ? __builtin_bswap32(v) : v << 8 | v >> 24; }
uint32_t to_vram(uint32_t w, bool colour) { return colour ? __builtin_bswap32(w) : w >> 8 | w << 24; }

// Copies a whole buffer between VRAM at `tiled` (8x8 tiles, pica::tiled_index) and `linear`,
// GL's rows from its first: GL row y (window y) is the buffer's row h - 1 - y in memory, the rows
// counted from the end as a texture's are (A151), so memory row 0 holds the window's top row
// (card 077, ledger A162: the game's title reads unmirrored only so, A163; no page gives the
// buffer's row order, and the same screens would come from a DisplayTransfer that reversed rows).
void copy(uint8_t* tiled, uint32_t* linear, uint32_t w, uint32_t h, bool colour, bool to_tiled) {
  for (uint32_t y = 0; y < h; ++y)
    for (uint32_t x = 0; x < w; ++x) {
      uint8_t* p = tiled + 4 * size_t(pica::tiled_index(x, h - 1 - y, w));
      uint32_t v;
      if (to_tiled) {
        v = to_vram(linear[size_t(y) * w + x], colour);
        memcpy(p, &v, 4);
      } else {
        memcpy(&v, p, 4);
        linear[size_t(y) * w + x] = to_gl(v, colour);
      }
    }
}

// The depth/stencil read-back (round 079, review 179). GLES reads only colour with glReadPixels:
// "Only three format / type parameter pairs are accepted" - RGBA / UNSIGNED_BYTE and two integer
// pairs - plus one the implementation chooses (glReadPixels - Khronos (OpenGL ES 3).html);
// GL_NV_read_depth_stencil adds DEPTH_STENCIL, and Mesa's llvmpipe has that extension while the
// RG DS's Mali-G52 has not (its extension list, review 179). So the flushed DEPTH24_STENCIL8
// texture is drawn into an RGBA8 texture, one fragment per pixel (texelFetch at the fragment's own
// window position), and that is read: pass 1 samples depth (a sampler2D with
// DEPTH_STENCIL_TEXTURE_MODE = DEPTH_COMPONENT, "the depth component of the texel in R"), pass 2
// stencil (a usampler2D with STENCIL_INDEX; glTexParameter - Khronos (OpenGL ES 3).html), each
// writing its bytes through a colour mask. That the mode needs GLES 3.1 is not on the saved page:
// the version is checked and every GL error fails the read-back by name. The bytes R, G, B, A are then stencil, depth bits 0-7, 8-15, 16-23: as a
// little-endian word, the UNSIGNED_INT_24_8 word (depth in bits 8-31, stencil in 0-7) that copy()
// takes. Depth comes back as a float near n / (2^24 - 1) (a normalized fixed-point value), but
// how near is the sampler's (review 179). Two conversions are handled, the "model" of the pass:
// 0, the correctly rounded n / (2^24 - 1) (this host's radeonsi), for which round(d x (2^24 - 1))
// gives every n back (all 2^24 checked in numpy); 1, n x fl(1 / (2^24 - 1)) (llvmpipe), up to 1.25
// off n once scaled back, for which the shader takes the n within 2 of that, nearest first,
// whose n x fl(1 / (2^24 - 1)) in the shader's float is exactly d. Which one a GPU uses is not on
// a page (ledger A167): before the first depth read-back of a Targets the pass is run on a sample
// of 65,536 values (depth_check()) with model 0, then 1, and the first that gives the sample back
// exactly is kept; with neither the read-back fails by name. tests/pica/g_targets checks all 2^24
// values on llvmpipe. Each byte b is written as b / 255 into a UNORM8 channel, which stores b.
const char* const kPackVertex =
    "#version 310 es\n"
    "void main() {\n"
    "  vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";
const char* const kPackFragment[2] = {
    "#version 310 es\n"
    "precision highp float;\n"
    "precision highp int;\n"
    "uniform highp sampler2D pack_depth;\n"
    "uniform int pack_model;\n"
    "out vec4 pack_out;\n"
    "void main() {\n"
    "  float d = texelFetch(pack_depth, ivec2(gl_FragCoord.xy), 0).r;\n"
    "  int n0 = int(round(clamp(d, 0.0, 1.0) * 16777215.0)), n = n0;\n"
    "  bool found = pack_model == 0;\n"
    "  for (int i = 0; i < 5 && !found; ++i) {\n"
    "    int c = clamp(n0 + ((i & 1) == 1 ? (i + 1) / 2 : -(i / 2)), 0, 16777215);\n"
    "    if (float(c) * (1.0 / 16777215.0) == d) { n = c; found = true; }\n"
    "  }\n"
    "  uint u = uint(n);\n"
    "  pack_out = vec4(0.0, float(u & 255u), float(u >> 8 & 255u), float(u >> 16)) / 255.0;\n"
    "}\n",
    "#version 310 es\n"
    "precision highp float;\n"
    "precision highp int;\n"
    "uniform highp usampler2D pack_stencil;\n"
    "out vec4 pack_out;\n"
    "void main() {\n"
    "  uint s = texelFetch(pack_stencil, ivec2(gl_FragCoord.xy), 0).r;\n"
    "  pack_out = vec4(float(s & 255u) / 255.0, 0.0, 0.0, 0.0);\n"
    "}\n"};

GLuint pack_shader(GLenum kind, const char* text) {
  const GLuint s = glCreateShader(kind);
  glShaderSource(s, 1, &text, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    glDeleteShader(s);
    return 0;
  }
  return s;
}

// The GL state the pass changes, put back afterwards: a read-back runs in the middle of a draw's
// setup (pipeline.cpp: a sync() for a texture comes after the vertex arrays, the viewport, the
// depth test and the colour mask are set).
struct Saved {
  GLint program, vao, active, texture, sampler, viewport[4], draw_fbo, read_fbo;
  GLboolean mask[4], caps[6];
};
const GLenum kCaps[6] = {GL_DEPTH_TEST, GL_STENCIL_TEST, GL_BLEND, GL_SCISSOR_TEST, GL_CULL_FACE,
                         GL_DITHER};
constexpr GLenum kPackUnit = 3;  // the pipeline's textures use units 0-2

void save(Saved* s) {
  glGetIntegerv(GL_CURRENT_PROGRAM, &s->program);
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &s->vao);
  glGetIntegerv(GL_ACTIVE_TEXTURE, &s->active);
  glActiveTexture(GL_TEXTURE0 + kPackUnit);
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &s->texture);
  glGetIntegerv(GL_SAMPLER_BINDING, &s->sampler);
  glGetIntegerv(GL_VIEWPORT, s->viewport);
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s->draw_fbo);
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &s->read_fbo);
  glGetBooleanv(GL_COLOR_WRITEMASK, s->mask);
  for (int i = 0; i < 6; ++i) s->caps[i] = glIsEnabled(kCaps[i]);
}

void restore(const Saved& s) {
  glUseProgram(GLuint(s.program));
  glBindVertexArray(GLuint(s.vao));
  glBindTexture(GL_TEXTURE_2D, GLuint(s.texture));
  glBindSampler(kPackUnit, GLuint(s.sampler));
  glActiveTexture(GLenum(s.active));
  glViewport(s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(s.draw_fbo));
  glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(s.read_fbo));
  glColorMask(s.mask[0], s.mask[1], s.mask[2], s.mask[3]);
  for (int i = 0; i < 6; ++i) (s.caps[i] ? glEnable : glDisable)(kCaps[i]);
}

}  // namespace

// Reads the DEPTH24_STENCIL8 `texture` (w x h) into `linear` (w x h words, GL's rows from its
// first, as glReadPixels gives them) through the pass described above.
bool Targets::read_depth_stencil(uint32_t texture, uint32_t w, uint32_t h, uint32_t* linear) {
  if (pack_vao_ == 0) {
    // Stencil texturing is GLES 3.1 (DEPTH_STENCIL_TEXTURE_MODE), as are the shaders' version.
    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major < 3 || (major == 3 && minor < 1)) {
      gl_failure_ = "the depth/stencil read-back needs GLES 3.1 (stencil texturing)";
      return false;
    }
    const GLuint vs = pack_shader(GL_VERTEX_SHADER, kPackVertex);
    for (int i = 0; i < 2; ++i) {
      const GLuint fs = pack_shader(GL_FRAGMENT_SHADER, kPackFragment[i]);
      GLint linked = 0;
      if (vs != 0 && fs != 0) {
        pack_program_[i] = glCreateProgram();
        glAttachShader(pack_program_[i], vs);
        glAttachShader(pack_program_[i], fs);
        glLinkProgram(pack_program_[i]);
        glGetProgramiv(pack_program_[i], GL_LINK_STATUS, &linked);
      }
      if (fs != 0) glDeleteShader(fs);
      if (!linked) {
        if (vs != 0) glDeleteShader(vs);
        gl_failure_ = "the depth/stencil read-back's shaders do not compile or link";
        return false;
      }
    }
    glDeleteShader(vs);
    glGenVertexArrays(1, &pack_vao_);
    glGenTextures(1, &pack_texture_);
    glGenFramebuffers(1, &pack_fbo_);
  }
  Saved saved;
  save(&saved);  // leaves unit kPackUnit active
  if (pack_width_ != w || pack_height_ != h) {
    glBindTexture(GL_TEXTURE_2D, pack_texture_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLsizei(w), GLsizei(h), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 nullptr);
    glBindFramebuffer(GL_FRAMEBUFFER, pack_fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pack_texture_, 0);
    pack_width_ = w, pack_height_ = h;
  }
  glBindFramebuffer(GL_FRAMEBUFFER, pack_fbo_);
  bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  glViewport(0, 0, GLsizei(w), GLsizei(h));
  for (int i = 0; i < 6; ++i) glDisable(kCaps[i]);
  glBindVertexArray(pack_vao_);
  glBindSampler(kPackUnit, 0);
  glBindTexture(GL_TEXTURE_2D, texture);
  // texelFetch reads level 0 of a complete texture: no mipmaps, so a minification filter
  // without them (an integer sampler also needs NEAREST).
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
  const GLenum mode[2] = {GL_DEPTH_COMPONENT, GL_STENCIL_INDEX};
  const char* const sampler[2] = {"pack_depth", "pack_stencil"};
  for (int i = 0; ok && i < 2; ++i) {
    glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_STENCIL_TEXTURE_MODE, GLint(mode[i]));
    glUseProgram(pack_program_[i]);
    glUniform1i(glGetUniformLocation(pack_program_[i], sampler[i]), GLint(kPackUnit));
    if (i == 0) glUniform1i(glGetUniformLocation(pack_program_[0], "pack_model"), depth_model_);
    if (i == 0) glColorMask(GL_FALSE, GL_TRUE, GL_TRUE, GL_TRUE);
    else glColorMask(GL_TRUE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }
  glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_DEPTH_COMPONENT);
  if (ok) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, pack_fbo_);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, GLsizei(w), GLsizei(h), GL_RGBA, GL_UNSIGNED_BYTE, linear);
  }
  ok = glGetError() == GL_NO_ERROR && ok;
  restore(saved);
  if (!ok) gl_failure_ = "the depth/stencil read-back's pass failed in GL";
  return ok;
}

bool Targets::depth_model() {
  if (depth_model_ >= 0) return true;
  static char line[2][200];
  for (int m = 0; m < 2; ++m) {
    depth_model_ = m;
    if (check(0, 65536, 257)) return true;
    snprintf(line[m], sizeof line[m], "%.190s", gl_failure_ != nullptr ? gl_failure_ : "?");
  }
  depth_model_ = -1;
  snprintf(check_line_, sizeof check_line_, "no depth conversion fits this GPU: %.200s / %.200s",
           line[0], line[1]);
  gl_failure_ = check_line_;
  return false;
}

bool Targets::depth_check(uint32_t first, uint32_t count, uint32_t step) {
  gl_failure_ = nullptr;
  return depth_model() && check(first, count, step);
}

bool Targets::check(uint32_t first, uint32_t count, uint32_t step) {
  gl_failure_ = nullptr;
  const uint32_t w = count < 1024 ? count : 1024, h = count == 0 ? 0 : (count + w - 1) / w;
  uint32_t* words = static_cast<uint32_t*>(malloc(size_t(w) * h * 4 + 4));
  uint32_t* back = static_cast<uint32_t*>(malloc(size_t(w) * h * 4 + 4));
  if (count == 0 || words == nullptr || back == nullptr) {
    free(words);
    free(back);
    gl_failure_ = "no memory for the depth read-back's check";
    return false;
  }
  // Value i: depth first + i * step (mod 2^24), stencil 255 minus its low byte; the rest of the
  // last row repeats value 0.
  for (uint32_t i = 0; i < w * h; ++i) {
    const uint32_t n = (first + (i < count ? i : 0) * step) & 0xFFFFFF;
    words[i] = n << 8 | (255 - (n & 0xFF));
  }
  GLuint texture = 0;
  GLint before = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &before);
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, GLsizei(w), GLsizei(h), 0, GL_DEPTH_STENCIL,
               GL_UNSIGNED_INT_24_8, words);
  glBindTexture(GL_TEXTURE_2D, GLuint(before));
  bool ok = glGetError() == GL_NO_ERROR && read_depth_stencil(texture, w, h, back);
  glDeleteTextures(1, &texture);
  uint32_t changed = 0, first_changed = 0;
  for (uint32_t i = 0; ok && i < count; ++i)
    if (back[i] != words[i] && changed++ == 0) first_changed = i;
  if (changed != 0) {
    const uint32_t i = first_changed;
    snprintf(check_line_, sizeof check_line_,
             "the depth/stencil read-back is not exact on this GPU: %u of %u values came back "
             "changed, the first depth 0x%06X stencil 0x%02X as 0x%06X 0x%02X",
             changed, count, words[i] >> 8, words[i] & 0xFF, back[i] >> 8, back[i] & 0xFF);
    gl_failure_ = check_line_;
    ok = false;
  }
  if (!ok && gl_failure_ == nullptr) gl_failure_ = "the depth read-back's check failed in GL";
  free(words);
  free(back);
  return ok;
}

Targets::~Targets() {
  if (pack_vao_ != 0) {
    glDeleteProgram(pack_program_[0]);
    glDeleteProgram(pack_program_[1]);
    glDeleteVertexArrays(1, &pack_vao_);
    glDeleteTextures(1, &pack_texture_);
    glDeleteFramebuffers(1, &pack_fbo_);
  }
  if (fbo_ == 0) return;
  glDeleteFramebuffers(1, &fbo_);
  glDeleteFramebuffers(1, &flushed_fbo_);
  glDeleteTextures(1, &colour_);
  glDeleteTextures(1, &depth_);
  glDeleteTextures(2, flushed_);
}

uint32_t Targets::moved(const pica::Framebuffer& fb) const {
  if (fb.colour_addr != fb_.colour_addr) return 0x11D;
  if (fb.depth_addr != fb_.depth_addr) return 0x11C;
  if (fb.width != fb_.width || fb.height != fb_.height) return 0x11E;
  return pica::kNumRegs;
}

uint32_t Targets::bind(const pica::Gpu& gpu) {
  gl_failure_ = nullptr;
  pica::Framebuffer fb;
  uint32_t stop = pica::framebuffer(gpu, &fb);
  if (stop == pica::kNumRegs && held_ && (changed_[0] || changed_[1])) stop = moved(fb);
  if (stop != pica::kNumRegs) return stop;
  const uint32_t w = fb.width, h = fb.height;
  if (!held_ || moved(fb) != pica::kNumRegs) {
    // The buffers held before go to VRAM first: the new ones may be loaded from the same bytes.
    if (!write_back()) return 0x111;
    if (fbo_ == 0) {
      glGenFramebuffers(1, &fbo_);
      glGenFramebuffers(1, &flushed_fbo_);
      glGenTextures(1, &colour_);
      glGenTextures(1, &depth_);
      glGenTextures(2, flushed_);
    }
    if (w != width_ || h != height_) {
      const uint32_t fbos[2] = {fbo_, flushed_fbo_}, colours[2] = {colour_, flushed_[0]},
                     depths[2] = {depth_, flushed_[1]};
      for (int i = 0; i < 2; ++i) {
        glBindTexture(GL_TEXTURE_2D, colours[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLsizei(w), GLsizei(h), 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, depths[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, GLsizei(w), GLsizei(h), 0,
                     GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
        glBindFramebuffer(GL_FRAMEBUFFER, fbos[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colours[i], 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D,
                               depths[i], 0);
      }
      width_ = w, height_ = h;
    }
    profile::gpu_wait();
    profile::Scope load(profile::kLoad);
    uint32_t* linear = static_cast<uint32_t*>(malloc(size_t(w) * h * 4));
    if (linear == nullptr) {
      gl_failure_ = "out of memory for loading the buffers";
      return 0x111;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    copy(vram_ + (fb.colour_addr - pica::kVramPhysical), linear, w, h, true, false);
    glBindTexture(GL_TEXTURE_2D, colour_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(w), GLsizei(h), GL_RGBA, GL_UNSIGNED_BYTE, linear);
    copy(vram_ + (fb.depth_addr - pica::kVramPhysical), linear, w, h, false, false);
    glBindTexture(GL_TEXTURE_2D, depth_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(w), GLsizei(h), GL_DEPTH_STENCIL,
                    GL_UNSIGNED_INT_24_8, linear);
    profile::gpu_done();
    free(linear);
    held_ = true;
    changed_[0] = changed_[1] = false;
  }
  fb_ = fb;
  changed_[0] |= fb.colour_write;
  changed_[1] |= fb.depth_write || fb.stencil_write;
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  // A GL failure is not the game's: it stops at the flush register rather than going on.
  if (glGetError() == GL_NO_ERROR) return pica::kNumRegs;
  gl_failure_ = "loading or binding the buffers failed in GL";
  return 0x111;
}

bool Targets::flush(const pica::Gpu& gpu, uint32_t* stop) {
  gl_failure_ = nullptr;
  if (!changed_[0] && !changed_[1]) return true;
  profile::gpu_wait();
  profile::Scope scope(profile::kFlush);
  pica::Framebuffer fb;
  *stop = pica::framebuffer(gpu, &fb);
  if (*stop == pica::kNumRegs) *stop = moved(fb);
  if (*stop != pica::kNumRegs) return false;
  *stop = 0x111;
  // The flushed copies take what changed, inside GL; nothing is read back here (A126).
  glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, flushed_fbo_);
  const GLbitfield bits = (changed_[0] ? GL_COLOR_BUFFER_BIT : 0) |
                          (changed_[1] ? GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT : 0);
  glBlitFramebuffer(0, 0, GLsizei(width_), GLsizei(height_), 0, 0, GLsizei(width_),
                    GLsizei(height_), bits, GL_NEAREST);
  profile::gpu_done();
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  if (glGetError() != GL_NO_ERROR) {
    gl_failure_ = "the flush's copy failed in GL";
    return false;
  }
  for (int i = 0; i < 2; ++i) {
    unwritten_[i] |= changed_[i];
    changed_[i] = false;
  }
  return true;
}

bool Targets::invalidate(const pica::Gpu&, uint32_t* stop) {
  gl_failure_ = nullptr;
  if (!changed_[0] && !changed_[1]) return true;
  *stop = 0x110;
  if (!write_back()) return false;
  held_ = changed_[0] = changed_[1] = false;
  return true;
}

bool Targets::sync(uint32_t addr, uint32_t size, bool write) {
  gl_failure_ = nullptr;
  if (!held_) return true;
  const uint64_t end = uint64_t(addr) + size, bytes = uint64_t(width_) * height_ * 4;
  const uint32_t at[2] = {fb_.colour_addr, fb_.depth_addr};
  bool hit = false, owed = false;
  for (int i = 0; i < 2; ++i) {
    const bool in = addr < at[i] + bytes && at[i] < end;
    hit |= in;
    owed |= in && unwritten_[i];
  }
  if (write && hit && (changed_[0] || changed_[1])) return false;
  // A writer that meets a held buffer drops both (below), so everything a flush left is written
  // back first: nothing may stay unwritten once nothing is held (review 146).
  if ((owed || (write && hit)) && !write_back()) return false;
  if (write && hit) held_ = false;
  return true;
}

bool Targets::finish() {
  gl_failure_ = nullptr;
  return write_back();
}

// Reads the flushed copies of the buffers that owe VRAM bytes back and writes them in tiles (colour
// by glReadPixels; depth and stencil through read_depth_stencil(), the same on host and device).
bool Targets::write_back() {
  if (!unwritten_[0] && !unwritten_[1]) return true;
  uint32_t* linear = static_cast<uint32_t*>(malloc(size_t(width_) * height_ * 4));
  if (linear == nullptr) {
    gl_failure_ = "out of memory for the read-back";
    return false;
  }
  profile::gpu_wait();
  glBindFramebuffer(GL_FRAMEBUFFER, flushed_fbo_);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  bool ok = true;
  if (unwritten_[0]) {
    {
      profile::Scope read(profile::kReadColour);
      glReadPixels(0, 0, GLsizei(width_), GLsizei(height_), GL_RGBA, GL_UNSIGNED_BYTE, linear);
      ok = glGetError() == GL_NO_ERROR;
    }
    profile::Scope detile(profile::kDetileColour);
    if (ok) copy(vram_ + (fb_.colour_addr - pica::kVramPhysical), linear, width_, height_, true, true);
    else gl_failure_ = "glReadPixels of the colour buffer failed";
  }
  if (ok && unwritten_[1] && depth_model_ < 0) {
    // Once, before the first depth read-back: the conversion that gives a sample back exactly
    // (ledger A167). The values: every 257th depth, so that each low byte occurs.
    ok = depth_model();
    glBindFramebuffer(GL_FRAMEBUFFER, flushed_fbo_);
  }
  if (ok && unwritten_[1]) {
    {
      profile::Scope pass(profile::kDepthPass);
      ok = read_depth_stencil(flushed_[1], width_, height_, linear);
    }
    profile::Scope detile(profile::kDetileDepth);
    if (ok) copy(vram_ + (fb_.depth_addr - pica::kVramPhysical), linear, width_, height_, false, true);
  }
  free(linear);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  // What was written is what the watcher must forget, also when GL failed half way (card 074-b).
  const uint32_t bytes = width_ * height_ * 4;
  if (watcher_ != nullptr && unwritten_[0]) watcher_->written(fb_.colour_addr, bytes);
  if (watcher_ != nullptr && unwritten_[1]) watcher_->written(fb_.depth_addr, bytes);
  if (ok) unwritten_[0] = unwritten_[1] = false;
  return ok;
}

}  // namespace targets
