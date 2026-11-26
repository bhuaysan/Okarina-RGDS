// The colour and depth buffers as GL objects (targets.h).
#include "targets.h"

#include <GLES3/gl32.h>
#include <stdlib.h>
#include <string.h>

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

}  // namespace

Targets::~Targets() {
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
    uint32_t* linear = static_cast<uint32_t*>(malloc(size_t(w) * h * 4));
    if (linear == nullptr) return 0x111;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    copy(vram_ + (fb.colour_addr - pica::kVramPhysical), linear, w, h, true, false);
    glBindTexture(GL_TEXTURE_2D, colour_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(w), GLsizei(h), GL_RGBA, GL_UNSIGNED_BYTE, linear);
    copy(vram_ + (fb.depth_addr - pica::kVramPhysical), linear, w, h, false, false);
    glBindTexture(GL_TEXTURE_2D, depth_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(w), GLsizei(h), GL_DEPTH_STENCIL,
                    GL_UNSIGNED_INT_24_8, linear);
    free(linear);
    held_ = true;
    changed_[0] = changed_[1] = false;
  }
  fb_ = fb;
  changed_[0] |= fb.colour_write;
  changed_[1] |= fb.depth_write || fb.stencil_write;
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  // A GL failure is not the game's: it stops at the flush register rather than going on.
  return glGetError() == GL_NO_ERROR ? pica::kNumRegs : 0x111;
}

bool Targets::flush(const pica::Gpu& gpu, uint32_t* stop) {
  if (!changed_[0] && !changed_[1]) return true;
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
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  if (glGetError() != GL_NO_ERROR) return false;
  for (int i = 0; i < 2; ++i) {
    unwritten_[i] |= changed_[i];
    changed_[i] = false;
  }
  return true;
}

bool Targets::invalidate(const pica::Gpu&, uint32_t* stop) {
  if (!changed_[0] && !changed_[1]) return true;
  *stop = 0x110;
  if (!write_back()) return false;
  held_ = changed_[0] = changed_[1] = false;
  return true;
}

bool Targets::sync(uint32_t addr, uint32_t size, bool write) {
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

bool Targets::finish() { return write_back(); }

// Reads the flushed copies of the buffers that owe VRAM bytes back and writes them in tiles (colour
// by glReadPixels; depth and stencil by GL_NV_read_depth_stencil, which Mesa's llvmpipe has).
bool Targets::write_back() {
  if (!unwritten_[0] && !unwritten_[1]) return true;
  uint32_t* linear = static_cast<uint32_t*>(malloc(size_t(width_) * height_ * 4));
  if (linear == nullptr) return false;
  glBindFramebuffer(GL_FRAMEBUFFER, flushed_fbo_);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  bool ok = true;
  if (unwritten_[0]) {
    glReadPixels(0, 0, GLsizei(width_), GLsizei(height_), GL_RGBA, GL_UNSIGNED_BYTE, linear);
    ok = glGetError() == GL_NO_ERROR;
    if (ok) copy(vram_ + (fb_.colour_addr - pica::kVramPhysical), linear, width_, height_, true, true);
  }
  if (ok && unwritten_[1]) {
    glReadPixels(0, 0, GLsizei(width_), GLsizei(height_), GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8,
                 linear);
    ok = glGetError() == GL_NO_ERROR;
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
