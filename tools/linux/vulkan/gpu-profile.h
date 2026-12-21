// Panfrost engine counters for this process only. The GLES context exists
// before Vulkan opens its own DRM client. Each client may have duplicate fds.
#pragma once
#include "native.h"
#include <GLES3/gl32.h>
#include <dirent.h>
#include <vector>

namespace boss {
bool split_gpu;
static bool count_gpu;
static uint32_t gpu_frame, draw_mask;

struct Engine {
  unsigned long long vertex, fragment;
};
struct Client {
  int id;
  char path[96];
  Engine previous;
  int read(Engine &value) const {
    FILE *f = fopen(path, "r");
    if (!f)
      return -1;
    char line[256];
    int id = -1;
    bool panfrost = false, v = false, p = false;
    while (fgets(line, sizeof line, f)) {
      char driver[32];
      if (sscanf(line, "drm-driver: %31s", driver) == 1)
        panfrost = !strcmp(driver, "panfrost");
      sscanf(line, "drm-client-id: %d", &id);
      v |= sscanf(line, "drm-engine-vertex-tiler: %llu ns", &value.vertex) == 1;
      p |= sscanf(line, "drm-engine-fragment: %llu ns", &value.fragment) == 1;
    }
    TEST(!ferror(f));
    fclose(f);
    if (!panfrost)
      return -1;
    TEST(id >= 0 && v && p);
    return id;
  }
};
static std::vector<Client> clients;

[[maybe_unused]] static void discover_clients(size_t expected) {
  DIR *dir = opendir("/proc/self/fdinfo");
  TEST(dir);
  while (auto *entry = readdir(dir)) {
    if (entry->d_name[0] == '.')
      continue;
    Client c{};
    int n =
        snprintf(c.path, sizeof c.path, "/proc/self/fdinfo/%s", entry->d_name);
    TEST(n > 0 && size_t(n) < sizeof c.path);
    c.id = c.read(c.previous);
    if (c.id < 0)
      continue;
    bool seen = false;
    for (auto &old : clients)
      seen |= old.id == c.id;
    if (!seen)
      clients.push_back(c);
  }
  closedir(dir);
  TEST(clients.size() == expected);
}

static void sample_gpu(const char *phase, unsigned height) {
  for (size_t i = 0; i < clients.size(); i++) {
    auto &c = clients[i];
    Engine value{};
    TEST(c.read(value) == c.id);
    auto &old = c.previous;
    TEST(value.vertex >= old.vertex && value.fragment >= old.fragment);
    if (phase)
      printf("engine %u %s %u %u %s %llu %llu\n", gpu_frame, phase, height,
             draw_mask, i ? "vk" : "gl", value.vertex - old.vertex,
             value.fragment - old.fragment);
    old = value;
  }
}

void gpu_draw(unsigned height) {
  TEST(height == 400 || height == 320);
  draw_mask |= height == 400 ? 1 : 2;
}

void gpu_boundary(unsigned height, bool after_copy) {
  if (!split_gpu)
    return;
  // Drain both queues for attribution only. The whole-frame counter runs
  // have no extra waits and establish the cost of splitting the passes.
  if (!after_copy && height == 400 && clients.size() == 2)
    wait_top();
  glFinish();
  sample_gpu(after_copy ? "copy" : "draw", height);
  draw_mask = 0;
}
} // namespace boss
