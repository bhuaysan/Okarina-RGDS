// Malformed lists end with a named stop, never a read past the end: a list cut inside a
// command (a lone word, a parameter count past the end, a missing padding word), and register
// ids beyond 0x2FF, the last row of the saved page.
#include "pica_test.h"

int main() {
  // A lone word: no header.
  pica::Gpu a;
  a.begin_frame(2);
  const uint32_t lone[] = {0x12345678};
  CHECK(line_is(a.submit(lone, 1), "pica: STOP truncated command at word 0 frame 2"));

  // The second command announces 3 extra parameters, the list has 1: nothing of it is written.
  pica::Gpu b;
  b.begin_frame(3);
  const uint32_t past[] = {1, hdr(0x041, 0xF, 0, false), 2, hdr(0x042, 0xF, 3, true), 3};
  CHECK(line_is(b.submit(past, 5), "pica: STOP truncated command at word 2 frame 3"));
  CHECK(b.reg(0x041) == 1 && b.reg(0x042) == 0);

  // One extra parameter and no padding word after it: 3 words of a 4-word command.
  pica::Gpu c;
  c.begin_frame(4);
  const uint32_t nopad[] = {1, hdr(0x041, 0xF, 1, true), 2};
  CHECK(line_is(c.submit(nopad, 3), "pica: STOP truncated command at word 0 frame 4"));
  CHECK(c.reg(0x041) == 0 && c.reg(0x042) == 0);

  // Ids past the register file: 0x300 (nothing after it is processed, in this list or a later
  // one), 0xFFFF, and a consecutive run from 0x2FE that stops at its third parameter.
  pica::Gpu d;
  d.begin_frame(5);
  const uint32_t r300[] = {0, hdr(0x300, 0xF, 0, false), 7, hdr(0x041, 0xF, 0, false)};
  CHECK(line_is(d.submit(r300, 4), "pica: STOP 0x300 frame 5"));
  const uint32_t later[] = {8, hdr(0x042, 0xF, 0, false)};
  CHECK(line_is(d.submit(later, 2), "pica: STOP 0x300 frame 5"));
  CHECK(d.reg(0x041) == 0 && d.reg(0x042) == 0);
  pica::Gpu e;
  const uint32_t rffff[] = {0, hdr(0xFFFF, 0xF, 0, false)};
  CHECK(line_is(e.submit(rffff, 2), "pica: STOP 0xFFFF frame 0"));
  pica::Gpu f;
  f.begin_frame(6);
  const uint32_t run[] = {0xA, hdr(0x2FE, 0xF, 3, true), 0xB, 0xC, 0xD, 0};
  CHECK(line_is(f.submit(run, 6), "pica: STOP 0x300 frame 6"));
  CHECK(f.reg(0x2FE) == 0xA && f.reg(0x2FF) == 0xB);
  return pass("malformed");
}
