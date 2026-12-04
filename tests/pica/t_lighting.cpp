// The fragment lighting's registers (runtime/pica/lighting.h, ROADMAP item 136) on values we
// wrote: with lighting on, a combiner that reads source 1 (the fragment primary colour) is let
// through only when lighting_check() finds every enabled light with a diffuse colour of 0 and
// nothing else enabled; each other setting stops at its register with its reason; a read of
// source 2 (the secondary colour) stops at its stage. Let through, source 1 is the sum of the
// global and the enabled lights' ambient colours, clamped, alpha 1 (lighting_primary()), in
// combiner_config()'s Combiner and in combiner_run(). The base setup is a draw of the game's
// kind (two directional lights, ambient only, every lookup table off), not the game's values.
#include "combiner.h"
#include "lighting.h"
#include "pica_test.h"

namespace {

void set(pica::Gpu& g, uint32_t id, uint32_t value) {
  const uint32_t w[] = {value, hdr(id, 0xF, 0, false)};
  g.submit(w, 2);
}

constexpr uint32_t kConfig0 = 0x80000400;  // CONFIG0: "8-11 0x4", "31 0x1", nothing enabled
constexpr uint32_t kConfig1 = 0xFF7FFFFF;  // CONFIG1: every shadow, spot, table, attenuation off

// Lighting on, lights 2 and 5 enabled (NUM_LIGHTS 1, PERMUTATION 0x52), directional, one-sided,
// diffuse 0, ambient and specular0 set; stage 0 RGB Modulate(source 1, texture 0), alpha
// Modulate(primary, texture 0); stages 1-5 pass it on.
void base(pica::Gpu& g) {
  set(g, 0x08F, 1);
  set(g, 0x1C6, 0);
  set(g, 0x1C0, 0x01004010);
  set(g, 0x1C2, 1);
  set(g, 0x1D9, 0x52);
  set(g, 0x1C3, kConfig0);
  set(g, 0x1C4, kConfig1);
  for (uint32_t id = 0; id < 8; ++id) {
    set(g, pica::light_reg(id), 0x0FF3FCFF);       // specular0 white
    set(g, pica::light_reg(id) + 3, 0x05A2208D);   // ambient
    set(g, pica::light_reg(id) + 9, 1);            // directional
  }
  const uint32_t stage0[5] = {0x0E300E31, 0, 0x00010001, 0, 0};
  for (uint32_t k = 0; k < 5; ++k) set(g, 0x0C0 + k, stage0[k]);
  for (uint32_t i = 1; i < 6; ++i) set(g, pica::texenv_reg(i), 0x0FFF0FFF);
}

// combiner_config()'s result for the base with one register changed (reg 0: none), its reason.
uint32_t judge(uint32_t reg, uint32_t value, const char** why) {
  pica::Gpu g;
  base(g);
  if (reg != 0) set(g, reg, value);
  CHECK(g.status().stop == pica::Stop::kNone);
  pica::Combiner c;
  const uint32_t got = pica::combiner_config(g, &c);
  *why = c.stop_why;
  return got;
}

}  // namespace

