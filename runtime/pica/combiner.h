// The texture combiner of a draw (card 072-a; S12 card 10; ROADMAP D13, D16): its six stages
// decoded from the registers, translated into a GLSL ES 3.00 fragment shader, and run on the CPU
// by a reference evaluator, which the tests compare the GLSL with. Also the fragment operations
// a draw may pass with what is implemented. No GL here.
//
// Pages: docs/reference/GPU_Internal Registers - 3dbrew.html (GPUREG_TEXENVi_SOURCE, _OPERAND,
// _COMBINER, _COLOR, _SCALE, GPUREG_TEXENV_UPDATE_BUFFER, the framebuffer registers), 3DS GPU -
// gbatek.html (the same tables), and for the arithmetic of the combine modes, which neither page
// gives, glTexEnv - Khronos (OpenGL ES 1.1).html (ledger A140).
#pragma once

#include <stdint.h>

#include "pica.h"
#include "vsh.h"

namespace pica {

// The source values of GPUREG_TEXENVi_SOURCE that runtime/pica implements: primary colour,
// textures 0-2, the stage's constant, the previous stage's result.
enum : uint8_t {
  kSrcPrimary = 0,
  kSrcTexture0 = 3,
  kSrcTexture1 = 4,
  kSrcTexture2 = 5,
  kSrcConstant = 14,
  kSrcPrevious = 15,
};
// The bits of Combiner::sources that are a texture unit's.
constexpr uint32_t kTextureSources = 1u << kSrcTexture0 | 1u << kSrcTexture1 | 1u << kSrcTexture2;

// One stage, [0] its RGB half and [1] its alpha half, as the registers hold them: three sources,
// three operands, the combine mode, the scale (1, 2 or 4).
struct TevStage {
  uint8_t src[2][3], op[2][3], combine[2], scale[2];
};
struct Combiner {
  TevStage stage[6];
  uint32_t sources;       // bit N: some stage's combine reads source value N
  float constant[6][4];   // GPUREG_TEXENVi_COLOR as R, G, B, A in 0..1
  bool fog;               // the fog follows the stages (fog.h; false here, set by the caller)
};

// The first register of stage i's five (SOURCE, OPERAND, COMBINER, COLOR, SCALE follow it).
constexpr uint32_t texenv_reg(uint32_t i) { return i < 4 ? 0x0C0 + 8 * i : 0x0F0 + 8 * (i - 4); }

// Decodes the six stages into `c`. Returns kNumRegs when they select what runtime/pica
// implements, else the register of the first stage that selects anything else (ledger A141).
uint32_t combiner_config(const Gpu& gpu, Combiner* c);

// The fragment shader of `c` as GLSL ES 3.00 source, into `*source` (malloc'd, the caller frees
// it; nullptr on a stop): the primary colour from the outputs of `v` that carry the colour
// semantics (`in vec4 pica_o<k>`, as vsh_glsl() writes them), the constants as `uniform vec4
// pica_const[6]`, the result to `out vec4 pica_colour`. A texture source N calls `vec4
// pica_texture<N>()`, which `textures` must define (GLSL text put before main(); the texture
// units' card supplies it); nullptr when `c` reads no texture. With `c.fog` the result goes
// through fog_glsl()'s pica_fog() (card 076). Returns kNumRegs, or SH_OUTMAP_O0
// (0x050) when a stage reads the primary colour and `v` does not map all four of its components.
uint32_t combiner_glsl(const Combiner& c, const VshConfig& v, const char* textures,
                       char** source);

// The same stages on one fragment: `primary` the colour as the vertices give it (clamped here
// like the GLSL), `texel[N]` texture N's colour, all in 0..1; the result in `out`.
void combiner_run(const Combiner& c, const float primary[4], const float texel[3][4],
                  float out[4]);

// The fragment operations and fragment-stage features beyond the combiner: kNumRegs when the
// registers select only what a draw can do now, else the register to stop at (ledger A142).
uint32_t fragment_ops(const Gpu& gpu);

}  // namespace pica
