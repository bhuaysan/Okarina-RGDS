// The PICA200's colour and depth buffers as GL objects (cards 067-a, 068-a; ROADMAP D13, D15): an
// RGBA8 texture and a DEPTH24_STENCIL8 texture on one framebuffer object, the size of
// FRAMEBUFFER_DIM. They are the GPU's framebuffer cache: loaded from the replay's image of VRAM
// when a draw binds buffers they do not hold. A flush copies what draws changed into a second
// pair of textures, the flushed copies, inside GL; VRAM gets those bytes, in the PICA's tiled
// layout, only when something else reads or writes VRAM there, when the draws move to other
// buffers, or at the end of a replay (the lazy write-back, ledger A126). So VRAM stays the one
// memory truth for every reader the replay has: each calls sync() first.
#pragma once

#include <stdint.h>

#include "pica.h"

namespace targets {

// Told of each range of VRAM the targets write (card 074-b): what was made from those bytes, the
// texture cache's decoded textures, is no longer what memory holds.
class Watcher {
 public:
  virtual void written(uint32_t addr, uint32_t size) = 0;  // physical

 protected:
  ~Watcher() = default;
};

class Targets final : public pica::Renderer {
 public:
  // `vram`: the replay's image of VRAM, pica::kVramBytes bytes from physical pica::kVramPhysical.
  explicit Targets(uint8_t* vram) : vram_(vram) {}
  Targets(const Targets&) = delete;
  Targets& operator=(const Targets&) = delete;
  ~Targets();

  // For a draw, with a current GLES 3.2 context (headless::open): binds the framebuffer object
  // of the buffers the registers name, loading them from VRAM when they are not held (first
  // writing back what a flush left of the buffers held before), and marks the buffers the draw
  // may write (COLORBUFFER_WRITE, DEPTHBUFFER_WRITE) as changed. Returns pica::kNumRegs, or the
  // register to stop at: pica::framebuffer()'s, or, while a changed buffer is held unflushed,
  // the first of COLORBUFFER_LOC, DEPTHBUFFER_LOC, FRAMEBUFFER_DIM that names other buffers
  // (ledger A123).
  uint32_t bind(const pica::Gpu& gpu);

  // FRAMEBUFFER_FLUSH: copies each changed buffer into its flushed copy, to be written to VRAM
  // later, and holds it as unchanged; with none changed, nothing is done and no register is
  // read. FRAMEBUFFER_INVALIDATE: changes not flushed are lost ("it does not flush the cache"):
  // what earlier flushes left is written to VRAM and the buffers are no longer held. With no
  // change held, GL already holds what VRAM holds, and nothing is done (A126).
  bool flush(const pica::Gpu& gpu, uint32_t* stop) override;
  bool invalidate(const pica::Gpu& gpu, uint32_t* stop) override;

  // Before anything else reads (`write` false) or writes (`write` true) the physical range
  // [addr, addr + size) of VRAM: a DisplayTransfer's source or destination, a MEMORY record of a
  // recording, later a texture. Writes back what a flush left in the buffers held, when one of
  // them lies in the range; before a write there, the buffers are also no longer held, so that
  // the next bind loads what was written. Returns false, changing nothing, when `write` meets a
  // held buffer while draws are not flushed (the game never does, A126), or when GL fails.
  bool sync(uint32_t addr, uint32_t size, bool write);

  // The end of a replay: writes back everything a flush left. False when GL fails.
  bool finish();

  // `watcher` (not owned, or nullptr) is told of every write back to VRAM, after it is done.
  void watch(Watcher* watcher) { watcher_ = watcher; }

 private:
  uint32_t moved(const pica::Framebuffer& fb) const;
  bool write_back();
  uint8_t* vram_;
  pica::Framebuffer fb_ = {};
  // Of the colour buffer [0] and the depth and stencil buffer [1]: changed by a draw since the
  // last flush; flushed into its copy, and those bytes not yet written to VRAM.
  bool held_ = false, changed_[2] = {}, unwritten_[2] = {};
  // The buffers draws go to (fbo_, colour_, depth_) and their flushed copies.
  uint32_t fbo_ = 0, colour_ = 0, depth_ = 0, width_ = 0, height_ = 0;
  uint32_t flushed_fbo_ = 0, flushed_[2] = {};
  Watcher* watcher_ = nullptr;
};

}  // namespace targets
