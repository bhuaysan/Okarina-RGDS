// Private to play-shader.cpp. Treat a snapshot as one transaction: check
// the entire file before publishing any source, SPIR-V or learned state.
#include <unistd.h>
#include "png_store.h"

namespace {
constexpr size_t MaxFile = 16 << 20;
constexpr unsigned MaxLearned = 256;
struct Learned {
  State state;
  int packed;
  uint32_t vertex, fragment;
};
std::vector<Learned> learned;
std::string snapshot;
size_t savedStages, savedJobs;
bool learning;

struct Reader {
  const uint8_t *p;
  size_t left;
  bool take(void *dst, size_t n) {
    if (n > left) return false;
    memcpy(dst, p, n);
    p += n;
    left -= n;
    return true;
  }
};

bool restore(Reader r) {
  std::vector<Stage> loaded[2];
  for (auto &list : loaded) {
    uint32_t count;
    if (!r.take(&count, 4) || count > MaxDraws) return false;
    while (count--) {
      uint32_t length, words;
      if (!r.take(&length, 4) || !r.take(&words, 4) ||
          length < 16 || length > r.left || words < 5 ||
          words > (r.left - length) / 4 ||
          memcmp(r.p, "#version 310 es\n", 16) || memchr(r.p, 0, length))
        return false;
      Stage stage;
      stage.source.assign(reinterpret_cast<const char *>(r.p), length);
      r.p += length;
      r.left -= length;
      stage.words.resize(words);
      if (!r.take(stage.words.data(), words * 4) || stage.words[0] != 0x07230203)
        return false;
      list.push_back(std::move(stage));
    }
  }
  if (r.left % sizeof(Learned) || r.left / sizeof(Learned) > MaxLearned) return false;
  std::vector<Learned> jobs(r.left / sizeof(Learned));
  for (auto &job : jobs)
    if (!r.take(&job, sizeof job) || unsigned(job.packed) > 1 ||
        job.vertex >= loaded[0].size() || job.fragment >= loaded[1].size())
      return false;
  for (int i = 0; i < 2; ++i) stages[i].swap(loaded[i]);
  learned.swap(jobs);
  savedStages = stages[0].size() + stages[1].size();
  savedJobs = learned.size();
  return true;
}

bool replace_file(const std::string &path, const std::vector<uint8_t> &data) {
  auto temp = path + ".tmp";
  FILE *f = fopen(temp.c_str(), "wb");
  if (!f) return false;
  bool ok = fwrite(data.data(), 1, data.size(), f) == data.size() &&
            !fflush(f) && !fsync(fileno(f));
  if (!fclose(f) && ok && !rename(temp.c_str(), path.c_str())) return true;
  unlink(temp.c_str());
  return false;
}
} // namespace

extern "C" void reset_shaders() {
  for (auto &list : stages) list.clear();
  pairs.clear();
  snapshot.clear();
  learned.clear();
  learning = false;
  savedStages = savedJobs = 0;
}

extern "C" unsigned load_shaders() {
  const char *key = play_option("VK_PLAY_KEY"), *dir = play_option("XDG_CACHE_HOME");
  if (!key || strlen(key) != 64 || !dir || *dir != '/' ||
      play_option("VK_SKIP_PREPARE") || getenv("VK_CAPTURE_RECIPES")) return 0;
  snapshot = std::string(dir) + "/vulkan.bin";
  FILE *f = fopen(snapshot.c_str(), "rb");
  if (!f) return 0;
  long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
  rewind(f);
  std::vector<uint8_t> data(n > 68 && n <= long(MaxFile) ? n : 0);
  bool ok = !data.empty() && fread(data.data(), 1, data.size(), f) == data.size();
  fclose(f);
  uint32_t crc;
  if (ok) {
    memcpy(&crc, data.data(), 4);
    ok = !memcmp(data.data()+4, key, 64) &&
         crc == png_store::crc32(0, data.data()+4, n-4) &&
         restore({data.data()+68, data.size()-68});
  }
  if (ok) VK_LOG("Vulkan: restored %zu stages and %zu learned pipelines\n",
                  savedStages, savedJobs);
  else VK_LOG("Vulkan: ignoring stale or damaged shader cache\n");
  return learned.size();
}

extern "C" State learned_state(unsigned i, int *packed) {
  const auto &job = learned[i];
  State state = job.state;
  state.program = play_shader(stages[0][job.vertex].source.c_str(),
                              stages[1][job.fragment].source.c_str());
  *packed = job.packed;
  return state;
}

extern "C" void start_learning() { learning = !snapshot.empty(); }

