// Device predictions for the synthetic materials in rom-recipes-check.py.
#include "live-catalog.cpp"
#include <cassert>

int main() {
  shaderlist::Word word{0x101, 0x01010000};
  shaderlist::Row row{"/actor/a", "model", 0, false, &word, 1, nullptr, 1, 1, 1, 513};
  row.layouts = 2;
  observe(row, 1, false, false);
  row.override = true;
  word.value = 0x01760000;
  observe(row, 1, false, false);
  assert(ranks.size() == 3);
  assert(ranks.at({Fixed{4,1,513,1,0,1,0,1,0,32774,32774,15},1,1}) == 16);
  for (int w : {0, 1})
    assert(ranks.at({Fixed{4,1,513,w,1,770,771,1,0,32774,32774,15},1,1}) == 4);
  release_catalog();
  assert(ranks.empty());

  row.archive = "";
  row.template_va = 0x1000;
  uint8_t config[8] = {0x24,0,0,0,1,0,2,0};
  uint8_t table[16] = {};
  uint16_t blends[72] = {};
  uint16_t factors[] = {770,771,32774,0,770,771,32774};
  memcpy(blends + 20, factors, sizeof factors);
  row.config = config;
  row.compares = row.writes = table;
  row.blends = reinterpret_cast<const uint8_t *>(blends);
  observe(row, 2, false, true);
  assert(ranks.size() == 1);
  assert(ranks.count({Fixed{4,0,519,0,1,770,771,770,771,32774,32774,15},0,2}));
  observe(row, 3, false, false);
  assert(ranks.size() == 14);
}
