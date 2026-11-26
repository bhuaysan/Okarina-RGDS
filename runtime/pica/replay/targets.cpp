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
// GL's rows from its first: GL row y is the buffer's row y (ledger A121).
void copy(uint8_t* tiled, uint32_t* linear, uint32_t w, uint32_t h, bool colour, bool to_tiled) {
  for (uint32_t y = 0; y < h; ++y)
    for (uint32_t x = 0; x < w; ++x) {
      uint8_t* p = tiled + 4 * size_t(pica::tiled_index(x, y, w));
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
  glDeleteTextures(1, &colour_);
  glDeleteTextures(1, &depth_);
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
  if (stop == pica::kNumRegs && held_ && (colour_changed_ || depth_changed_)) stop = moved(fb);
  if (stop != pica::kNumRegs) return stop;
  const uint32_t w = fb.width, h = fb.height;
  if (!held_ || moved(fb) != pica::kNumRegs) {
    if (fbo_ == 0) {
      glGenFramebuffers(1, &fbo_);
      glGenTextures(1, &colour_);
      glGenTextures(1, &depth_);
    }
    if (w != width_ || h != height_) {
      glBindTexture(GL_TEXTURE_2D, colour_);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLsizei(w), GLsizei(h), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                   nullptr);
      glBindTexture(GL_TEXTURE_2D, depth_);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, GLsizei(w), GLsizei(h), 0,
                   GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colour_, 0);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depth_, 0);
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
    colour_changed_ = depth_changed_ = false;
  }
  fb_ = fb;
  colour_changed_ |= fb.colour_write;
  depth_changed_ |= fb.depth_write || fb.stencil_write;
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  // A GL failure is not the game's: it stops at the flush register rather than going on.
  return glGetError() == GL_NO_ERROR ? pica::kNumRegs : 0x111;
}

bool Targets::flush(const pica::Gpu& gpu, uint32_t* stop) {
  if (!colour_changed_ && !depth_changed_) return true;
  pica::Framebuffer fb;
  *stop = pica::framebuffer(gpu, &fb);
  if (*stop == pica::kNumRegs) *stop = moved(fb);
  if (*stop != pica::kNumRegs) return false;
  *stop = 0x111;
  uint32_t* linear = static_cast<uint32_t*>(malloc(size_t(width_) * height_ * 4));
  if (linear == nullptr) return false;
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  bool ok = true;
  if (colour_changed_) {
    glReadPixels(0, 0, GLsizei(width_), GLsizei(height_), GL_RGBA, GL_UNSIGNED_BYTE, linear);
    ok = glGetError() == GL_NO_ERROR;
    if (ok) copy(vram_ + (fb_.colour_addr - pica::kVramPhysical), linear, width_, height_, true, true);
  }
  // Reading depth and stencil back needs GL_NV_read_depth_stencil, which Mesa's llvmpipe has.
  if (ok && depth_changed_) {
    glReadPixels(0, 0, GLsizei(width_), GLsizei(height_), GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8,
                 linear);
    ok = glGetError() == GL_NO_ERROR;
    if (ok) copy(vram_ + (fb_.depth_addr - pica::kVramPhysical), linear, width_, height_, false, true);
  }
  free(linear);
  if (ok) colour_changed_ = depth_changed_ = false;
  return ok;
}

bool Targets::invalidate(const pica::Gpu&, uint32_t*) {
  held_ = colour_changed_ = depth_changed_ = false;
  return true;
}

}  // namespace targets
