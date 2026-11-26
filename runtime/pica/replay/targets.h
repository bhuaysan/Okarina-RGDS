// The PICA200's colour and depth buffers as GL objects (card 067-a, ROADMAP D13, D15): an RGBA8
// texture and a DEPTH24_STENCIL8 texture on one framebuffer object, the size of FRAMEBUFFER_DIM.
// They are the GPU's framebuffer cache: loaded from the replay's image of VRAM when a draw first
// binds them or binds them after an invalidate, and written back into it, in the PICA's tiled
// layout, at a flush after a draw may have changed them. VRAM stays the one memory that
// DisplayTransfer and everything else reads.
#pragma once

#include <stdint.h>

#include "pica.h"

namespace targets {

class Targets final : public pica::Renderer {
 public:
  // `vram`: the replay's image of VRAM, pica::kVramBytes bytes from physical pica::kVramPhysical.
  explicit Targets(uint8_t* vram) : vram_(vram) {}
  Targets(const Targets&) = delete;
  Targets& operator=(const Targets&) = delete;
  ~Targets();

  // For a draw, with a current GLES 3.2 context (headless::open): binds the framebuffer object
  // of the buffers the registers name, loading them from VRAM when they are not held, and marks
  // the buffers the draw may write (COLORBUFFER_WRITE, DEPTHBUFFER_WRITE) as changed. Returns
  // pica::kNumRegs, or the register to stop at: pica::framebuffer()'s, or, while a changed
  // buffer is held unflushed, the first of COLORBUFFER_LOC, DEPTHBUFFER_LOC, FRAMEBUFFER_DIM
  // that names other buffers (ledger A123).
  uint32_t bind(const pica::Gpu& gpu);

  // FRAMEBUFFER_FLUSH: writes each changed buffer back to VRAM and holds it as unchanged; with
  // none changed, nothing is done and no register is read. FRAMEBUFFER_INVALIDATE: the buffers
  // are no longer held, and changes not flushed are lost ("it does not flush the cache").
  bool flush(const pica::Gpu& gpu, uint32_t* stop) override;
  bool invalidate(const pica::Gpu& gpu, uint32_t* stop) override;

 private:
  uint32_t moved(const pica::Framebuffer& fb) const;
  uint8_t* vram_;
  pica::Framebuffer fb_ = {};
  bool held_ = false, colour_changed_ = false, depth_changed_ = false;
  uint32_t fbo_ = 0, colour_ = 0, depth_ = 0, width_ = 0, height_ = 0;
};

}  // namespace targets