extern "C" void learn_state(State state, int packed) {
  if (!learning || learned.size() >= MaxLearned) return;
  auto pair = pairs[state.program - 1];
  state.program = 0;
  learned.push_back({state, packed, uint32_t(pair.stage[0]), uint32_t(pair.stage[1])});
}

extern "C" void store_shaders() {
  if (!learning || (savedJobs == learned.size() &&
      savedStages == stages[0].size() + stages[1].size())) return;
  std::vector<uint8_t> data(68);
  memcpy(data.data()+4, play_option("VK_PLAY_KEY"), 64);
  auto append = [&](const void *p, size_t n) {
    if (n > MaxFile - data.size()) return false;
    auto bytes = static_cast<const uint8_t *>(p);
    data.insert(data.end(), bytes, bytes+n);
    return true;
  };
  for (const auto &list : stages) {
    uint32_t count = list.size();
    if (list.size() > MaxDraws || !append(&count, 4)) return;
    for (auto &s : list) {
      uint32_t sizes[] = {uint32_t(s.source.size()), uint32_t(s.words.size())};
      if (!append(sizes, sizeof sizes) || !append(s.source.data(), s.source.size()) ||
          !append(s.words.data(), s.words.size()*4)) return;
    }
  }
  for (auto &job : learned)
    if (!append(&job, sizeof job)) return;
  uint32_t crc = png_store::crc32(0, data.data()+4, data.size()-4);
  memcpy(data.data(), &crc, 4);
  VK_LOG("Vulkan: shader snapshot %s (%zu bytes, %zu learned)\n",
          replace_file(snapshot, data) ? "saved" : "failed", data.size(), learned.size());
}

#ifdef __ANDROID__
// Android's Vulkan driver consumes an opaque cache. Only pass back a complete
// blob produced for this physical device and pipeline cache UUID.
#include <vulkan/vulkan.h>
namespace {
constexpr size_t MaxDriverBytes = 64u << 20;
std::string driver_file;
size_t driver_bytes;
}

extern "C" VkResult android_cache_open(VkDevice device, const VkPhysicalDeviceProperties *props,
                                       VkPipelineCache *out) {
  driver_file = std::string(play_option("XDG_CACHE_HOME")) + "/vulkan-driver.bin";
  driver_bytes = 0;
  VkPipelineCacheCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
  if (FILE *f = fopen(driver_file.c_str(), "rb")) {
    long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    rewind(f);
    VkPipelineCacheHeaderVersionOne h;
    uint32_t crc;
    std::vector<uint8_t> data(n >= long(sizeof h + 4) && n <= long(MaxDriverBytes + 4) ? n - 4 : 0);
    bool ok = !data.empty() && fread(&crc, 4, 1, f) == 1 &&
              fread(data.data(), data.size(), 1, f) == 1 &&
              png_store::crc32(0, data.data(), data.size()) == crc;
    fclose(f);
    if (ok) {
      memcpy(&h, data.data(), sizeof h);
      if (h.headerSize == sizeof h && h.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
          h.vendorID == props->vendorID && h.deviceID == props->deviceID &&
          !memcmp(h.pipelineCacheUUID, props->pipelineCacheUUID, VK_UUID_SIZE)) {
        info.initialDataSize = data.size();
        info.pInitialData = data.data();
        if (vkCreatePipelineCache(device, &info, nullptr, out) == VK_SUCCESS) {
          driver_bytes = data.size();
          LOG("Vulkan: restored %zu driver bytes", driver_bytes);
          return VK_SUCCESS;
        }
      }
    }
    LOG("Vulkan: ignoring incompatible or damaged driver cache");
    info.initialDataSize = 0;
    info.pInitialData = nullptr;
  }
  return vkCreatePipelineCache(device, &info, nullptr, out);
}

extern "C" void android_cache_save(VkDevice device, VkPipelineCache cache) {
  size_t n = 0;
  if (vkGetPipelineCacheData(device, cache, &n, nullptr) != VK_SUCCESS ||
      !n || n == driver_bytes || n > MaxDriverBytes) return;
  std::vector<uint8_t> data(4 + n);
  if (vkGetPipelineCacheData(device, cache, &n, data.data() + 4) != VK_SUCCESS ||
      n + 4 != data.size()) return;
  uint32_t crc = png_store::crc32(0, data.data() + 4, n);
  memcpy(data.data(), &crc, 4);
  if (replace_file(driver_file, data)) {
    driver_bytes = n;
    LOG("Vulkan: saved %zu driver bytes", n);
  } else LOG("Vulkan: cannot save driver cache");
}
#endif
