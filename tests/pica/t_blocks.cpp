// Gpu::submit() takes runs of a command's parameters whole (Gpu::block()); word_by_word is the path
// without that. Both must leave the same processor, byte for byte (save_state()), and the same stop,
// for the game's forms of a command, for their edges, and for commands made at random from the
// registers block() knows.
#include <vector>

#include "pica_test.h"

namespace {

uint32_t seed = 1;
uint32_t rnd(uint32_t n) {  // xorshift32
  seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
  return seed % n;
}

using List = std::vector<uint32_t>;
void command(List& l, uint32_t id, uint32_t mask, bool consecutive, const List& p) {
  l.push_back(p[0]);
  l.push_back(hdr(id, mask, uint32_t(p.size()) - 1, consecutive));
  l.insert(l.end(), p.begin() + 1, p.end());
  if (p.size() % 2 == 0) l.push_back(0);
}
List words(uint32_t n, uint32_t top) {
  List p;
  for (uint32_t i = 0; i < n; ++i) p.push_back((rnd(0x10000) << 16 | rnd(0x10000)) & top);
  return p;
}

// The lists one after another into two processors, one by each path, compared after each.
// Returns whether they stopped.
bool same(const std::vector<List>& lists) {
  static pica::Gpu a, b;
  a = pica::Gpu(), b = pica::Gpu();
  std::vector<uint8_t> x(pica::Gpu::state_bytes()), y(x.size());
  for (const List& l : lists) {
    pica::word_by_word = true;
    const pica::Status s = a.submit(l.data(), l.size());
    pica::word_by_word = false;
    const pica::Status t = b.submit(l.data(), l.size());
    CHECK(s.stop == t.stop && s.id == t.id && s.word == t.word && s.frame == t.frame);
    a.save_state(x.data()), b.save_state(y.data());
    CHECK(memcmp(x.data(), y.data(), x.size()) == 0);
  }
  return a.status().stop != pica::Stop::kNone;
}

List fog_set() {
  List l;
  command(l, 0x0E6, 0xF, false, {0});
  command(l, 0x0E8, 0xF, false, words(128, 0xFFFFFF));
  return l;
}

}  // namespace