int main() {
  static const char kUnlisted[] = "has a bit or value the pages do not list";
  static const char kShadow[] = "enables shadow: not implemented";
  static const char kFresnel[] = "selects fresnel: not implemented";
  static const char kBump[] = "enables bump mapping: not implemented";
  static const char kClamp[] = "clamps highlights: not implemented";
  static const char kLightShadow[] = "enables a light's shadow: not implemented";
  static const char kSpot[] = "enables a spot light: not implemented";
  static const char kAtten[] = "enables distance attenuation: not implemented";
  static const char kLut[] = "enables a lookup table: not implemented";
  static const char kDiffuse[] = "is not 0: diffuse lighting not implemented";
  static const char kTwoSided[] = "selects two-sided diffuse: not implemented";
  static const char kGeometric[] = "uses a geometric factor: not implemented";
  static const char kTwice[] = "names a light twice";
  static const char* const kPrimary = nullptr;  // let through: no stop, no reason
  const uint32_t kL5 = pica::light_reg(5), kL2 = pica::light_reg(2), kL3 = pica::light_reg(3);
  const struct {
    uint32_t reg, value, want;  // want: the register stopped at
    const char* why;
  } cases[] = {
      {0, 0, pica::kNumRegs, kPrimary},                   // the base: let through
      {0x1C2, 0x9, 0x1C2, kUnlisted},                     // NUM_LIGHTS bit 3
      {0x1D9, 0x5A, 0x1D9, kUnlisted},                    // the 1st ID's bit 3
      {0x1D9, 0xD2, 0x1D9, kUnlisted},                    // the 2nd ID's bit 3
      {0x1D9, 0x852, pica::kNumRegs, kPrimary},           // a 3rd field, unused: not read
      {0x1D9, 0x22, 0x1D9, kTwice},                       // light 2 twice
      {0x1C3, kConfig0 | 1, 0x1C3, kShadow},              // shadow factor
      {0x1C3, kConfig0 | 1u << 16, 0x1C3, kShadow},       // shadow on the primary colour
      {0x1C3, kConfig0 | 1u << 19, 0x1C3, kShadow},       // shadow on the alpha
      {0x1C3, kConfig0 | 1u << 24, 0x1C3, kShadow},       // shadow map unit 1
      {0x1C3, kConfig0 | 1u << 2, 0x1C3, kFresnel},       // fresnel primary alpha
      {0x1C3, kConfig0 | 2u << 2, 0x1C3, kFresnel},       // fresnel secondary alpha
      {0x1C3, kConfig0 | 1u << 28, 0x1C3, kBump},         // bump mode 1
      {0x1C3, kConfig0 | 1u << 22, 0x1C3, kBump},         // bump map unit 1
      {0x1C3, kConfig0 | 1u << 30, 0x1C3, kBump},         // recalculate bump vectors off
      {0x1C3, kConfig0 | 1u << 27, 0x1C3, kClamp},        // clamp highlights
      {0x1C3, 0x80000500, 0x1C3, kUnlisted},              // bits 8-11 not 0x4
      {0x1C3, 0x00000400, 0x1C3, kUnlisted},              // bit 31 not 0x1
      {0x1C3, kConfig0 | 2, 0x1C3, kUnlisted},            // bit 1
      {0x1C3, kConfig0 | 1u << 12, 0x1C3, kUnlisted},    // bit 12
      {0x1C3, kConfig0 | 0xFu << 12, 0x1C3, kUnlisted},   // bits 12-15
      {0x1C3, kConfig0 | 1u << 20, 0x1C3, kUnlisted},     // bit 20
      {0x1C3, kConfig0 | 1u << 26, 0x1C3, kUnlisted},     // bit 26
      {0x1C3, kConfig0 | 7u << 4, 0x1C3, kUnlisted},      // configuration value 7
      {0x1C3, kConfig0 | 9u << 4, 0x1C3, kUnlisted},      // configuration value 9
      {0x1C3, kConfig0 | 8u << 4, pica::kNumRegs, kPrimary},  // "8 Configuration 7"
      {0x1C3, kConfig0 | 6u << 4, pica::kNumRegs, kPrimary},  // configuration 6
      {0x1C4, kConfig1 & ~(1u << 5), 0x1C4, kLightShadow},    // light 5's shadow
      {0x1C4, kConfig1 & ~(1u << 3), pica::kNumRegs, kPrimary},  // light 3's: not enabled
      {0x1C4, kConfig1 & ~(1u << 10), 0x1C4, kSpot},           // light 2's spot light
      {0x1C4, kConfig1 & ~(1u << 29), 0x1C4, kAtten},          // light 5's attenuation
      {0x1C4, kConfig1 & ~(1u << 16), 0x1C4, kLut},            // D0
      {0x1C4, kConfig1 & ~(1u << 17), 0x1C4, kLut},            // D1
      {0x1C4, kConfig1 & ~(1u << 19), 0x1C4, kLut},            // FR
      {0x1C4, kConfig1 & ~(1u << 20), 0x1C4, kLut},            // RB
      {0x1C4, kConfig1 & ~(1u << 21), 0x1C4, kLut},            // RG
      {0x1C4, kConfig1 & ~(1u << 22), 0x1C4, kLut},            // RR
      {0x1C4, kConfig1 & ~(1u << 18), 0x1C4, kUnlisted},       // bit 18 not "0x1"
      {0x1C4, kConfig1 | 1u << 23, 0x1C4, kUnlisted},          // bit 23
      {0x1C0, 0x01004010 | 1u << 8, 0x1C0, kUnlisted},         // LIGHTING_AMBIENT bit 8
      {0x1C0, 0x01004010 | 1u << 30, 0x1C0, kUnlisted},        // bit 30
      {kL5 + 2, 1, kL5 + 2, kDiffuse},                          // light 5's diffuse
      {kL2 + 2, 1u << 20, kL2 + 2, kDiffuse},                   // light 2's diffuse red
      {kL3 + 2, 0x0FF3FCFF, pica::kNumRegs, kPrimary},          // light 3's: not enabled
      {kL5 + 3, 0x05A2208D | 1u << 9, kL5 + 3, kUnlisted},      // light 5's ambient bit 9
      {kL2 + 9, 3, kL2 + 9, kTwoSided},                          // two-sided diffuse
      {kL2 + 9, 5, kL2 + 9, kGeometric},                         // geometric factor 0
      {kL5 + 9, 9, kL5 + 9, kGeometric},                         // geometric factor 1
      {kL5 + 9, 0x11, kL5 + 9, kUnlisted},                       // bit 4
      {kL5 + 9, 0, pica::kNumRegs, kPrimary},                    // positional: let through
      // Each unlisted bit by itself, and the colour registers' upper unlisted bits (gbatek
      // "20-21 UNKNOWN"; 3dbrew lists Red at 20-27 only).
      {0x1C3, kConfig0 | 1u << 21, 0x1C3, kUnlisted},            // CONFIG0 bit 21
      {0x1C0, 0x01004010 | 1u << 28, 0x1C0, kUnlisted},          // LIGHTING_AMBIENT bit 28
      {0x1C0, 0x01004010 | 1u << 29, 0x1C0, kUnlisted},          // bit 29
      {kL2 + 3, 0x05A2208D | 1u << 28, kL2 + 3, kUnlisted},      // light 2's ambient bit 28
  };
  for (uint32_t n = 0; n < sizeof cases / sizeof *cases; ++n) {
    const char* why = nullptr;
    const uint32_t got = judge(cases[n].reg, cases[n].value, &why);
    const bool ok = got == cases[n].want &&
                    (cases[n].why == nullptr ? why == nullptr
                                             : why != nullptr && strcmp(why, cases[n].why) == 0);
    if (!ok) printf("case %u: 0x%03X %s\n", n, got, why ? why : "-");
    CHECK(ok);
  }
  // Source 2 with lighting on: its stage, whatever the lighting registers say.
  {
    pica::Gpu g;
    base(g);
    set(g, 0x1C3, 0);
    set(g, 0x0C0, 0x0E300E32);
    pica::Combiner c;
    CHECK(pica::combiner_config(g, &c) == 0x0C0 && c.stop_why != nullptr &&
          strcmp(c.stop_why, "reads the lighting's secondary colour: not implemented") == 0);
    // In stage 2's alpha, after a stage 0 that reads no source 1.
    pica::Gpu h;
    base(h);
    set(h, 0x0C0, 0x0E300E33);
    set(h, 0x0D0, 0x0FF20FFF);
    CHECK(pica::combiner_config(h, &c) == 0x0D0 && c.stop_why != nullptr &&
          strcmp(c.stop_why, "reads the lighting's secondary colour: not implemented") == 0);
  }
  // The colour (lighting_primary()): the base's lights 2 and 5 (ambient R 0x5A, G 0x88, B 0x8D
  // each) over the global 0x10, 0x10, 0x10: R 0x10 + 2 x 0x5A = 0xC4; G 0x120 and B 0x12A
  // saturate at 0xFF. Alpha 1.0. Through combiner_run(): stage 0 RGB Modulate(source 1,
  // texture 0), alpha Modulate(primary, texture 0).
  auto rgba = [](const float* o, float r, float g, float b, float a) {
    const bool ok = o[0] == r && o[1] == g && o[2] == b && o[3] == a;
    if (!ok) printf("got %.7f %.7f %.7f %.7f\n", o[0], o[1], o[2], o[3]);
    return ok;
  };
  {
    pica::Gpu g;
    base(g);
    pica::Combiner c;
    CHECK(pica::combiner_config(g, &c) == pica::kNumRegs && c.lit && !c.unknown_rgb &&
          !c.unknown_alpha && c.unknown_reg == 0 && (c.sources >> pica::kSrcFragPrimary & 1));
    CHECK(rgba(c.lit_primary, 0xC4 / 255.0f, 1, 1, 1));
    const float primary[4] = {0.5f, 0.5f, 0.5f, 0.5f};
    const float texel[3][4] = {{0.5f, 0.25f, 0.75f, 0.5f}, {}, {}};
    float out[4];
    pica::combiner_run(c, primary, texel, out);
    CHECK(rgba(out, 0xC4 / 255.0f * 0.5f, 0.25f, 0.75f, 0.25f));
  }
  // One light (NUM_LIGHTS 0): light 2 alone, 0x6A, 0x98, 0x9D. Three lights (NUM_LIGHTS 2,
  // PERMUTATION 7, 2, 4): each light its own ambient, light 0's (0xFF in each channel) not
  // enabled and not counted; the global 0. Nothing saturates.
  {
    pica::Gpu g;
    base(g);
    set(g, 0x1C2, 0);
    pica::Combiner c;
    CHECK(pica::combiner_config(g, &c) == pica::kNumRegs && c.lit);
    CHECK(rgba(c.lit_primary, 0x6A / 255.0f, 0x98 / 255.0f, 0x9D / 255.0f, 1));
    pica::Gpu h;
    base(h);
    set(h, 0x1C0, 0);
    set(h, 0x1C2, 2);
    set(h, 0x1D9, 0x427);
    set(h, pica::light_reg(0) + 3, 0x0FF3FCFF);
    set(h, pica::light_reg(7) + 3, 0x02000010);  // R 0x20, G 0, B 0x10
    set(h, pica::light_reg(2) + 3, 0x0100C000);  // R 0x10, G 0x30, B 0
    set(h, pica::light_reg(4) + 3, 0x00802008);  // R 0x08, G 0x08, B 0x08
    CHECK(pica::combiner_config(h, &c) == pica::kNumRegs && c.lit);
    CHECK(rgba(c.lit_primary, 0x38 / 255.0f, 0x38 / 255.0f, 0x18 / 255.0f, 1));
    // Source 1's alpha read (stage 0 alpha Replace of source 1): 1.0.
    set(h, 0x0C0, 0x0E310E31);
    set(h, 0x0C2, 0);
    CHECK(pica::combiner_config(h, &c) == pica::kNumRegs && c.lit);
    const float none[3][4] = {};
    float out[4];
    pica::combiner_run(c, none[0], none, out);
    CHECK(rgba(out, 0x38 / 255.0f, 0x38 / 255.0f, 0x18 / 255.0f, 1));
  }
  // Lighting on, no stage reading source 1 or 2 (the Hylia lab's draws): nothing is checked, so
  // registers that would stop change nothing.
  {
    pica::Gpu g;
    base(g);
    set(g, 0x0C0, 0x0E300E30);
    set(g, 0x1C3, 0);
    set(g, pica::light_reg(2) + 2, 0x0FF3FCFF);
    pica::Combiner c;
    CHECK(pica::combiner_config(g, &c) == pica::kNumRegs && c.stop_why == nullptr && !c.lit);
  }
  // Lights 6 and 7 (the permutation's IDs above 5): each per-light check covers them too.
  // NUM_LIGHTS 1, PERMUTATION 0x76; one register changed per case, its stop and reason.
  {
    const uint32_t kL6 = pica::light_reg(6), kL7 = pica::light_reg(7);
    const struct {
      uint32_t reg, value, want;
      const char* why;
    } high[] = {
        {0, 0, pica::kNumRegs, kPrimary},
        {kL7 + 2, 1, kL7 + 2, kDiffuse},
        {kL6 + 2, 1u << 10, kL6 + 2, kDiffuse},
        {kL6 + 9, 3, kL6 + 9, kTwoSided},
        {kL7 + 9, 5, kL7 + 9, kGeometric},
        {kL7 + 3, 0x05A2208D | 1u << 8, kL7 + 3, kUnlisted},
        {0x1C4, kConfig1 & ~(1u << 7), 0x1C4, kLightShadow},
        {0x1C4, kConfig1 & ~(1u << 14), 0x1C4, kSpot},
        {0x1C4, kConfig1 & ~(1u << 15), 0x1C4, kSpot},
        {0x1C4, kConfig1 & ~(1u << 31), 0x1C4, kAtten},
    };
    for (uint32_t n = 0; n < sizeof high / sizeof *high; ++n) {
      pica::Gpu g;
      base(g);
      set(g, 0x1D9, 0x76);
      if (high[n].reg != 0) set(g, high[n].reg, high[n].value);
      pica::Combiner c;
      const uint32_t got = pica::combiner_config(g, &c);
      const bool ok = got == high[n].want &&
                      (high[n].why == nullptr
                           ? c.stop_why == nullptr
                           : c.stop_why != nullptr && strcmp(c.stop_why, high[n].why) == 0);
      if (!ok) printf("light 6/7 case %u: 0x%03X %s\n", n, got, c.stop_why ? c.stop_why : "-");
      CHECK(ok);
    }
  }
  // The two enable registers neither on nor off: the stage, with no reason (as before); values
  // other than the pages' 0 and 1 included (ENABLE0 3, ENABLE1 2).
  const uint32_t neither[4][2] = {{0x1C6, 1}, {0x08F, 0}, {0x1C6, 2}, {0x08F, 3}};
  for (uint32_t n = 0; n < 4; ++n) {
    pica::Gpu g;
    base(g);
    set(g, neither[n][0], neither[n][1]);
    CHECK(!pica::lighting_on(g));
    pica::Combiner c;
    CHECK(pica::combiner_config(g, &c) == 0x0C0 && c.stop_why == nullptr);
  }
  return pass("lighting");
}
