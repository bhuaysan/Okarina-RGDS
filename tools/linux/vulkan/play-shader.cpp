// Adapt the PICA translator's GLSL at first use. Unlike the benchmark's
// specializations, every uniform and branch remains live during play.
#include "native.h"
#include "app_log.h"
#include "play-glsl.h"
#ifdef __ANDROID__
#include <shaderc/shaderc.h>
#else
#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
#endif
#include <string>
#include <vector>
#include <time.h>

// One line per sample, including pipeline workers during preparation.
static bool tracing = getenv("VK_PLAY_TRACE") != nullptr;
// Keep the preparation burst out of the bounded log ring and before the
// "states prepared" marker. All workers have joined by the start of play.
static bool live_trace;
void play_trace_live() { live_trace = true; }

double play_clock() {
  if (!tracing) return 0;
  timespec t;
  TEST(!clock_gettime(CLOCK_MONOTONIC, &t));
  return 1000. * t.tv_sec + 1e-6 * t.tv_nsec;
}

void play_cost(PlayCost cost, double start) {
  if (!tracing) return;
  static const char *names[] = {"source", "convert", "compile", "spirv", "module",
    "pipeline", "decode", "upload", "upload_wait", "fence", "stage_hit",
    "stage_miss", "pipeline_hit", "pipeline_miss"};
  static_assert(sizeof names / sizeof *names == CostCount);
  double end = play_clock();
  double elapsed = start ? end - start : 0.;
  if (live_trace)
    LOG("VK_COST %.3f %s %.3f", end, names[cost], elapsed);
  else
    fprintf(stderr, "VK_COST %.3f %s %.3f\n", end, names[cost], elapsed);
}

namespace {
struct Stage {
  std::string source;
  std::vector<uint32_t> words;
};
std::vector<Stage> stages[2];
struct Pair { size_t stage[2]; };
std::vector<Pair> pairs;

size_t compile(const char *text, int index, const uint32_t *words = nullptr, size_t count = 0) {
  auto &cache = stages[index];
  for (size_t i = 0; i < cache.size(); ++i)
    if (cache[i].source == text) {
      play_cost(StageHit, 0);
      return i;
    }
  if (words) {
    TEST(index == 1 && count >= 5 && words[0] == 0x07230203);
    cache.push_back({text, std::vector<uint32_t>(words, words + count)});
    play_cost(StageHit, 0);
    return cache.size() - 1;
  }
  play_cost(StageMiss, 0);
  PLAY_START(init);
#ifdef __ANDROID__
  static shaderc_compiler_t compiler = shaderc_compiler_initialize();
  TEST(compiler);
#else
  static const int initialized = glslang_initialize_process();
  TEST(initialized);
#endif
  PLAY_END(CompileCost, init);
  PLAY_START(conversion);
  auto body = play_glsl(text, !index);
  PLAY_END(ConvertCost, conversion);
  PLAY_START(parse);
#ifdef __ANDROID__
  auto result = shaderc_compile_into_spv(compiler, body.data(), body.size(),
      index ? shaderc_fragment_shader : shaderc_vertex_shader, "pica", "main", nullptr);
  TEST(result);
  if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
    LOG("pica: STOP Vulkan shader stage %d: %s", index, shaderc_result_get_error_message(result));
    exit(1);
  }
  PLAY_END(CompileCost, parse);
  size_t bytes = shaderc_result_get_length(result);
  TEST(bytes && bytes % sizeof(uint32_t) == 0);
  cache.push_back({text, std::vector<uint32_t>(bytes / sizeof(uint32_t))});
  memcpy(cache.back().words.data(), shaderc_result_get_bytes(result), bytes);
  shaderc_result_release(result);
#else
  glslang_input_t input{};
  input.language = GLSLANG_SOURCE_GLSL;
  input.stage = index ? GLSLANG_STAGE_FRAGMENT : GLSLANG_STAGE_VERTEX;
  input.client = GLSLANG_CLIENT_VULKAN;
  input.client_version = GLSLANG_TARGET_VULKAN_1_0;
  input.target_language = GLSLANG_TARGET_SPV;
  input.target_language_version = GLSLANG_TARGET_SPV_1_0;
  input.code = body.c_str();
  input.default_version = 450;
  input.default_profile = GLSLANG_NO_PROFILE;
  input.messages = glslang_messages_t(GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT);
  input.resource = glslang_default_resource();
  auto *shader = glslang_shader_create(&input);
  TEST(shader);
  if (!glslang_shader_preprocess(shader, &input) || !glslang_shader_parse(shader, &input)) {
    fprintf(stderr, "pica: STOP Vulkan shader stage %d: %s\n", index, glslang_shader_get_info_log(shader));
    exit(1);
  }
  auto *program = glslang_program_create();
  TEST(program);
  glslang_program_add_shader(program, shader);
  if (!glslang_program_link(program, input.messages)) {
    fprintf(stderr, "pica: STOP Vulkan link: %s\n", glslang_program_get_info_log(program));
    exit(1);
  }
  PLAY_END(CompileCost, parse);
  PLAY_START(generate);
  glslang_program_SPIRV_generate(program, input.stage);
  size_t size = glslang_program_SPIRV_get_size(program);
  TEST(size);
  cache.push_back({text, std::vector<uint32_t>(size)});
  glslang_program_SPIRV_get(program, cache.back().words.data());
  PLAY_END(SpirvCost, generate);
  glslang_program_delete(program);
  glslang_shader_delete(shader);
#endif
  return cache.size() - 1;
}
} // namespace

int play_shader(const char *vertex, const char *fragment) {
  return play_boot_shader(vertex, fragment, nullptr, 0);
}

int play_boot_shader(const char *vertex, const char *fragment, const uint32_t *words, size_t count) {
  Pair pair{{compile(vertex, 0), compile(fragment, 1, words, count)}};
  for (size_t i = 0; i < pairs.size(); ++i)
    if (pairs[i].stage[0] == pair.stage[0] && pairs[i].stage[1] == pair.stage[1])
      return int(i + 1);
  pairs.push_back(pair);
  return int(pairs.size());
}

const uint32_t *play_spirv(int id, int index, size_t *bytes) {
  TEST(id > 0 && size_t(id) <= pairs.size());
  auto &words = stages[index][pairs[id - 1].stage[index]].words;
  *bytes = words.size() * sizeof(uint32_t);
  return words.data();
}

// Development-only recipe capture for matching builds.
extern "C" void save_recipe(State state, int packed) {
  static FILE *out = fopen(getenv("VK_CAPTURE_RECIPES"), "wb");
  TEST(out && state.program > 0);
  TEST(fwrite(&state, sizeof state, 1, out) == 1);
  TEST(fwrite(&packed, sizeof packed, 1, out) == 1);
  for (int i = 0; i < 2; ++i) {
    auto &s = stages[i][pairs[state.program - 1].stage[i]].source;
    uint32_t n = s.size();
    TEST(fwrite(&n, sizeof n, 1, out) == 1 && fwrite(s.data(), 1, n, out) == n);
  }
  TEST(!fflush(out));
}

#include "play-cache.h"
