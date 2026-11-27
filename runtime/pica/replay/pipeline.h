// The replay's renderer (cards 068-c, 070-b, 072-b; S12 cards 6, 7, 10; ROADMAP D13, D15, D16):
// what a DRAWELEMENTS (pica::Draw) becomes in GL. The draw's 16-bit indices and the vertices
// they name are fetched from the replay's memory into GL buffers, each attribute is bound to the
// shader input register it feeds (an array, or its fixed value), the colour and depth buffers
// are bound (targets.h), the viewport, culling, depth test and write masks are set, the vertex
// shader is translated and compiled (vshader.h), the combiner is translated and linked with it
// (fshader.h) and with the texture units' sampling (textures.h, card 074-b), with the alpha test
// and the fog after it (cards 075, 076, fog.h), the blend set (card 075), and the triangles are
// drawn into the colour and depth buffers. What the fragment stage has no implementation for yet
// stops by name: gas, and the blends and tests fragment_ops() refuses.
#pragma once

#include <stdint.h>

#include "fshader.h"
#include "pica.h"
#include "targets.h"
#include "textures.h"
#include "vshader.h"

namespace pipeline {

class Pipeline final : public pica::Renderer {
 public:
  // `vram`: pica::kVramBytes bytes from physical pica::kVramPhysical; `fcram`: kFcramBytes from
  // physical kFcramPhysical (the replay's linear heap). Needs a current GLES 3.2 context.
  static constexpr uint32_t kFcramPhysical = targets::kFcramPhysical, kFcramBytes = targets::kFcramBytes;
  // The targets tell the texture cache of their writes to VRAM (textures.h).
  Pipeline(targets::Targets& targets, const uint8_t* vram, const uint8_t* fcram)
      : targets_(targets), vram_(vram), fcram_(fcram) {
    targets_.watch(&textures_);
  }
  Pipeline(const Pipeline&) = delete;
  Pipeline& operator=(const Pipeline&) = delete;
  ~Pipeline();

  bool flush(const pica::Gpu& gpu, uint32_t* stop) override { return targets_.flush(gpu, stop); }
  bool invalidate(const pica::Gpu& gpu, uint32_t* stop) override {
    return targets_.invalidate(gpu, stop);
  }
  // Everything above, and true when the draw was drawn, or when its alpha test is Never and
  // pica::fragment_ops() passes (it changes no pixel: not drawn, no texture unit read). Else false with the register whose
  // memory is outside VRAM and FCRAM (INDEXBUFFER_CONFIG, ATTRIBBUFFERi_OFFSET), the one
  // Targets::bind or pica::vsh_config() names, the vertex shader's stop (vshader::Cache::get),
  // VSH_ATTRIBUTES_PERMUTATION_LOW (0x2BB) when the program reads an input register no attribute
  // feeds, the one pica::combiner_config() names, for a texture unit a stage reads the one
  // pica::texunit_config() names, SH_OUTMAP_O0 (0x050) when its coordinates are not mapped, its
  // ADDR1 when its levels are not all in VRAM or FCRAM or their data is refused
  // (textures::Cache::bind), the one pica::fragment_ops() names, the combiner translation's stop
  // (fshader::Cache::get), or FRAMEBUFFER_FLUSH (0x111) when GL fails. The GL objects (vao(),
  // index_buffer(), vertex_buffer(b)) keep what the last draw put there; shaders() holds the
  // compiled vertex shaders, programs() the linked programs.
  bool draw(const pica::Gpu& gpu, const pica::Draw& d, uint32_t* stop) override;

  uint32_t vao() const { return vao_; }
  uint32_t index_buffer() const { return ibo_; }
  uint32_t vertex_buffer(uint32_t b) const { return vbo_[b]; }
  const vshader::Cache& shaders() const { return shaders_; }
  const fshader::Cache& programs() const { return programs_; }
  const textures::Cache& textures() const { return textures_; }

  // Physical [addr, addr + size) of VRAM or FCRAM was written by something other than the
  // targets (a MEMORY record, a DisplayTransfer): the textures made from it are dropped.
  void written(uint32_t addr, uint32_t size) { textures_.written(addr, size); }

 private:
  const uint8_t* at(uint32_t addr, uint64_t size) const;
  targets::Targets& targets_;
  const uint8_t* vram_;
  const uint8_t* fcram_;
  uint32_t vao_ = 0, ibo_ = 0, vbo_[12] = {};
  vshader::Cache shaders_;
  fshader::Cache programs_;
  textures::Cache textures_;
};

}  // namespace pipeline
