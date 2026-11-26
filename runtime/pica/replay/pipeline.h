// The replay's renderer (card 068-c, S12 card 6; ROADMAP D13, D15, D16): what a DRAWELEMENTS
// (pica::Draw) becomes in GL before its vertex shader runs. The draw's 16-bit indices and the
// vertices they name are fetched from the replay's memory into GL buffers, each attribute is
// bound to the shader input register it feeds (an array, or its fixed value), the colour and
// depth buffers are bound (targets.h), and the viewport, culling, depth test and write masks
// are set. Then the draw stops by name at its vertex shader, which has no translation yet
// (S12 card 7): "pica: STOP vertex shader frame <n>".
#pragma once

#include <stdint.h>

#include "pica.h"
#include "targets.h"

namespace pipeline {

class Pipeline final : public pica::Renderer {
 public:
  // `vram`: pica::kVramBytes bytes from physical pica::kVramPhysical; `fcram`: kFcramBytes from
  // physical kFcramPhysical (the replay's linear heap). Needs a current GLES 3.2 context.
  static constexpr uint32_t kFcramPhysical = 0x20000000, kFcramBytes = 0x08000000;
  Pipeline(targets::Targets& targets, const uint8_t* vram, const uint8_t* fcram)
      : targets_(targets), vram_(vram), fcram_(fcram) {}
  Pipeline(const Pipeline&) = delete;
  Pipeline& operator=(const Pipeline&) = delete;
  ~Pipeline();

  bool flush(const pica::Gpu& gpu, uint32_t* stop) override { return targets_.flush(gpu, stop); }
  bool invalidate(const pica::Gpu& gpu, uint32_t* stop) override {
    return targets_.invalidate(gpu, stop);
  }
  // Everything above, then false with *stop = pica::kVertexShader; or false with the register
  // whose memory is outside VRAM and FCRAM (INDEXBUFFER_CONFIG, ATTRIBBUFFERi_OFFSET), or the
  // one Targets::bind names. The GL objects (vao(), index_buffer(), vertex_buffer(b)) keep what
  // the last draw put there.
  bool draw(const pica::Gpu& gpu, const pica::Draw& d, uint32_t* stop) override;

  uint32_t vao() const { return vao_; }
  uint32_t index_buffer() const { return ibo_; }
  uint32_t vertex_buffer(uint32_t b) const { return vbo_[b]; }

 private:
  const uint8_t* at(uint32_t addr, uint64_t size) const;
  targets::Targets& targets_;
  const uint8_t* vram_;
  const uint8_t* fcram_;
  uint32_t vao_ = 0, ibo_ = 0, vbo_[12] = {};
};

}  // namespace pipeline
