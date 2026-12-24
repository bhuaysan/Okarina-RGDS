// Print the same key as the host's catalog.json for each device job.
#include "native.h"

int main(int argc, char **argv) {
  TEST(argc == 1 || (argc == 2 && !strcmp(argv[1], "float")));
  const BootRecipe *recipes;
  unsigned count = build_catalog(&recipes, argc == 1);
  for (unsigned i = 0; i < count; ++i) {
    const auto &r = recipes[i];
    const auto &s = r.state;
    unsigned long long hash = 0xcbf29ce484222325ULL;
    for (auto p = r.fragment; *p; ++p)
      hash = (hash ^ static_cast<unsigned char>(*p)) * 0x100000001b3ULL;
    printf("%d %d %d %d %d %d %d %d %d %d %d %d %d %016llx\n",
           s.mode, s.cull, s.depth, s.write, s.blend, s.sr, s.dr, s.sa, s.da,
           s.eq, s.ae, s.mask, r.packed, hash);
  }
  release_catalog();
}
