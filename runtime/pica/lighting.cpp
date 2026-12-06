// The fragment lighting of a draw (lighting.h).
#include "lighting.h"

#include <math.h>
#include <string.h>

namespace pica {
namespace {

// The bits of a colour register the pages list: "0-7 unsigned, Blue", "10-17 unsigned, Green",
// "20-27 unsigned, Red" (GPUREG_LIGHTi_AMBIENT, GPUREG_LIGHTING_AMBIENT, 3dbrew; gbatek marks
// 8-9, 18-19, 28-29 "UNKNOWN (maybe Blue MSBs?)").
constexpr uint32_t kColourBits = 0x0FF3FCFF;

// A float1.5.10 value in bits 0-15 (GPUREG_LIGHTi_XY, _Z: "float1.5.10, X coordinate", 3dbrew;
// gbatek "Data Types": "floatX.Y.Z ... X sign bits, Y exponent bits, and Z mantissa bits") as a
// float: sign bit 15, exponent bits 10-14, mantissa bits 0-9. ASSUMPTION: the exponent is biased
// by 15 (IEEE binary16's), and exponent 0 is a zero of that sign, mantissa dropped (as f24()
// reads float24); flips if a light vector the game writes reads as other than a unit vector
// with it (the file list's directional lights write 0x389E, 0.5771 here, in each component of
// their vectors). Only a directional light's direction counts (lighting_primary()), and a bias
// common to the three components cancels in it. Exponent 31 is not read: lighting_check()
// stops at it.
float f16(uint32_t v) {
  const uint32_t e = v >> 10 & 0x1F;
  const float m = e == 0 ? 0.0f : ldexpf(1.0f + float(v & 0x3FF) / 1024.0f, int(e) - 15);
  return (v & 0x8000) != 0 ? -m : m;
}
bool f16_finite(uint32_t v) { return (v >> 10 & 0x1F) != 0x1F; }

// Light `id`'s vector into `v`: LIGHTi_XY bits 0-15 X, 16-31 Y; LIGHTi_Z bits 0-15 Z.
void light_vector(const Gpu& g, uint32_t id, float v[3]) {
  const uint32_t b = light_reg(id);
  v[0] = f16(g.reg(b + 4) & 0xFFFF);
  v[1] = f16(g.reg(b + 4) >> 16);
  v[2] = f16(g.reg(b + 5) & 0xFFFF);
}

}  // namespace

bool lighting_on(const Gpu& g) { return g.reg(0x08F) == 1 && g.reg(0x1C6) == 0; }

// What stops, register by register (3dbrew "Fragment lighting registers"; gbatek the same):
//   0x1C2 NUM_LIGHTS: "0-2 Number of active lights - 1"; another bit.
//   0x1D9 LIGHT_PERMUTATION: "ID of the 1st ... 8th enabled light" in bits 4k..4k+2; for the
//         enabled lights, bit 4k+3, or one ID named twice (what a light counted twice does is on
//         no page).
//   0x1C3 CONFIG0: shadow (bit 0 "Shadow factor enabled", 16-19 the shadow attenuation's uses,
//         24-25 "Shadow map texture unit"), fresnel (2-3 "Fresnel selector" other than 0
//         "None"), bump (22-23 "Bump map texture unit", 28-29 "Bump mode", 30 "Recalculate bump
//         vectors"), 27 "Clamp highlights"; bits 8-11 other than "0x4", bit 31 other than "0x1",
//         4-7 "Light environment configuration" other than the values listed (0-6, 8), and the
//         unlisted bits 1, 12-15, 20-21, 26.
//   0x1C4 CONFIG1: for an enabled light, its shadow (bit id), spot light (8 + id) or distance
//         attenuation (24 + id) enabled ("0 = enabled, 1 = disabled"); a lookup table other than
//         D0 enabled (17 D1, 19 FR, 20 RB, 21 RG, 22 RR; D0, bit 16, below); bit 18 other than
//         "0x1"; bit 23 (unlisted).
//   0x1C0 LIGHTING_AMBIENT, and of an enabled light LIGHTi_DIFFUSE and LIGHTi_AMBIENT: a bit
//         outside kColourBits.
//   LIGHTi_CONFIG (of an enabled light): bit 1 "Two side diffuse", 2-3 "Use geometric factor
//         0/1", any bit above 3 (unlisted).
//   Of an enabled light whose diffuse colour is not 0, which adds a diffuse term
//   (lighting_fragment()): LIGHTi_CONFIG bit 0 "0 = positional light" (its light vector depends
//   on the fragment's position: not implemented); LIGHTi_XY or _Z with a component of exponent
//   31 (an infinity or NaN), all three components zero (no direction), or LIGHTi_Z bits 16-31
//   (unlisted: 3dbrew lists 0-15); register 0x1D4 other than 1 (below).
// The light type of a light whose diffuse colour is 0 is let through: it decides only where the
// light vector points, which no part of that light's colour then reads.
//
// D0, the "Term 0 distribution component D0 LUT" (CONFIG1 bit 16), is let through enabled: it is
// a factor of the specular0 term ("Blinn-Phong ... LutD0 ... Contents: x^s", "s is the
// specularity factor", GPU_Fragment Lighting - 3dbrew.html; GPUREG_LIGHTi_SPECULAR0 "the
// specular0 color"), and no specular term is part of the primary colour. ASSUMPTION: the
// primary colour is the global ambient plus each light's ambient and diffuse term only, the
// specular terms (the SPECULARi colours, D0, D1, the reflection tables) making the secondary
// colour, the OpenGL-style split that LIGHTING_AMBIENT's "material_emission +
// material_ambient*scene_ambient" (3dbrew) follows; the page gives the two equations only by
// reference (the Kazakov and Ohbuchi paper, not saved). Flips if a reference frame shows a
// highlight on a draw whose combiner reads source 1 only. The game's file list sets SPECULAR0
// white (0x0FF3FCFF) with D0 disabled on five draws that read source 1 only: in the primary
// colour, with a disabled table reading 1.0 as an unavailable one does ("its value will always
// read a constant 1.0", CONFIG0, 3dbrew), those draws would all be white.
//
// Register 0x1D4 is on no page with a name (gbatek lists it among the undocumented registers:
// "R/W=0FFFFF03h", "0-1 UNKNOWN", "8-31 UNKNOWN"). The game writes 1 there once, at frame 0, and
// it is 1 at every lit draw of the 100 % save's file list. ASSUMPTION: 0x1D4 = 1 leaves the
// diffuse term as lighting_fragment() computes it; flips if a reference frame of such a draw
// shows otherwise. Another value stops at it.
uint32_t lighting_check(const Gpu& g, const char** why) {
  static const char kUnlisted[] = "has a bit or value the pages do not list";
  const uint32_t num = g.reg(0x1C2);
  *why = kUnlisted;
  if ((num & ~7u) != 0) return 0x1C2;
  const uint32_t count = num + 1, perm = g.reg(0x1D9);
  uint32_t ids = 0;  // bit n: light n enabled
  for (uint32_t k = 0; k < count; ++k) {
    const uint32_t id = perm >> (4 * k) & 7;
    if ((perm >> (4 * k + 3) & 1) != 0) return 0x1D9;
    if ((ids >> id & 1) != 0) {
      *why = "names a light twice";
      return 0x1D9;
    }
    ids |= 1u << id;
  }
  const uint32_t c0 = g.reg(0x1C3);
  if ((c0 & 1u) != 0 || (c0 & 0x000F0000u) != 0 || (c0 & 0x03000000u) != 0) {
    *why = "enables shadow: not implemented";
    return 0x1C3;
  }
  if ((c0 & 0xCu) != 0) {
    *why = "selects fresnel: not implemented";
    return 0x1C3;
  }
  if ((c0 & 0x70C00000u) != 0) {
    *why = "enables bump mapping: not implemented";
    return 0x1C3;
  }
  if ((c0 & 0x08000000u) != 0) {
    *why = "clamps highlights: not implemented";
    return 0x1C3;
  }
  const uint32_t env = c0 >> 4 & 0xF;
  if ((c0 >> 8 & 0xF) != 4 || (c0 >> 31) != 1 || (c0 & 0x0430F002u) != 0 || env == 7 || env > 8)
    return 0x1C3;
  const uint32_t c1 = g.reg(0x1C4);
  if ((c1 & ids) != ids) {
    *why = "enables a light's shadow: not implemented";
    return 0x1C4;
  }
  if ((c1 >> 8 & ids) != ids) {
    *why = "enables a spot light: not implemented";
    return 0x1C4;
  }
  if ((c1 >> 24 & ids) != ids) {
    *why = "enables distance attenuation: not implemented";
    return 0x1C4;
  }
  if ((c1 & 0x007A0000u) != 0x007A0000u) {
    *why = "enables a lookup table: not implemented";
    return 0x1C4;
  }
  if ((c1 & 0x00040000u) == 0 || (c1 & 0x00800000u) != 0) return 0x1C4;
  if ((g.reg(0x1C0) & ~kColourBits) != 0) return 0x1C0;
  for (uint32_t id = 0; id < 8; ++id) {
    if ((ids >> id & 1) == 0) continue;
    const uint32_t b = light_reg(id);
    const uint32_t diffuse = g.reg(b + 2);
    if ((diffuse & ~kColourBits) != 0) return b + 2;
    if ((g.reg(b + 3) & ~kColourBits) != 0) return b + 3;
    const uint32_t cfg = g.reg(b + 9);
    if ((cfg & 2u) != 0) {
      *why = "selects two-sided diffuse: not implemented";
      return b + 9;
    }
    if ((cfg & 0xCu) != 0) {
      *why = "uses a geometric factor: not implemented";
      return b + 9;
    }
    if ((cfg & ~0xFu) != 0) return b + 9;
    if (diffuse == 0) continue;
    if ((cfg & 1u) == 0) {
      *why = "is a positional light with a diffuse colour: not implemented";
      return b + 9;
    }
    const uint32_t xy = g.reg(b + 4), z = g.reg(b + 5);
    if ((z & ~0xFFFFu) != 0) return b + 5;
    if (!f16_finite(xy & 0xFFFF) || !f16_finite(xy >> 16)) {
      *why = "has an infinite or NaN component";
      return b + 4;
    }
    if (!f16_finite(z)) {
      *why = "has an infinite or NaN component";
      return b + 5;
    }
    float v[3];
    light_vector(g, id, v);
    if (v[0] == 0 && v[1] == 0 && v[2] == 0) {
      *why = "is the zero vector: a directional light without a direction";
      return b + 4;
    }
    if (g.reg(0x1D4) != 1) return 0x1D4;
  }
  *why = nullptr;
  return kNumRegs;
}

// 3dbrew, GPUREG_LIGHTING_AMBIENT: "the initial value of the fragment primary color before the
// partial colors that correspond to each enabled light are added". A light's partial colour is
// its ambient colour plus its diffuse term (lighting_fragment()); its other terms each carry a
// factor lighting_check() has made 0 or left out (shadow, spot light, distance attenuation and
// every table but D0 disabled; D0 and the specular colours only in the secondary colour).
// ASSUMPTION: the sum saturates per channel at 1.0 (0xFF) rather than wrapping; flips if the
// Azahar reference of the hut (scene 58, entrance 781, ROADMAP item 136), whose two lights'
// ambients overflow in G and B, shows another colour.
// ASSUMPTION: the primary colour's alpha is 1.0 with the fresnel selector 0 ("None": no
// lighting output is written to an alpha, CONFIG0); flips if that reference shows a draw whose
// alpha reads source 1 with another alpha.
// Each channel's value is n / 255 for the 8-bit n, as the combiner's other 8-bit colours
// (GPUREG_TEXENVi_COLOR, combiner_config()). The ambients' sum is clamped here and
// lighting_fragment() clamps again after adding the diffuse terms, none negative: the result is
// the clamp of the whole sum.
//
// The light vector L of a directional light: GPUREG_LIGHTi_XY, _Z "represent the light position
// (for a positional light) or the light direction vector (for a directional light)" (3dbrew);
// "The light vector L, which points from X to the light source" (GPU_Fragment Lighting -
// 3dbrew.html). ASSUMPTION: a directional light's register vector points towards the light, as
// a position far out along it would, and L is that vector normalized (gbatek asks "does the
// direction vector need to be normalized?"; the game writes unit vectors, which either reading
// leaves as they are); flips if a reference frame of the file list shows its models lit from
// the side opposite: there light 0, the warm one (diffuse R 0x7F, G 0x79, B 0x72 on most draws),
// is at (1, 1, 1) in eye space (right, up, towards the viewer) and light 1, a dim blue (R 0,
// G 0x19, B 0x26), at (-1, -1, -1).
void lighting_primary(const Gpu& g, float ambient[4], float light[2 * kMaxLights][4]) {
  uint32_t sum[3];
  const uint32_t global = g.reg(0x1C0);
  for (uint32_t k = 0; k < 3; ++k) sum[k] = global >> (20 - 10 * k) & 0xFF;  // R, G, B
  const uint32_t count = (g.reg(0x1C2) & 7) + 1, perm = g.reg(0x1D9);
  memset(light, 0, sizeof(float) * 8 * kMaxLights);
  uint32_t used = 0;
  for (uint32_t n = 0; n < count; ++n) {
    const uint32_t id = perm >> (4 * n) & 7;
    const uint32_t amb = g.reg(light_reg(id) + 3), diffuse = g.reg(light_reg(id) + 2);
    for (uint32_t k = 0; k < 3; ++k) sum[k] += amb >> (20 - 10 * k) & 0xFF;
    if (diffuse == 0) continue;
    float v[3];
    light_vector(g, id, v);
    const float len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    float* l = light[2 * used];
    float* d = light[2 * used + 1];
    for (uint32_t k = 0; k < 3; ++k) {
      l[k] = v[k] / len;
      d[k] = float(diffuse >> (20 - 10 * k) & 0xFF) / 255.0f;
    }
    d[3] = 1.0f;
    ++used;
  }
  for (uint32_t k = 0; k < 3; ++k) ambient[k] = float(sum[k] < 0xFF ? sum[k] : 0xFF) / 255.0f;
  ambient[3] = 1.0f;
}

// "Quaternions describe a transformation from surface-local space to eye space. In
// surface-local space, by definition (and up to permutation) the normal vector is (0,0,1)"
// (GPU_Fragment Lighting - 3dbrew.html). With q = (x, y, z, w), w the real part, the rotation
// q v q* takes (0, 0, 1) to (2(xz + yw), 2(yz - xw), z^2 + w^2 - x^2 - y^2) for a unit q. The
// game's vertex program for its lit draws (CmbVShader.shbin, the branch on b10) writes, for the
// eye-space unit normal n, q = (n.x / 2s, n.y / 2s, s, 0) with s = sqrt((1 + n.z) / 2), and
// (1, 0, 0, 0) where 1 + n.z <= 0: the formula gives n back from both, so the component order
// and every term without w are the game's. ASSUMPTION: the terms in w have the signs of q v q*
// (the page's local-to-eye reading), not those of q* v q; flips if a draw writes a quaternion
// with w other than 0 and a reference frame shows its lighting mirrored (the game's program
// writes w = 0, where the two agree).
// The fragment's quaternion: "It is unknown how quaternions are interpolated on the PICA200. The
// architecture suggests that plain linear interpolation is used, but there are also more
// sophisticated algorithms like Slerp and Nlerp" (same page). ASSUMPTION: each component is
// interpolated as the other vertex outputs are (GL's perspective-correct interpolation of a
// varying), then the quaternion is normalized (Nlerp); flips if a reference frame of a large lit
// triangle shows the brightness Slerp would give instead.
void lighting_normal(const float quat[4], float n[3]) {
  const float l = quat[0] * quat[0] + quat[1] * quat[1] + quat[2] * quat[2] + quat[3] * quat[3];
  const float r = l > 0 ? 1.0f / sqrtf(l) : 0.0f;
  const float x = quat[0] * r, y = quat[1] * r, z = quat[2] * r, w = quat[3] * r;
  n[0] = 2 * (x * z + y * w);
  n[1] = 2 * (y * z - x * w);
  n[2] = z * z + w * w - x * x - y * y;
}

// A light's diffuse term: its diffuse colour times L . N ("the dot product of L and N determined
// the intensity of a lighting type called diffuse lighting", GPU_Fragment Lighting -
// 3dbrew.html), 0 where that is below 0 (N facing away from the light) for a light with "Two
// side diffuse (0 = one side ...)" (GPUREG_LIGHTi_CONFIG; two-sided stops, lighting_check()).
void lighting_fragment(const float ambient[4], const float light[2 * kMaxLights][4],
                       const float quat[4], float out[4]) {
  float n[3];
  lighting_normal(quat, n);
  float c[3] = {ambient[0], ambient[1], ambient[2]};
  for (uint32_t i = 0; i < kMaxLights && light[2 * i + 1][3] != 0; ++i) {
    const float* l = light[2 * i];
    const float dot = l[0] * n[0] + l[1] * n[1] + l[2] * n[2];
    const float f = dot > 0 ? dot : 0;
    for (uint32_t k = 0; k < 3; ++k) c[k] += light[2 * i + 1][k] * f;
  }
  for (uint32_t k = 0; k < 3; ++k) out[k] = c[k] < 1 ? c[k] : 1;
  out[3] = 1.0f;
}

}  // namespace pica
