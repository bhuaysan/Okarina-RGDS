// The fragment lighting of a draw (ROADMAP item 136; D13, D16): what of its registers runtime/pica
// implements, and the register to stop at for the rest. No GL here.
//
// Pages: docs/reference/GPU_Internal Registers - 3dbrew.html ("Fragment lighting registers":
// GPUREG_LIGHTi_*, GPUREG_LIGHTING_AMBIENT, _NUM_LIGHTS, _CONFIG0, _CONFIG1, _ENABLE1,
// _LIGHT_PERMUTATION; GPUREG_LIGHTING_ENABLE0), 3DS GPU - gbatek.html ("Fragment Lighting
// registers", the same tables).
#pragma once

#include <stdint.h>

#include "pica.h"

namespace pica {

// Lighting on: GPUREG_LIGHTING_ENABLE0 (0x08F) "1 = enabled" and GPUREG_LIGHTING_ENABLE1
// (0x1C6) "set to ... 0 when it is enabled", both exactly (3dbrew). Lighting off is 0 and 1
// (combiner.cpp, ledger A291); any other pair is neither.
bool lighting_on(const Gpu& gpu);

// The first light register of light `id` (0-7): SPECULAR0, SPECULAR1, DIFFUSE, AMBIENT follow
// from it, CONFIG is +9 (GPUREG_LIGHTi_* at 0x140 + 0x10 * i, 3dbrew and gbatek).
constexpr uint32_t light_reg(uint32_t id) { return 0x140 + 0x10 * id; }

// Whether the lighting registers select only what runtime/pica implements of the fragment
// primary colour: every enabled light with a diffuse colour of 0 and nothing that could change
// a light's part beyond its ambient colour. Returns kNumRegs, else the register to stop at with
// `*why` its reason (a static string, put after the register's name in the STOP line). Called
// only for a draw with lighting on whose combiner reads source 1.
uint32_t lighting_check(const Gpu& gpu, const char** why);

// The fragment primary colour (combiner source 1) of a draw lighting_check() let through, as R,
// G, B, A in 0..1 into `out`: each of R, G, B the sum of LIGHTING_AMBIENT's and every enabled
// light's AMBIENT channel (8 bits each, 0xFF = 1.0), clamped to 1.0; A 1.0.
void lighting_primary(const Gpu& gpu, float out[4]);

}  // namespace pica
