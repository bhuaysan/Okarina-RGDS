// Adapt the PICA translator's GLSL at first use. Unlike the benchmark's
// specializations, every uniform and branch remains live during play.
#include "native.h"
#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
#include <string>
#include <vector>
#include <time.h>

// One line per sample, including pipeline workers during preparation.
static bool tracing = getenv("VK_PLAY_TRACE") != nullptr;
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
  fprintf(stderr, "VK_COST %.3f %s %.3f\n", end, names[cost], start ? end - start : 0.);
}

namespace {
struct Stage {
  std::string source;
  std::vector<uint32_t> words;
};
std::vector<Stage> stages[2];
struct Pair { size_t stage[2]; };
std::vector<Pair> pairs;

std::string convert(const char *text, bool vertex) {
  std::string body = R"(#version 450
layout(std140, binding=3) uniform DrawData {
  vec4 c[96], pica_const[6], pica_fog_lut[64], pica_fog_colour;
  float pica_bias[3];
  vec2 pica_depth, pad0, pica_squash, pad1;
  int pica_b, pad2, pad3, pad4;
  float pica_alpha_ref;
  vec4 pica_buffer, pica_lit, pica_light[16], pica_spec[16], pica_lut_d0[64];
};
)";
  TEST(!strncmp(text, "#version 310 es\n", 16));
  for (const char *p = text + 16; *p;) {
    const char *end = strchr(p, '\n');
    std::string line(p, end ? size_t(end - p) : strlen(p));
    p += line.size() + (end != nullptr);
    if (line.find("pica_tag") != std::string::npos)
      continue;
    if (line.starts_with("uniform sampler2D pica_sampler")) {
      TEST(line.ends_with(";") && line.size() == 32);
      body += "layout(binding=" + line.substr(30, 1) + ") ";
    } else if (line.starts_with("uniform ")) {
      TEST(line.starts_with("uniform vec4 c[96]") ||
           line.find(" pica_") != std::string::npos);
      continue;
    } else if (line.starts_with("in vec4 pica_o") || line.starts_with("out vec4 pica_o")) {
      body += "layout(location=" + line.substr(line.find("pica_o") + 6, 1) + ") ";
    } else if (vertex && line.starts_with("void main()")) {
      line.replace(5, 4, "guest_main");
    }
    body += line + "\n";
  }
  if (vertex)
    body += "void main(){ guest_main(); gl_Position.z = 0.5*(gl_Position.z+gl_Position.w); }\n";
  return body;
}

size_t compile(const char *text, int index) {
  auto &cache = stages[index];
  for (size_t i = 0; i < cache.size(); ++i)
    if (cache[i].source == text) {
      play_cost(StageHit, 0);
      return i;
    }
  play_cost(StageMiss, 0);
  PLAY_START(init);
  static const int initialized = glslang_initialize_process();
  TEST(initialized);
  PLAY_END(CompileCost, init);
  PLAY_START(conversion);
  auto body = convert(text, !index);
  PLAY_END(ConvertCost, conversion);
  PLAY_START(parse);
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
  return cache.size() - 1;
}
} // namespace

int play_shader(const char *vertex, const char *fragment) {
  Pair pair{{compile(vertex, 0), compile(fragment, 1)}};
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