int main() {
#ifdef BOSS_GAME
  pica::quick_store = true;
#endif
  // Repeated stores use the final value only, with the original byte mask.
  for (uint32_t mask = 0; mask < 16; ++mask) {
    List stores;
    command(stores, 0x081, 0xF, false, {0x11223344});
    command(stores, 0x081, mask, false, {1, 2, 0xAA55CCDD});
    command(stores, 0x081, mask, false, {1, 2, 3, 0x55667788});
    CHECK(!same({stores}));
  }

  // The forms of the Ganondorf fight, then the same again over what they left.
  List game;
  for (int twice = 0; twice < 2; ++twice) {
    const List fog = fog_set();
    game.insert(game.end(), fog.begin(), fog.end());
    command(game, 0x200, 0xF, true, words(39, ~0u));
    for (uint32_t n : {4u, 8u, 12u, 16u}) {
      command(game, 0x2C0, 0xF, false, {0x80000000u | n});
      command(game, 0x2C1, 0xF, false, words(n, ~0u));
    }
    for (uint32_t i = 0; i < 12; ++i) {
      List p = words(4, ~0u);
      p[0] = i;
      command(game, 0x232, 0xF, true, p);
    }
    command(game, 0x081, 0xF, true, words(10, ~0u));
    command(game, 0x253, 0x2, false, words(1, ~0u));
    command(game, 0x25E, 0x4, false, words(1, ~0u));
  }
  CHECK(!same({game}));

  // Edges: float24, a partial uniform, past c95, no INDEX before DATA; a fog word above 24 bits,
  // past the table's end, an incomplete table; an attribute index of 12 and up.
  auto floats = [](uint32_t index, uint32_t n, uint32_t mask) {
    List l;
    command(l, 0x2C0, 0xF, false, {index});
    command(l, 0x2C1, mask, false, words(n, ~0u));
    return l;
  };
  CHECK(!same({floats(3, 12, 0xF)}));
  CHECK(!same({floats(0x80000003, 6, 0xF), [] { List l; command(l, 0x2C1, 0xF, false, words(6, ~0u)); return l; }()}));
  CHECK(!same({floats(0x80000000 | 94, 8, 0xF)}));
  CHECK(same({floats(0x80000000 | 94, 12, 0xF)}));
  CHECK(same({floats(0x80000000, 8, 0x7)}));
  CHECK(same({[] { List l; command(l, 0x2C1, 0xF, false, words(8, ~0u)); return l; }()}));
  for (uint32_t bad : {0u, 1u, 77u, 127u}) {
    List l, p = words(128, 0xFFFFFF);
    p[bad] |= 0x01000000;
    command(l, 0x0E6, 0xF, false, {0});
    command(l, 0x0E8, 0xF, false, p);
    CHECK(same({fog_set(), l}));
  }
  {
    List l;
    command(l, 0x0E6, 0xF, false, {100});
    command(l, 0x0E8, 0xF, false, words(29, 0xFFFFFF));
    CHECK(same({fog_set(), l}));
    CHECK(same({l}));
  }
  for (uint32_t i : {12u, 15u}) {
    List l, p = words(4, ~0u);
    p[0] = i;
    command(l, 0x232, 0xF, true, p);
    CHECK(same({l}));
  }
  {  // FINALIZE inside a run of registers: what follows it stops, in both
    List l;
    command(l, 0x00E, 0xF, true, {1, 2, 0x12345678, 4});
    CHECK(same({l}));
  }

  // Random commands over those registers and their neighbours, most of them in the game's form.
  uint32_t went_on = 0;
  for (int run = 0; run < 4000; ++run) {
    std::vector<List> lists;
    lists.push_back(fog_set());
    lists.push_back(floats(0x80000000, 4, 0xF));
    for (int n = 0; n < 8; ++n) {
      List l;
      const uint32_t mask = rnd(12) == 0 ? rnd(16) : 0xF;
      switch (rnd(6)) {
        case 0: command(l, 0x2C0, 0xF, false, {(rnd(4) ? 0x80000000u : 0u) | rnd(98)}); break;
        case 1: command(l, 0x2C1 + rnd(8), mask, rnd(8) == 0, words(rnd(10) ? 4 * (1 + rnd(8)) : 1 + rnd(40), ~0u)); break;
        case 2: command(l, 0x0E6, 0xF, false, {rnd(8) ? 0 : rnd(130)}); break;
        case 3:
          if (rnd(8)) command(l, 0x0E6, 0xF, false, {0});
          command(l, 0x0E8 + rnd(8), mask, rnd(8) == 0, words(rnd(2) ? 128 : 1 + rnd(130), rnd(20) ? 0xFFFFFF : ~0u));
          break;
        case 4: {
          List p = words(rnd(5) ? 4 : 1 + rnd(6), ~0u);
          p[0] = rnd(13);
          command(l, 0x232, mask, rnd(8) != 0, p);
          break;
        }
        default: {  // mostly inside the runs that are only stored, at times across their ends
          const uint32_t at[] = {0x040, 0x080, 0x0C0, 0x100, 0x112, 0x140, 0x200, 0x250, 0x2B0};
          const uint32_t id = rnd(30) ? at[rnd(9)] + rnd(8) : rnd(0x300);
          command(l, id, rnd(3) ? 0xF : rnd(16), rnd(4) != 0, words(1 + rnd(rnd(9) ? 6 : 60), ~0u));
          break;
        }
      }
      lists.push_back(l);
    }
    went_on += !same(lists);
  }
  CHECK(went_on > 400 && went_on < 3600);  // both kinds of run, in number
  printf("%u of 4000 random runs went to their end\n", went_on);
  return pass("blocks");
}
