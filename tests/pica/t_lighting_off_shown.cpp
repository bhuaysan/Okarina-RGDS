// pica::lighting_off_shown (runtime/pica/combiner.h): the refusals of a draw with lighting off
// that need no pixel, on combiners and fragment operations decoded from register values we
// wrote. Lighting off is LIGHTING_ENABLE0 (0x08F) 0 and LIGHTING_ENABLE1 (0x1C6) 1; a stage that
// reads source 1 (the fragment primary colour) in one half and not the other leaves only that
// half's result unknown (combiner_config(), A291).
#include "combiner.h"
#include "pica_test.h"

namespace {

void set(pica::Gpu& g, uint32_t id, uint32_t value) {
  const uint32_t w[] = {value, hdr(id, 0xF, 0, false)};
  g.submit(w, 2);
}

// Lighting off; stage `stage` SOURCE `src` (RGB sources in bits 0-11, alpha in 16-27), Replace,
// 1x; the stages before it Replace with the primary colour (source 0), the stages after it pass
// the previous result on. BLEND_FUNC `blend`, FRAGOP_ALPHA_TEST `alpha`.
uint32_t judge(uint32_t src, uint32_t blend, uint32_t alpha, pica::Combiner* c,
               uint32_t stage = 0) {
  pica::Gpu g;
  set(g, 0x08F, 0);
  set(g, 0x1C6, 1);
  for (uint32_t i = 0; i < 6; ++i)
    set(g, pica::texenv_reg(i), i == stage ? src : i < stage ? 0x00000000 : 0x0FFF0FFF);
  set(g, 0x101, blend);
  set(g, 0x104, alpha);
  set(g, 0x112, 0xF);  // COLORBUFFER_READ: the blends here read the buffer
  pica::Fragment f;
  if (pica::combiner_config(g, c) != pica::kNumRegs) return 1;
  if (pica::fragment_config(g, &f) != pica::kNumRegs) return 2;
  return pica::lighting_off_shown(*c, f);
}

constexpr uint32_t kRgbReads = 0x00000111;   // RGB reads source 1, alpha the primary colour
constexpr uint32_t kAlphaReads = 0x01110000; // alpha reads source 1, RGB the primary colour
constexpr uint32_t kBothRead = 0x01110111;
constexpr uint32_t kNoBlend = 0x01010000;    // One, Zero on both halves: no blend
constexpr uint32_t kSrcAlpha = 0x01760000;   // RGB source alpha, one minus source alpha
constexpr uint32_t kOneOne = 0x01110000;     // RGB One, One: reads no alpha
// One half of the RGB blend reads the source alpha, the other none (bits 16-19 the source's
// function, 20-23 the destination's; A154): either half alone is enough.
constexpr uint32_t kSrcOnly = 0x01060000;    // RGB source alpha, Zero
constexpr uint32_t kDstOnly = 0x01710000;    // RGB One, one minus source alpha
// The functions next to 6 and 7 read the destination, not the source alpha: 5 one minus
// destination colour, 8 destination alpha (A154). Neither half makes the draw refuse.
constexpr uint32_t kNextTo = 0x01850000;     // RGB one minus destination colour, destination alpha
constexpr uint32_t kNextToSwapped = 0x01580000;
constexpr uint32_t kTestOff = 0x00000000, kTestGreater = 0x00008061;  // 0x80, function 6

}  // namespace

int main() {
  pica::Combiner c;
  // Both halves unknown: the alpha test refuses, a blend alone does not (its colour is counted
  // per pixel in Pipeline::draw).
  CHECK(judge(kBothRead, kNoBlend, kTestGreater, &c) == 0x0C0);
  CHECK(c.unknown_rgb && c.unknown_alpha && c.unknown_reg == 0x0C0);
  CHECK(judge(kBothRead, kSrcAlpha, kTestOff, &c) == pica::kNumRegs);
  // Only the alpha unknown: the alpha test refuses, a blend reading the source alpha refuses,
  // one reading no alpha does not.
  CHECK(judge(kAlphaReads, kNoBlend, kTestGreater, &c) == 0x0C0);
  CHECK(!c.unknown_rgb && c.unknown_alpha);
  CHECK(judge(kAlphaReads, kSrcAlpha, kTestOff, &c) == 0x0C0);
  CHECK(judge(kAlphaReads, kOneOne, kTestOff, &c) == pica::kNumRegs);
  CHECK(judge(kAlphaReads, kNoBlend, kTestOff, &c) == pica::kNumRegs);
  CHECK(judge(kAlphaReads, kSrcOnly, kTestOff, &c) == 0x0C0);
  CHECK(judge(kAlphaReads, kDstOnly, kTestOff, &c) == 0x0C0);
  CHECK(judge(kAlphaReads, kNextTo, kTestOff, &c) == pica::kNumRegs);
  CHECK(judge(kAlphaReads, kNextToSwapped, kTestOff, &c) == pica::kNumRegs);
  // The register returned is the first stage that reads source 1, not stage 0's: stage 2 here
  // (0x0D0), for both rules.
  CHECK(judge(kAlphaReads, kSrcAlpha, kTestOff, &c, 2) == 0x0D0);
  CHECK(c.unknown_reg == 0x0D0);
  CHECK(judge(kBothRead, kNoBlend, kTestGreater, &c, 2) == 0x0D0);
  // Only the colour unknown: nothing here refuses (the pixels decide, Pipeline::draw).
  CHECK(judge(kRgbReads, kSrcAlpha, kTestGreater, &c) == pica::kNumRegs);
  CHECK(c.unknown_rgb && !c.unknown_alpha);
  // Nothing unknown: no refusal whatever the tests.
  CHECK(judge(0x00000000, kSrcAlpha, kTestGreater, &c) == pica::kNumRegs);
  return pass("lighting_off_shown");
}
