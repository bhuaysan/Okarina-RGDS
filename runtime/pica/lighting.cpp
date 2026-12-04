// The fragment lighting of a draw (lighting.h).
#include "lighting.h"

namespace pica {
namespace {

// The bits of a colour register the pages list: "0-7 unsigned, Blue", "10-17 unsigned, Green",
// "20-27 unsigned, Red" (GPUREG_LIGHTi_AMBIENT, GPUREG_LIGHTING_AMBIENT, 3dbrew; gbatek marks
// 8-9, 18-19, 28-29 "UNKNOWN (maybe Blue MSBs?)").
constexpr uint32_t kColourBits = 0x0FF3FCFF;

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
//         unlisted bits 20-21, 26.
//   0x1C4 CONFIG1: for an enabled light, its shadow (bit id), spot light (8 + id) or distance
//         attenuation (24 + id) enabled ("0 = enabled, 1 = disabled"); a lookup table enabled
//         (16 D0, 17 D1, 19 FR, 20 RB, 21 RG, 22 RR); bit 18 other than "0x1"; bit 23 (unlisted).
//   0x1C0 LIGHTING_AMBIENT, LIGHTi_AMBIENT (of an enabled light): a bit outside kColourBits.
//   LIGHTi_DIFFUSE (of an enabled light): not 0. Its colour scales the diffuse term, which needs
//         the normal (the quaternion) and the light vector: not implemented.
//   LIGHTi_CONFIG (of an enabled light): bit 1 "Two side diffuse", 2-3 "Use geometric factor
//         0/1", any bit above 3 (unlisted). Bit 0, the light type, is let through: it decides
//         only where the light vector points (position or direction), which no part let
//         through here reads.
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
  if ((c0 >> 8 & 0xF) != 4 || (c0 >> 31) != 1 || (c0 & 0x04300002u) != 0 || env == 7 || env > 8)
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
  if ((c1 & 0x007B0000u) != 0x007B0000u) {
    *why = "enables a lookup table: not implemented";
    return 0x1C4;
  }
  if ((c1 & 0x00040000u) == 0 || (c1 & 0x00800000u) != 0) return 0x1C4;
  if ((g.reg(0x1C0) & ~kColourBits) != 0) return 0x1C0;
  for (uint32_t id = 0; id < 8; ++id) {
    if ((ids >> id & 1) == 0) continue;
    const uint32_t b = light_reg(id);
    if (g.reg(b + 2) != 0) {
      *why = "is not 0: diffuse lighting not implemented";
      return b + 2;
    }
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
  }
  *why = nullptr;
  return kNumRegs;
}

}  // namespace pica
