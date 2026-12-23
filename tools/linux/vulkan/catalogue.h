// Host only. Collect the union of all resources seen by the live decoder.
static Draw materials[MaxDraws];
static std::vector<uint8_t> pixels;
static int add_image(Texture t, const std::vector<uint8_t> &rgba) {
  Scene &s = *buffers->frame;
  TEST(s.textures < MaxTextures && pixels.size() + rgba.size() <= 32u << 20);
  t.offset = int(pixels.size());
  pixels.insert(pixels.end(), rgba.begin(), rgba.end());
  buffers->textures = pixels.data();
  s.t[s.textures] = t;
  return s.textures++;
}

static void add_material(const State &state, const int tex[3]) {
  TEST(buffers->states < MaxDraws);
  Draw &d = materials[buffers->states++];
  d.state = state;
  memcpy(d.tex, tex, sizeof d.tex);
}

static bool varying[MaxPrograms][7];
static void observe(int id, const pica::VshConfig &v) {
  Guard &g = guards[id];
  float w = v.c[89][3];
  unsigned key = (v.bools & 2046) | (v.c[93][0] == w || v.c[93][1] == w);
  if (!g.present) {
    g = {2047, key, true};
    for (unsigned r = 89; r <= 95; ++r) {
      Constant c{r, {}};
      memcpy(c.words, v.c[r], sizeof c.words);
      constants[id].push_back(c);
    }
  }
  g.mask &= ~(key ^ g.bits);
  for (const auto &c : constants[id])
    varying[id][c.reg - 89] |= memcmp(c.words, v.c[c.reg], sizeof c.words) != 0;
}
