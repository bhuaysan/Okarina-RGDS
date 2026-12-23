#pragma once
#include "pipeline.h"
#include "native.h"

namespace boss {
extern ReplayBuffers *buffers;
extern bool split_gpu, dual;
#ifdef PLUS_VULKAN
const char *copy_colour(uint8_t *vram, uint32_t src, uint32_t bytes,
                        uint32_t dst, uint32_t out_bytes, bool gaps);
#endif
void display_transfer(const pica::Transfer &t, uint32_t src,
                      const uint8_t *dst);
void gpu_draw(unsigned height);
void gpu_boundary(unsigned height, bool after_copy);
uint32_t transfer(uint32_t address, uint32_t texture, uint32_t width,
                  uint32_t height);
void draw(const pica::Gpu &gpu, const pica::Draw &d,
          const pica::Framebuffer &fb, const uint8_t *vram,
          const uint8_t *linear, targets::Targets &targets, vshader::Cache &vs,
          fshader::Cache &fs, hud::Classifier &hud, const uint32_t *depth,
          const uint32_t *factors, const uint32_t *eq);
} // namespace boss
