// The replay's renderer (cards 068-c, 070-b; S12 cards 6, 7; ROADMAP D13, D15, D16): what a
// DRAWELEMENTS (pica::Draw) becomes in GL up to its fragment stage. The draw's 16-bit indices
// and the vertices they name are fetched from the replay's memory into GL buffers, each
// attribute is bound to the shader input register it feeds (an array, or its fixed value), the
// colour and depth buffers are bound (targets.h), the viewport, culling, depth test and write
// masks are set, and the vertex shader is translated and compiled (vshader.h). Then the draw
// stops by name at its fragment stage, which has no implementation yet (S12 cards 9-12).
#pragma once

#include <stdint.h>

#include "pica.h"
#include "targets.h"
#include "vshader.h"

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
  // Everything above, then false with *stop = TEXUNIT_CONFIG (0x080) when a texture unit is
  // enabled, else TEXENV0_SOURCE (0x0C0); or false with the register whose memory is outside
  // VRAM and FCRAM (INDEXBUFFER_CONFIG, ATTRIBBUFFERi_OFFSET), the one Targets::bind or
  // pica::vsh_config() names, the vertex shader's stop (vshader::Cache::get), or
  // VSH_ATTRIBUTES_PERMUTATION_LOW (0x2BB) when the program reads an input register no attribute
  // feeds. The GL objects (vao(), index_buffer(), vertex_buffer(b)) keep what the last draw put
  // there; shaders() holds the compiled vertex shaders.
  bool draw(const pica::Gpu& gpu, const pica::Draw& d, uint32_t* stop) override;

  uint32_t vao() const { return vao_; }
  uint32_t index_buffer() const { return ibo_; }
  uint32_t vertex_buffer(uint32_t b) const { return vbo_[b]; }
  const vshader::Cache& shaders() const { return shaders_; }

 private:
  const uint8_t* at(uint32_t addr, uint64_t size) const;
  targets::Targets& targets_;
  const uint8_t* vram_;
  const uint8_t* fcram_;
  uint32_t vao_ = 0, ibo_ = 0, vbo_[12] = {};
  vshader::Cache shaders_;
};

}  // namespace pipeline
