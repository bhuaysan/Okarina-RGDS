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

// The lights a fragment's primary colour adds a diffuse term for, at most kMaxLights (the
// permutation's eight): lighting_primary() fills `light[2k]` with light k's unit light vector
// (x, y, z, 0) and `light[2k + 1]` with its diffuse colour (R, G, B in 0..1, then 1.0, the mark
// of a light in use), in LIGHT_PERMUTATION's order, the lights with a diffuse colour of 0 left
// out; after the last, `light[2k + 1][3]` is 0. In the GLSL `uniform vec4 pica_light[16]`
// (combiner_glsl()).
constexpr uint32_t kMaxLights = 8;

// Whether the lighting registers select only what runtime/pica implements of the fragment
// primary colour: the global ambient colour plus, per enabled light, its ambient colour and,
// for a directional light, its diffuse colour times the one-sided diffuse factor
// (lighting_fragment()); nothing else that could change it enabled. Returns kNumRegs, else the
// register to stop at with `*why` its reason (a static string, put after the register's name in
// the STOP line), or nullptr for a bit or value the pages do not list. Called only for a draw
// with lighting on whose combiner reads source 1.
uint32_t lighting_check(const Gpu& gpu, const char** why);

// The parts of the fragment primary colour (combiner source 1) of a draw lighting_check() let
// through that are the same for every fragment: into `ambient` R, G, B, A in 0..1, each of R, G,
// B the sum of LIGHTING_AMBIENT's and every enabled light's AMBIENT channel (8 bits each, 0xFF =
// 1.0), clamped to 1.0, A 1.0; into `light` the lights with a diffuse term (kMaxLights above).
void lighting_primary(const Gpu& gpu, float ambient[4], float light[2 * kMaxLights][4]);

// One fragment's primary colour from lighting_primary()'s `ambient` and `light` and the
// fragment's quaternion `quat` (x, y, z, w as the vertex outputs carry it, interpolated): R, G,
// B the ambient plus each light's diffuse colour times max(L . N, 0), clamped to 1.0; A 1.0. The
// reference evaluator of combiner_glsl()'s lighting.
void lighting_fragment(const float ambient[4], const float light[2 * kMaxLights][4],
                       const float quat[4], float out[4]);

// The normal of a quaternion (lighting_fragment(); the GLSL computes the same): `quat`
// normalized, then the image of the surface-local normal (0, 0, 1) under its rotation. A zero
// quaternion, which has no rotation, gives (0, 0, 0): every diffuse factor 0.
void lighting_normal(const float quat[4], float n[3]);

}  // namespace pica
