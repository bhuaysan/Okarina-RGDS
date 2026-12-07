// material-judge: the renderer's own checks on register words a material sets (ROADMAP item 132,
// sweep c; tools/material-sweep.py writes the words). One input line per material, words
// `<id>:<value>` in hex separated by spaces, written in that order into a fresh pica::Gpu; one
// output line per input line:
//   OK                                        nothing below stops
//   OK-AMBIENT-ONLY lights set by code        nothing stops, but the combiner reads the
//                                             lighting's colour (source 1, lighting on): the
//                                             verdict holds for kLights only, not the scene's
//   pica: STOP <NAME> (0x<id>)[ <what>]       what pipeline::Pipeline::draw stops at
//   MAYBE pica: STOP <NAME> (0x<id>) with lighting off reaches a colour
//                                             a draw that stops only if a fragment passes
// The checks, in Pipeline::draw's order (runtime/pica/replay/pipeline.cpp): combiner_config();
// the alpha test with function Never (the draw changes no pixel: fragment_ops() alone);
// fragment_ops(); lighting_off_shown(); then a colour that depends on sources 1 and 2 with
// lighting off, which the draw decides by an occlusion query (MAYBE). What the draw checks
// before the combiner (shaders, attributes, the framebuffer) and the texture units it reads are
// not the material's and not judged here. Nor are the lighting's registers (ROADMAP item 136):
// they are the scene's lights. Each line starts from the setup pica::lighting_check() lets
// through (kLights: one light, ambient only, nothing else enabled), so that a lit material's
// verdict names what the material itself selects (its combiner reading source 1 or 2), not
// registers no material writes. Exit 0, or 2 on a line that is not words.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "combiner.h"
#include "pica.h"

namespace {

// "pica: STOP NAME (0xID)" as pica::format_stop() gives a register stop, without its frame.
void name_of(uint32_t reg, char* out, size_t size) {
  pica::Status s;
  s.stop = pica::Stop::kRegister;
  s.id = reg;
  pica::format_stop(s, out, size);
  if (char* f = strstr(out, " frame ")) *f = 0;
}

// Nothing stopped: plain OK only when the verdict does not rest on kLights, the lighting this
// judge set in place of the scene's (pica::Combiner::lit: source 1 read with lighting on).
const char* ok(const pica::Combiner& c) {
  return c.lit ? "OK-AMBIENT-ONLY lights set by code" : "OK";
}

const char* verdict(const pica::Gpu& g, char* out, size_t size) {
  pica::Combiner c;
  uint32_t stop = pica::combiner_config(g, &c);
  if (stop != pica::kNumRegs) {
    name_of(stop, out, size);
    // With lighting on, the reason Pipeline::draw prints after the name (Combiner::stop_why).
    if (c.stop_why != nullptr) snprintf(out + strlen(out), size - strlen(out), " %s", c.stop_why);
    return out;
  }
  pica::Fragment never;
  if (pica::fragment_config(g, &never) == pica::kNumRegs && never.alpha_func == 0) {
    stop = pica::fragment_ops(g);
    if (stop != pica::kNumRegs) return name_of(stop, out, size), out;
    return ok(c);
  }
  stop = pica::fragment_ops(g);
  if (stop != pica::kNumRegs) return name_of(stop, out, size), out;
  pica::Fragment f;
  pica::fragment_config(g, &f);
  char name[96];
  stop = pica::lighting_off_shown(c, f);
  if (stop != pica::kNumRegs) {
    name_of(stop, name, sizeof name);
    snprintf(out, size, "%s with lighting off reaches the alpha test or the blend's colour", name);
    return out;
  }
  if (c.unknown_rgb) {
    name_of(c.unknown_reg, name, sizeof name);
    snprintf(out, size, "MAYBE %s with lighting off reaches a colour", name);
    return out;
  }
  return ok(c);
}

// The lighting registers each line starts from (see the header): LIGHTING_AMBIENT 0,
// NUM_LIGHTS 0 (one light), PERMUTATION light 0, CONFIG0 "8-11 0x4", "31 0x1" and nothing
// enabled, CONFIG1 every shadow, spot light, lookup table and distance attenuation disabled
// ("18 0x1"), light 0's diffuse 0 and CONFIG 0 (GPU_Internal Registers - 3dbrew.html).
// Round 238: with TEXUNIT_CONFIG (0x080) 0x7, which no material writes: units 0-2 on, so that a
// material's texture sources are read as the game's draws read them (a unit that is off reads
// (0, 0, 0, 0), combiner_config()); texture 3 off, as in the game's draws seen (0x00011001).
constexpr uint32_t kLights[][2] = {{0x1C0, 0},          {0x1C2, 0},          {0x1D9, 0},
                                   {0x1C3, 0x80000400}, {0x1C4, 0xFF7FFFFF}, {0x142, 0},
                                   {0x149, 0},          {0x080, 0x7}};

}  // namespace

int main() {
  static char line[1 << 16];
  unsigned n = 0;
  while (fgets(line, sizeof line, stdin) != nullptr) {
    ++n;
    pica::Gpu g;
    for (const auto& r : kLights) {
      const uint32_t w[2] = {r[1], r[0] | 0xFu << 16};
      g.submit(w, 2);
    }
    for (char* p = strtok(line, " \n"); p != nullptr; p = strtok(nullptr, " \n")) {
      char* end = nullptr;
      const unsigned long id = strtoul(p, &end, 16);
      if (end == p || *end != ':' || id >= pica::kNumRegs) {
        fprintf(stderr, "material-judge: line %u: not a word: %s\n", n, p);
        return 2;
      }
      const char* v = end + 1;
      const unsigned long value = strtoul(v, &end, 16);
      if (end == v || *end != 0) {
        fprintf(stderr, "material-judge: line %u: not a value: %s\n", n, p);
        return 2;
      }
      // One write of all four bytes (parameter mask 0xF), as the header's layout gives it.
      const uint32_t w[2] = {uint32_t(value), uint32_t(id) | 0xFu << 16};
      g.submit(w, 2);
      if (g.status().stop != pica::Stop::kNone) {
        fprintf(stderr, "material-judge: line %u: the write of 0x%03lx stopped\n", n, id);
        return 2;
      }
    }
    char out[192];
    printf("%s\n", verdict(g, out, sizeof out));
  }
  return 0;
}
