#include "fight.h"
// No GPU work on the host. Still check target order and transfer dimensions.
extern "C" void record_screen(int, int, int, ReplayTimes *t) { t->calls = 1; }
extern "C" void wait_top() { TEST(false); }
extern "C" void submit_first(int, int) { TEST(false); }
extern "C" const void *render_top(ReplayTimes *) { TEST(false); }

namespace boss {
static void save_file(const std::string &path, const std::string &text) {
  FILE *f = fopen(path.c_str(), "wb");
  TEST(f && fwrite(text.data(), text.size(), 1, f) && !fclose(f));
}

static void save_assets(int first, int frames) {
  Scene &s = *buffers->frame;
  FILE *f = fopen("dual.dat", "wb");
  int h[] = {first,   frames, buffers->states, s.textures, int(pixels.size()),
             32 << 20};
  TEST(f && fwrite(h, sizeof h, 1, f));
  for (int i = 0; i < buffers->states; i++) {
    auto &d = materials[i];
    TEST(fwrite(&d.state, sizeof d.state, 1, f) &&
         fwrite(d.tex, sizeof d.tex, 1, f));
  }
  TEST(fwrite(s.t, sizeof(Texture), s.textures, f) == size_t(s.textures));
  TEST(fwrite(pixels.data(), pixels.size(), 1, f) && !fclose(f));
  f = fopen("observed.txt", "w");
  TEST(f);
  for (size_t i = 1; i < catalogue.size(); ++i) {
    auto &g = guards[i];
    TEST(g.present);
    save_file(std::to_string(i) + ".vert", catalogue[i].vert);
    save_file(std::to_string(i) + ".frag", catalogue[i].frag);
    fprintf(f, "%zu %u %u", i, g.mask, g.bits & g.mask);
    for (auto &c : constants[i])
      if (!varying[i][c.reg - 89])
        fprintf(f, " %u %u %u %u %u", c.reg, c.words[0], c.words[1], c.words[2],
                c.words[3]);
    fprintf(f, "\n");
  }
  TEST(!fclose(f));
}
} // namespace boss

int main(int argc, char **argv) {
  using namespace boss;
  TEST(argc == 4 || (argc == 5 && !strcmp(argv[4], "--draw-stream")));
  const bool stream = argc == 5;
  if (stream) {
    reuse_state = getenv("REUSE_STATE") != nullptr;
    state_table = getenv("STATE_TABLE") != nullptr;
    page_filter = getenv("TEXTURE_PAGES") != nullptr;
    TEST(!state_table || reuse_state);
  }
  dual = native_keys = keep_commands = true;
  targets::native_screens = targets::twice_screens = true;
  pipeline::levers = pipeline::renderer_levers(56, true);
  static Scene scene;
  static ReplayBuffers b;
  static int slots[MaxDraws];
  static uint64_t offsets[MaxDraws];
  buffers = &b;
  b.materials = materials;
  b.slots = slots;
  b.offsets = offsets;
  b.frame = &scene;
  b.capacity = 32 << 20;
  std::vector<uint8_t> mapped(b.capacity + MaxDraws * Block);
  b.mapped = mapped.data();
  b.packed_stride = PackedStride;
  catalogue.resize(1);
  uint32_t first;
  Session *session = session_open_state(argv[1], &first);
  TEST(session && first == FightFirst);
  FILE *f = fopen(argv[2], "rb"), *index = fopen(argv[3], "rb");
  TEST(f && index && !fseek(index, 16 * (first + 1), SEEK_SET));
  std::vector<uint8_t> bytes;
  unsigned peak = 0;
  for (unsigned k = first; k <= FightLast; ++k) {
    uint32_t h[4];
    TEST(fread(h, sizeof h, 1, index) && h[0] == k && h[1] >= 16 &&
         h[1] <= (8u << 20));
    TEST(!fseeko(f, (uint64_t(h[3]) << 32) + h[2], SEEK_SET));
    bytes.resize(h[1]);
    TEST(fread(bytes.data(), bytes.size(), 1, f));
    begin_frame(&b, k);
    if (session_frame(session, bytes.data(), bytes.size(), k, nullptr)) {
      fprintf(stderr, "pica: STOP %u %s\n", k, session_line(session));
      return 1;
    }
    TEST(!pending);
    // Compare the full ordered binding stream and uniform payloads on
    // the host. Geometry expansion and texture invalidation stay live.
    if (stream) {
      TEST(fwrite(&k, sizeof k, 1, stdout) == 1);
      TEST(fwrite(&scene.draws, sizeof scene.draws, 1, stdout) == 1);
      for (int i = 0; i < scene.draws; ++i) {
        const auto &d = scene.d[i];
        TEST(fwrite(&slots[i], sizeof slots[i], 1, stdout) == 1);
        TEST(fwrite(&offsets[i], sizeof offsets[i], 1, stdout) == 1);
        TEST(fwrite(&b.packed[i], sizeof b.packed[i], 1, stdout) == 1);
        TEST(fwrite(&d, sizeof d, 1, stdout) == 1);
        TEST(fwrite(b.mapped + d.uniform, Block, 1, stdout) == 1);
      }
    }
    peak = std::max(peak, unsigned(scene.draws));
    if (k % 100 == 0 || k == FightLast)
      fprintf(stderr,
              "%u programs %zu states %d textures %d bytes %zu peak %u meshes "
              "%u arena %u\n",
              k, catalogue.size() - 1, b.states, scene.textures, pixels.size(),
              peak, used, end);
  }
  TEST(fgetc(index) == EOF && !ferror(index));
  if (stream) {
    TEST(!fflush(stdout));
    fprintf(stderr, "state hits %u of %u, skipped scans %u of %u\n",
            state_hits, state_total, skipped_scans, writes);
  }
  save_assets(first, FightRecords);
  session_close(session);
}
