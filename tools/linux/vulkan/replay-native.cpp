// The benchmark looks up captured shaders and textures. PLUS_VULKAN
// resolves them from the running game, starting with empty caches.
#include "replay-native.h"
#ifdef BOSS_GAME
#include "game.h"
#ifdef PLUS_VULKAN
#include "panel-state.h"
#endif
#include <sched.h>
#endif
#include "egl.h"
#include "gpu-profile.h"
#include "replay.h"
#include "texture.h"
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <unistd.h>
#include <algorithm>
#include <bitset>
#include <string>
#include <vector>
#include <time.h>

namespace boss {
ReplayBuffers *buffers;
bool dual;
static ReplayTimes lower;
static int first_draw;
static bool early;
#ifdef BOSS_GAME
static bool overlap, record_ahead;
static void drain_game();
#endif
static int submitted;
static const uint8_t *output[2][ScreenSlots];
static int destination[2], shown[2];
static bool cropped[2][ScreenSlots];

static int screen_slot(int screen, const uint8_t *address,
                       const uint8_t **initial) {
  for (int slot = 0; slot < ScreenSlots; ++slot) {
    auto &held = output[screen][slot];
    if (held == address)
      return slot;
    if (!held) {
      held = address;
      if (initial)
        *initial = address;
      return slot;
    }
  }
  VK_LOG("pica: STOP Vulkan framebuffer slots exhausted for screen %d\n", screen);
  exit(1);
}
static int drawing = -1;
static double now() {
  timespec t;
  TEST(!clock_gettime(CLOCK_MONOTONIC, &t));
  return t.tv_sec * 1000. + t.tv_nsec / 1e6;
}
// Draw markers require a syscall on the Plus. Keep diagnostic passes
// separate from all replay timings.
static bool profile;
static const char *variant;
struct Guard {
  unsigned mask, bits;
  bool present;
};
static Guard guards[MaxPrograms];
struct Constant {
  unsigned reg, words[4];
};
static std::vector<Constant> constants[MaxPrograms];

[[maybe_unused]] static void read_guards() {
  FILE *f = fopen("vsbench/guards.txt", "r");
  TEST(f);
  unsigned id, mask, bits;
  while (fscanf(f, "%u %u %u", &id, &mask, &bits) == 3) {
    TEST(id < MaxPrograms && !guards[id].present && mask < 2048 &&
         !(bits & ~mask));
    guards[id] = {mask, bits, true};
  }
  TEST(feof(f) && !ferror(f));
  fclose(f);
  if (!strcmp(variant, "fold") || !strcmp(variant, "both")) {
    f = fopen("vsbench/constants.txt", "r");
    TEST(f);
    Constant c;
    while (fscanf(f, "%u %u %u %u %u %u", &id, &c.reg, &c.words[0], &c.words[1],
                  &c.words[2], &c.words[3]) == 6) {
      TEST(id < MaxPrograms && guards[id].present && c.reg >= 89 &&
           c.reg <= 95);
      constants[id].push_back(c);
    }
    TEST(feof(f) && !ferror(f));
    fclose(f);
    for (unsigned i = 0; i < MaxPrograms; ++i)
      TEST(!guards[i].present || !constants[i].empty());
  }
}

static void check_guard(int id, const pica::VshConfig &v) {
  for (const auto &c : constants[id])
    if (memcmp(c.words, v.c[c.reg], sizeof c.words)) {
      VK_LOG("pica: STOP shader %d constant c%u\n", id, c.reg);
      exit(1);
    }
  const auto &g = guards[id];
  float w = v.c[89][3];
  unsigned key = (v.bools & 2046) | (v.c[93][0] == w || v.c[93][1] == w);
  if (!g.present || (key & g.mask) != g.bits) {
    VK_LOG("pica: STOP shader specialization %d key %u\n", id, key);
    exit(1);
  }
}

enum Phase {
  FrameTime,
  Geometry,
  ConfigVS,
  Textures,
  TexGLSL,
  Fragment,
  Catalogue,
  Pack,
  Decode,
  Submit,
  Phases
};
struct Stamp {
  double wall, cpu;
  void split(Phase phase);
};
static Stamp elapsed[Phases];
static int pairs, reads;
static size_t decoded;
static Stamp stamp() {
  if (!profile)
    return {};
  timespec t;
  TEST(!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t));
  return {now(), t.tv_sec * 1000. + t.tv_nsec / 1e6};
}
void Stamp::split(Phase phase) {
  if (!profile)
    return;
  auto t = stamp();
  elapsed[phase].wall += t.wall - wall;
  elapsed[phase].cpu += t.cpu - cpu;
  *this = t;
}
#ifdef BOSS_GAME
// One pair of clocks per pass boundary. Keep per-draw profiling off.
enum Stage { Drain, WaitGL, Record, Queue, Retain, StageCount };
static Stamp sections[FightRecords][StageCount];
static Stamp *section;
static bool section_times;
struct Measure {
  Stage stage;
  Stamp start{};
  static Stamp read() {
    timespec t;
    TEST(!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t));
    return {now(), t.tv_sec * 1000. + t.tv_nsec / 1e6};
  }
  Measure(Stage s) : stage(s) {
    if (section_times)
      start = read();
  }
  ~Measure() {
    if (!section_times)
      return;
    auto stop = read();
    section[stage].wall += stop.wall - start.wall;
    section[stage].cpu += stop.cpu - start.cpu;
  }
};
#endif
static ReplayTimes times;
static double upload, stage;
static bool staged;
static uint32_t pending;
#ifdef PLUS_VULKAN
static Colour active;
static std::vector<Debt> debts;
static int copied_draws;
static unsigned prefix_reads, panel_reads;
#endif
static int rebuilt, vertices;
static bool mixed, keep_commands, refit;
static int refitted;
static int indexed_draws, saved_vertices, packed_vertices, packed_draws;
static kept::Cache meshes;

struct Mesh {
  pica::Attribute attr[12];
  uint32_t count, offset, length, generation, last, index;
  bool packed;
};
static Mesh table[2048];
#ifdef BOSS_GAME
static bool stable;
static uint32_t previous_mesh[2][MaxDraws];
#endif
static uint32_t used, end;
struct Source {
  pica::TexUnit t;
  int id;
};
static std::vector<Source> sources;
#ifdef PLUS_VULKAN
static std::vector<uint8_t> play_pixels;
static int add_image(Texture t, const std::vector<uint8_t> &rgba) {
  auto &s = *buffers->frame;
  constexpr size_t limit = 64u << 20;
  TEST(s.textures < MaxTextures && play_pixels.size() + rgba.size() <= limit);
  // Reserve address space once. Growing the vector during a scene change
  // would copy every previous texture while the next frame waits.
  if (play_pixels.empty()) play_pixels.reserve(limit);
  t.offset = int(play_pixels.size());
  play_pixels.insert(play_pixels.end(), rgba.begin(), rgba.end());
  buffers->textures = play_pixels.data();
  int id = s.textures++;
  s.t[id] = t;
  PLAY_START(beginCost);
  play_upload(id, rgba.data(), rgba.size());
  PLAY_END(UploadCost, beginCost);
  return id;
}
#endif
static int refreshes;
static bool page_filter;
// A bit remains set for the lifetime of the renderer. A positive result
// still requires the exact byte-range test, including all decoded levels.
static std::bitset<1 << 20> texture_pages;
static unsigned writes, skipped_scans;

static bool may_touch_texture(uint32_t addr, uint32_t size) {
  const uint64_t last = (uint64_t(addr) + size - 1) >> 12;
  if (last >= texture_pages.size())
    return true;
  for (uint32_t page = addr >> 12; page <= last; ++page)
    if (texture_pages[page])
      return true;
  return false;
}

static void add_source(const pica::TexUnit &t, int id) {
  if (page_filter) {
    const uint64_t last = (uint64_t(t.addr) + t.bytes - 1) >> 12;
    TEST(t.bytes && last < texture_pages.size());
    for (uint32_t page = t.addr >> 12; page <= last; ++page)
      texture_pages[page] = true;
  }
  sources.push_back({t, id});
}
#ifdef BOSS_CATALOGUE
#include "catalogue.h"
#endif

static void invalidate(uint32_t addr, uint32_t size) {
  meshes.written(addr, size);
  ++writes;
  if (page_filter && !may_touch_texture(addr, size)) {
#ifdef BOSS_CATALOGUE
    // Prove each skipped walk against the original byte test, even when
    // the source would never be sampled again in this recording.
    for (const auto &s : sources)
      TEST(s.id < 0 || addr >= uint64_t(s.t.addr) + s.t.bytes ||
           s.t.addr >= uint64_t(addr) + size);
#endif
    ++skipped_scans;
    return;
  }
  for (auto &s : sources)
    if (s.id >= 0 && addr < uint64_t(s.t.addr) + s.t.bytes &&
        s.t.addr < uint64_t(addr) + size)
      s.id = -1;
}

void written(uint32_t addr, uint32_t size) {
  if (!buffers || !size)
    return;
#ifdef PLUS_VULKAN
  if (pending && addr < active.end() && uint64_t(addr) + size > pending) {
    VK_LOG("pica: STOP write %08x+%x into pending Vulkan colour %08x\n",
            addr, size, pending);
    exit(1);
  }
  replace_range(debts, addr, size);
#endif
  invalidate(addr, size);
}

static int wrap(int w) {
  TEST(w == pica::kWrapRepeat || w == pica::kWrapMirror ||
       w == pica::kWrapEdge);
  return w == pica::kWrapRepeat   ? GL_REPEAT
         : w == pica::kWrapMirror ? GL_MIRRORED_REPEAT
                                  : GL_CLAMP_TO_EDGE;
}

// Reuse a texture only if its sampling state and every decoded mip match.
// Free play can also upload a previously unseen image.
static int texture(const pica::TexUnit &t, const uint8_t *src,
                   size_t *hint) {
  auto same = [&](const Source &s) {
    auto &a = s.t;
    return a.addr == t.addr && a.format == t.format && a.width == t.width &&
           a.height == t.height && a.levels == t.levels &&
           a.min_level == t.min_level && a.min_linear == t.min_linear &&
           a.mag_linear == t.mag_linear && a.mip_linear == t.mip_linear &&
           a.wrap_s == t.wrap_s && a.wrap_t == t.wrap_t;
  };
  // Keep indices, never pointers into the growing source vector. A write
  // invalidates id in place, including sources reached through this hint.
  if (hint && *hint < sources.size()) {
    const auto &s = sources[*hint];
    if (s.id >= 0 && same(s))
      return s.id;
  }
  auto found = std::find_if(sources.begin(), sources.end(), same);
  if (hint)
    *hint = found - sources.begin();
  if (found != sources.end() && found->id >= 0)
    return found->id;
  int min = t.min_linear ? (t.mip_linear ? GL_LINEAR_MIPMAP_LINEAR
                                         : GL_LINEAR_MIPMAP_NEAREST)
                         : (t.mip_linear ? GL_NEAREST_MIPMAP_LINEAR
                                         : GL_NEAREST_MIPMAP_NEAREST);
  Texture key = {int(t.width),
                 int(t.height),
                 min,
                 t.mag_linear ? GL_LINEAR : GL_NEAREST,
                 wrap(t.wrap_s),
                 wrap(t.wrap_t),
                 int(t.min_level),
                 int(t.levels) - 1,
                 0};
  PLAY_START(tDecodeCost);
  auto decode = stamp();
  std::vector<uint8_t> rgba;
  uint32_t off = 0;
  for (uint32_t j = 0; j < t.levels; ++j) {
    auto w = t.width >> j, h = t.height >> j;
    auto at = rgba.size();
    rgba.resize(at + w * h * 4);
    const auto bytes = pica::texture_bytes(t.format, w, h);
#ifdef PLUS_VULKAN
    if (t.format == pica::kTexRGBA8 && bytes && off + bytes <= t.bytes)
      decode_colour(rgba.data() + at, src + off, w, h);
    else
#endif
      TEST(pica::texture_decode(t.format, w, h, src + off, t.bytes - off,
                                rgba.data() + at, true) == pica::TexResult::kOk);
    off += bytes;
  }
  decode.split(Decode);
  PLAY_END(DecodeCost, tDecodeCost);
  decoded += rgba.size();
  ++refreshes;
  for (int id = 0; id < buffers->frame->textures; ++id) {
    const auto &image = buffers->frame->t[id];
    key.offset = image.offset;
    if (memcmp(&key, &image, sizeof key))
      continue;
    const auto *old = buffers->textures + image.offset;
#ifdef PLUS_VULKAN
    // Successive framebuffer copies can share many rows of padding.
    // Reject a changed centre quickly. A hit still requires every byte.
    const size_t mid = rgba.size() / 2;
    if (mid >= 64 && memcmp(rgba.data() + mid, old + mid, 64))
      continue;
#endif
    if (memcmp(rgba.data(), old, rgba.size()))
      continue;
    if (found == sources.end())
      add_source(t, id);
    else
      found->id = id;
    return id;
  }
#if defined(BOSS_CATALOGUE) || defined(PLUS_VULKAN)
  const int id = add_image(key, rgba);
  if (found == sources.end()) add_source(t, id);
  else found->id = id;
  return id;
#endif
  VK_LOG("pica: STOP uncatalogued texture %08x %dx%d\n", t.addr,
          t.width, t.height);
  exit(1);
}

static std::string read_shader(int id, const char *suffix) {
  ++reads;
  auto path = std::to_string(id) + suffix;
  FILE *f = fopen(path.c_str(), "rb");
  TEST(f && !fseek(f, 0, SEEK_END));
  long n = ftell(f);
  TEST(n > 0 && n < 1024 * 1024);
  rewind(f);
  std::string s(n, 0);
  TEST(fread(s.data(), n, 1, f) && !fclose(f));
  return s;
}

// Only the fixed replay has a complete source catalogue. Keep the disk
// lookup as a control with the same comparison order and the same GL keys.
struct ShaderText {
  std::string vert, frag;
};
static std::vector<ShaderText> catalogue;
static void preload_catalogue() {
  double start = now();
  size_t bytes = 0;
  catalogue.resize(MaxPrograms);
  for (int j = 0; j < buffers->states; ++j) {
    int id = buffers->materials[j].state.program;
    TEST(id > 0 && id < MaxPrograms);
    auto &entry = catalogue[id];
    if (!entry.vert.empty())
      continue;
    entry = {read_shader(id, ".vert"), read_shader(id, ".frag")};
    bytes += entry.vert.size() + entry.frag.size();
  }
  printf("catalogue %d %zu %.4f\n", reads, bytes, now() - start);
}

static int match_sources(const char *vert, const char *frag) {
#ifdef PLUS_VULKAN
  return play_shader(vert, frag);
#else
  bool seen[MaxPrograms] = {};
  for (int j = 0; j < buffers->states; ++j) {
    int id = buffers->materials[j].state.program;
    if (seen[id])
      continue;
    seen[id] = true;
    if (catalogue.empty()) {
      if (read_shader(id, ".vert") != vert || read_shader(id, ".frag") != frag)
        continue;
    } else if (catalogue[id].vert != vert || catalogue[id].frag != frag)
      continue;
    return id;
  }
#ifdef BOSS_CATALOGUE
  int next = int(catalogue.size());
  TEST(next > 0 && next < MaxPrograms);
  catalogue.push_back({vert, frag});
  return next;
#endif
  VK_LOG("pica: STOP uncatalogued shader pair\n");
  exit(1);
#endif
}

// The live non-instanced vertex shader already owns the exact translation.
// A different fragment stage does not require translating it a second time.
static bool reuse_vertex;
static int shader(uint32_t pipeline, uint32_t vsid, const pica::Gpu &gpu,
                  const pica::VshConfig &v, const pica::Combiner &c,
                  const char *text, uint8_t alpha) {
  static std::vector<std::pair<uint32_t, int>> ids;
  for (auto [key, id] : ids)
    if (key == pipeline)
      return id;
  ++pairs;
  char *vert, *frag;
  if (reuse_vertex) {
    GLint size = 0;
    glGetShaderiv(vsid, GL_SHADER_SOURCE_LENGTH, &size);
    TEST(size > 1);
    vert = static_cast<char *>(malloc(size));
    TEST(vert);
    GLsizei length = 0;
    glGetShaderSource(vsid, size, &length, vert);
    TEST(length == size - 1);
  } else {
    uint32_t inputs;
    TEST(pica::vsh_glsl(gpu, v, &vert, &inputs) == pica::kNumRegs);
  }
  TEST(pica::combiner_glsl(c, v, text, &frag, alpha, pica::kCountNone) ==
       pica::kNumRegs);
  int id = match_sources(vert, frag);
  free(vert);
  free(frag);
  ids.emplace_back(pipeline, id);
  return id;
}

// The native path has no GLES pipeline ID. The unlit draw checks below
// fix the lighting and counting modes. Cache the remaining inputs to
// vsh_glsl, texunit_glsl and combiner_glsl, excluding uniform values.
// The live shader guard still runs on every hit.
static bool native_keys, compare_keys;
struct VertexKey {
  uint64_t program;
  uint32_t entry, outputs;
  uint8_t mapping[pica::kShaderOutputs], position[4];
};
struct VertexSource {
  VertexKey key;
  std::string source;
  uint32_t inputs;
};
static std::vector<VertexSource> vertex_sources;

static uint32_t vertex_key(const pica::Gpu &gpu, const pica::VshConfig &v,
                           uint32_t *inputs) {
  VertexKey key{};
  key.program = gpu.vsh_program_hash();
  key.entry = v.entry;
  key.outputs = v.outputs;
  memcpy(key.mapping, v.out_reg, sizeof key.mapping);
  memcpy(key.position, v.position, sizeof key.position);
  for (uint32_t i = 0; i < vertex_sources.size(); ++i) {
    auto &source = vertex_sources[i];
    if (source.key.program == key.program && source.key.entry == key.entry &&
        source.key.outputs == key.outputs &&
        !memcmp(source.key.mapping, key.mapping, sizeof key.mapping) &&
        !memcmp(source.key.position, key.position, sizeof key.position)) {
      *inputs = source.inputs;
      return i;
    }
  }
  char *vert;
  PLAY_START(beginCost);
  TEST(pica::vsh_glsl(gpu, v, &vert, inputs) == pica::kNumRegs);
  PLAY_END(SourceCost, beginCost);
  vertex_sources.push_back({key, vert, *inputs});
  free(vert);
  return vertex_sources.size() - 1;
}

struct FragmentKey {
  uint32_t vertex, sources, zeros, semantics;
  pica::TevStage stages[6];
#ifdef PLUS_VULKAN
  uint32_t shape;
  uint8_t lit, normquat[4], view[3];
#endif
  uint8_t coordinates[3][2], colour[4], buffer[2], alpha, fog;
};
struct NativePair {
  FragmentKey key;
  int id;
};

static std::vector<NativePair> native_pairs;
static int native_pair(uint32_t vertex, const pica::VshConfig &v,
                       const pica::Combiner &c, uint32_t units, uint8_t alpha) {
  auto &entries = native_pairs;
  static size_t last;
  FragmentKey key;
  memset(&key, 0, sizeof key);
  key.vertex = vertex;
  key.sources = c.sources;
  key.zeros = c.zeros;
  key.semantics = v.semantics;
  memcpy(key.stages, c.stage, sizeof key.stages);
  memcpy(key.coordinates, v.texcoord, sizeof key.coordinates);
  memcpy(key.colour, v.colour, sizeof key.colour);
  memcpy(key.buffer, c.buffer_input, sizeof key.buffer);
  key.alpha = alpha;
  key.fog = c.fog;
#ifdef PLUS_VULKAN
  if (c.lit) {
    key.lit = 1;
    key.shape = c.lit_shape;
    memcpy(key.normquat, v.normquat, sizeof key.normquat);
    memcpy(key.view, v.view, sizeof key.view);
  }
#endif
  if (!entries.empty() && !memcmp(&entries[last].key, &key, sizeof key))
    return entries[last].id;
  for (size_t i = 0; i < entries.size(); ++i)
    if (!memcmp(&entries[i].key, &key, sizeof key)) {
      last = i;
      return entries[i].id;
    }
  ++pairs;
  PLAY_START(sourceStart);
  char text[4096], *frag;
  if (units)
    TEST(pica::texunit_glsl(c, v, units, text, sizeof text));
  TEST(pica::combiner_glsl(c, v, units ? text : nullptr, &frag, alpha,
                           pica::kCountNone) == pica::kNumRegs);
  PLAY_END(SourceCost, sourceStart);
  int id = match_sources(vertex_sources[vertex].source.c_str(), frag);
  free(frag);
  last = entries.size();
  entries.push_back({key, id});
  return id;
}

static bool layout(const Mesh &m, const pica::Draw &d) {
  if (m.count != d.attributes)
    return false;
  for (uint32_t k = 0; k < d.attributes; k++) {
    auto &a = m.attr[k], &b = d.attr[k];
    if (a.reg != b.reg || a.fixed != b.fixed)
      return false;
    if (a.fixed) {
      if (memcmp(a.value, b.value, sizeof a.value))
        return false;
    } else if (a.type != b.type || a.size != b.size || a.offset != b.offset ||
               a.buffer != b.buffer)
      return false;
  }
  return true;
}

static uint16_t index_at(const uint8_t *list, uint32_t j) {
  uint16_t x;
  memcpy(&x, list + 2 * j, 2);
  return x;
}

// Copy integer arrays without converting them to float on the CPU.
// The scaled Vulkan formats retain the integer magnitude. Fixed inputs
// must match the defaults exactly, including the sign of zero.
static bool packable(const pica::Draw &d) {
  constexpr float defaults[] = {0, 0, 0, 1};
  unsigned seen = 0;
  for (uint32_t k = 0; k < d.attributes; ++k) {
    auto &a = d.attr[k];
    if (a.reg >= 8 || (seen & (1u << a.reg)))
      return false;
    seen |= 1u << a.reg;
    if (a.fixed) {
      if (memcmp(a.value, defaults, sizeof defaults))
        return false;
      continue;
    }
    switch (a.reg) {
    case 0:
      if (a.type != 3 || a.size != 3)
        return false;
      break;
    case 1:
      if (a.type != 0 || a.size != 3)
        return false;
      break;
    case 2:
    case 6:
    case 7:
      if (a.type != 1 || !a.size || a.size > 4)
        return false;
      break;
    case 3:
      if (a.type != 2 || a.size != 2)
        return false;
      break;
    default:
      return false;
    }
  }
  return seen == 255;
}

static void pack_vertices(const pica::Draw &d, const hud::Vertices &m,
                          uint8_t *dst) {
  // Byte4 inputs need an explicit w of one when the array has fewer
  // than four components. Float3 and short2 get z/w defaults on fetch.
  for (uint32_t j = 0; j < d.count; ++j, dst += buffers->packed_stride) {
    uint32_t ix = index_at(m.indices, j) - m.lo;
    uint8_t row[PackedStride] = {};
    for (int reg : {1, 2, 4, 6, 7})
      row[packed_offset[reg] + 3] = 1;
    for (uint32_t k = 0; k < d.attributes; ++k) {
      auto &a = d.attr[k];
      if (a.fixed)
        continue;
      uint32_t bytes = a.size * (a.type == 3 ? 4 : a.type == 2 ? 2 : 1);
      uint32_t pos = ix * d.buffer[a.buffer].stride + a.offset;
      TEST(pos + bytes <= m.bytes[a.buffer]);
      memcpy(row + packed_offset[a.reg], m.array[a.buffer] + pos, bytes);
    }
    memcpy(dst, row, sizeof row);
  }
}

static uint32_t expand(const pica::Draw &d, const hud::Vertices &m,
                       const kept::Arrays *held) {
  bool packed = buffers->packed_stride && packable(d);
  uint32_t stride = packed ? buffers->packed_stride : uint32_t(Stride);
  // The old frame has completed. Refresh a dirty mesh at its former
  // address only if no draw in the current frame still needs those bytes.
  // Generation and layout checks exclude recycled or repurposed entries.
  uint32_t slot = 0;
  if (refit && held && table[held->index_at].generation == held->vertex_at[0] &&
      table[held->index_at].last < uint32_t(buffers->frame->frame) &&
      table[held->index_at].packed == packed &&
      layout(table[held->index_at], d)) {
    slot = held->index_at;
    TEST(table[slot].length == d.count);
    ++refitted;
  } else {
    auto available = [&](uint32_t j) {
      return j < used && table[j].length == d.count &&
             table[j].packed == packed &&
             table[j].last + 1 < uint32_t(buffers->frame->frame);
    };
#ifdef BOSS_GAME
    // Try the same offset seen by the previous command buffer for this
    // uniform bank. Rebuild dirty inputs even if that offset is free.
    if (stable && !drawing) {
      auto &f = *buffers->frame;
      auto prior = previous_mesh[f.frame & 1][f.draws];
      if (available(prior))
        slot = prior;
    }
#endif
    while (slot < used && !available(slot))
      ++slot;
  }
  if (slot == used) {
    TEST(used < std::size(table) &&
         end + d.count * stride <= uint32_t(buffers->capacity));
    table[slot].offset = MaxDraws * Block + end;
#ifdef BOSS_GAME
    table[slot].offset += MaxDraws * Block;
#endif
    end += d.count * stride;
    ++used;
  }
  auto &mesh = table[slot];
  ++mesh.generation;
  mesh.length = d.count;
  mesh.packed = packed;
  mesh.count = d.attributes;
  memcpy(mesh.attr, d.attr, sizeof mesh.attr);
  auto *dst = buffers->mapped + mesh.offset;
  mesh.index = 0;
  if (packed) {
    pack_vertices(d, m, dst);
    rebuilt += d.count;
    return slot;
  }
  // Test the 1100-entry threshold from the Plus boss replay (README.md).
  // The two qualifying draws were slower, so this stays opt-in.
  // Keep the index list in the space saved inside this mesh's allocation.
  uint32_t span = m.hi - m.lo + 1;
  bool indexed = mixed && d.count >= span + 1100;
  if (indexed) {
    TEST(span * Stride + 2 * d.count <= d.count * Stride);
    mesh.index = mesh.offset + span * Stride;
    for (uint32_t j = 0; j < d.count; j++) {
      uint16_t relative = index_at(m.indices, j) - m.lo;
      memcpy(buffers->mapped + mesh.index + 2 * j, &relative, 2);
    }
  }
#ifdef BOSS_GAME
  // Build unpacked meshes in cached RAM and stream them to the
  // coherent mapping. Keep this copy for address changes too.
  if (buffers->shadow)
    dst = buffers->shadow + (mesh.offset - 2 * MaxDraws * Block);
#endif
  uint32_t count = indexed ? span : d.count;
  rebuilt += count;
  for (uint32_t j = 0; j < count; j++, dst += Stride) {
    auto ix = indexed ? j : index_at(m.indices, j) - m.lo;
    for (uint32_t k = 0; k < d.attributes; k++) {
      auto &a = d.attr[k];
      TEST(a.reg < 8);
      float val[4] = {0, 0, 0, 1};
      if (a.fixed)
        memcpy(val, a.value, 16);
      else {
        auto stride = d.buffer[a.buffer].stride;
        unsigned width = 1u << (a.type == 0 ? 0 : a.type - 1);
        TEST(a.type <= 3 && a.size <= 4 &&
             ix * stride + a.offset + width * a.size <= m.bytes[a.buffer]);
        auto *src = m.array[a.buffer] + ix * stride + a.offset;
        for (int l = 0; l < a.size; l++) {
          if (a.type == 3)
            memcpy(val + l, src + 4 * l, 4);
          else if (a.type == 2) {
            int16_t x;
            memcpy(&x, src + 2 * l, 2);
            val[l] = x;
          } else
            val[l] = a.type ? int(src[l]) : int(int8_t(src[l]));
        }
      }
      memcpy(dst + 16 * a.reg, val, 16);
    }
  }
#ifdef BOSS_GAME
  if (buffers->shadow)
    memcpy(buffers->mapped + mesh.offset, dst - count * Stride, count * Stride);
#endif
  return slot;
}

#if defined(BOSS_GAME) || defined(BOSS_CATALOGUE)
// Compare the input registers of vsh_config, combiner_config,
// fragment_ops and texunit_config. The transfer ports require separate
// comparisons of the shader program and active fog table. Float uniforms
// are always live, including specialization guards and HUD classification.
struct DrawState {
  uint32_t regs[0x119 - 0x047], light, shader[16], lut[pica::kFogEntries];
  uint64_t program;
  pica::VshConfig v;
  pica::Combiner c;
  pica::Fog fog;
  pica::Fragment f;
  pica::TexUnit tex[3];
  uint32_t inputs;
  int id;
  size_t source[3];
  int material;
  bool valid;
  bool same(const pica::Gpu &gpu) const {
    // Light uniforms and the D0 table can change outside the cached register ranges.
    return valid && !c.lit &&
           !memcmp(regs, gpu.regs() + 0x047, sizeof regs) &&
           light == gpu.reg(0x1C6) &&
           !memcmp(shader, gpu.regs() + 0x2B0, sizeof shader) &&
           program == gpu.vsh_program_hash() &&
           (!fog.on || (gpu.fog_table_complete() &&
                        !memcmp(lut, gpu.fog_table(), sizeof lut)));
  }
  void remember(const pica::Gpu &gpu) {
    memcpy(regs, gpu.regs() + 0x047, sizeof regs);
    light = gpu.reg(0x1C6);
    memcpy(shader, gpu.regs() + 0x2B0, sizeof shader);
    program = gpu.vsh_program_hash();
    if (fog.on)
      memcpy(lut, gpu.fog_table(), sizeof lut);
    valid = true;
  }
};
// The selector only predicts a slot. DrawState::same checks the full key,
// including fog, even when two draws use the same texture addresses.
static bool reuse_state, state_table;
static struct DrawSet {
  DrawState entries[4];
  uint32_t selector[4], seen[4];
} draw_sets[32];
static DrawState &select_state(const pica::Gpu &gpu, bool &repeat) {
  auto &sets = draw_sets;
  if (!state_table) {
    auto &last = sets[0].entries[0];
    repeat = reuse_state && last.same(gpu);
    return last;
  }
  uint32_t h = gpu.reg(0x085) ^ (gpu.reg(0x095) * 31u);
  h ^= gpu.reg(0x0C0) + gpu.reg(0x0C2) * 17u;
  h ^= gpu.reg(0x2B0) * 53u + gpu.reg(0x104);
  auto &set = sets[(h * 2654435761u) >> 27];
  static uint32_t stamp;
  ++stamp;
  unsigned oldest = 0;
  for (unsigned i = 0; i < 4; ++i) {
    if (set.selector[i] == h && set.entries[i].same(gpu)) {
      repeat = true;
      set.seen[i] = stamp;
      return set.entries[i];
    }
    if (set.seen[i] < set.seen[oldest])
      oldest = i;
  }
  repeat = false;
  set.selector[oldest] = h;
  set.seen[oldest] = stamp;
  return set.entries[oldest];
}
static unsigned state_hits, state_total;
#endif

void draw(const pica::Gpu &gpu, const pica::Draw &d,
          const pica::Framebuffer &fb, const uint8_t *vram,
          const uint8_t *linear, targets::Targets &targets, vshader::Cache &vs,
          fshader::Cache &fs, hud::Classifier &hud, const uint32_t *depth,
          const uint32_t *factors, const uint32_t *eq) {
  auto &frame = *buffers->frame;
  auto drawTime = stamp();
  TEST(frame.draws < MaxDraws && d.count && d.count <= 65536);
  const bool bottom = fb.height == 320;
  TEST((bottom ? dual : fb.height == 400) && (fb.width == 240 || fb.width == 480));
#ifdef PLUS_VULKAN
  // The title can populate both buffers of one screen in a single
  // record. Complete the old pass before recycling its command buffer.
  if (!pending && destination[bottom] >= 0) {
    const uint8_t *initial[2] = {};
    submit_screens(destination, shown, initial);
    finish_top();
    destination[0] = destination[1] = -1;
    submitted = -1;
  }
#else
  TEST(!(bottom ? lower : times).calls);
#endif
  TEST(drawing == -1 || drawing == int(bottom));
  drawing = bottom;
  TEST(!pending || pending == fb.colour_addr);
  const int cull = d.cull == 1 ? 2 : int(bool(d.cull));
#ifdef PLUS_VULKAN
  auto &vp = frame.viewport[frame.draws];
  const int divisor = fb.width == 240 ? 1 : 2;
  vp[0] = d.viewport_x * PanelScale / divisor;
  vp[1] = d.viewport_y * PanelScale;
  vp[2] = int(d.viewport_w) * PanelScale / divisor;
  vp[3] = int(d.viewport_h) * PanelScale;
  TEST(vp[2] > 0 && vp[3] > 0);
#else
  TEST(!d.viewport_x && !d.viewport_y && d.viewport_w == fb.width &&
       d.viewport_h == fb.height && d.cull != 1);
#endif
  if (!pending) {
    if (early && first_draw && destination[!bottom] >= 0) {
      double begin = now();
      int other = !bottom;
#ifdef BOSS_GAME
      Measure measure(Queue);
#endif
      submit_first(other, destination[other]);
      (other ? lower : times).render += now() - begin;
      submitted = other;
    }
    TEST(dual || targets.bind(gpu) == pica::kNumRegs);
    pending = fb.colour_addr;
#ifdef PLUS_VULKAN
    active = {pending, fb.width, fb.height, false};
    copied_draws = -1;
    replace_range(debts, pending, active.end() - pending);
#endif
  } else
    TEST(dual || targets.redraw(gpu));
  auto at = [&](uint32_t addr, uint32_t bytes) {
    TEST(!targets.owes(addr, bytes));
    if (addr >= pica::kVramPhysical &&
        uint64_t(addr - pica::kVramPhysical) + bytes <= pica::kVramBytes)
      return vram + (addr - pica::kVramPhysical);
    TEST(addr >= targets::kFcramPhysical &&
         uint64_t(addr - targets::kFcramPhysical) + bytes <=
             targets::kFcramBytes);
    return linear + (addr - targets::kFcramPhysical);
  };
  const auto *held = meshes.find(d);
  bool hit = held && meshes.good(*held) &&
             held->vertex_at[0] == table[held->index_at].generation &&
             layout(table[held->index_at], d);
  hud::Vertices m = {at(d.index_addr, d.count * 2), d.count, 65535, 0, {}, {}};
  if (hit) {
    m.lo = held->lo;
    m.hi = held->hi;
  } else
    for (uint32_t j = 0; j < d.count; j++) {
      uint32_t ix = index_at(m.indices, j);
      m.lo = std::min(m.lo, ix);
      m.hi = std::max(m.hi, ix);
    }
  for (uint32_t b = 0; b < 12; b++)
    if (d.buffer[b].used) {
      auto &a = d.buffer[b];
      m.bytes[b] = (m.hi - m.lo + 1) * a.stride;
      TEST(uint64_t(a.addr) + m.lo * a.stride <= UINT32_MAX);
      m.array[b] = at(a.addr + m.lo * a.stride, m.bytes[b]);
    }
  uint32_t mesh;
  if (hit)
    mesh = held->index_at;
  else {
    mesh = expand(d, m, held);
    uint32_t generation[12] = {table[mesh].generation};
    meshes.put(d, m.lo, m.hi, mesh, generation);
  }
#ifdef BOSS_GAME
  if (stable && !bottom)
    previous_mesh[frame.frame & 1][frame.draws] = mesh;
#endif
  table[mesh].last = frame.frame;
  vertices += d.count;
  drawTime.split(Geometry);
#if defined(BOSS_GAME) || defined(BOSS_CATALOGUE)
  bool repeat;
  auto &state = select_state(gpu, repeat);
  state_hits += repeat;
  ++state_total;
  auto &v = state.v;
  auto &c = state.c;
  auto &fog = state.fog;
  auto &f = state.f;
  auto &inputs = state.inputs;
  auto &id = state.id;
  auto &tex_units = state.tex;
#else
  constexpr bool repeat = false;
  pica::VshConfig v;
  pica::Combiner c;
  pica::Fog fog;
  pica::Fragment f;
  pica::TexUnit tex_units[3];
  uint32_t inputs;
  int id;
#endif
  size_t *source_hint = nullptr;
  int *material_hint = nullptr;
#if defined(BOSS_GAME) || defined(BOSS_CATALOGUE)
  if (state_table) {
    source_hint = state.source;
    material_hint = &state.material;
  }
#endif
  uint32_t vsid = 0, fed = 0, vertex = 0;
  if (repeat) {
    memcpy(v.c, gpu.vsh_floats(), sizeof v.c);
  } else {
    TEST(pica::vsh_config(gpu, &v) == pica::kNumRegs);
    TEST(pica::combiner_config(gpu, &c) == pica::kNumRegs);
    TEST(pica::fragment_ops(gpu) == pica::kNumRegs);
    TEST(pica::fragment_config(gpu, &f) == pica::kNumRegs);
    // With the Never alpha function every fragment is discarded, including
    // the title demo's draw whose texture unit is disabled.
    if (!f.alpha_func) {
#if defined(BOSS_GAME) || defined(BOSS_CATALOGUE)
      state.valid = false;
#endif
      return;
    }
    TEST(pica::fog_config(gpu, &fog) == pica::kNumRegs);
    c.fog = fog.on;
#ifdef PLUS_VULKAN
    TEST(!c.lit || !c.lit_light[1][3] || pica::combiner_lit_mapped(c, v));
#else
    TEST(!c.lit);
#endif
    TEST(!c.unknown_rgb &&
         pica::lighting_off_shown(c, f) == pica::kNumRegs);
    if (native_keys)
      vertex = vertex_key(gpu, v, &inputs);
    if (!native_keys || compare_keys) {
      uint32_t gl_inputs;
      TEST(vs.get(gpu, v, &vsid, &gl_inputs) == pica::kNumRegs);
      TEST(!native_keys || gl_inputs == inputs);
      inputs = gl_inputs;
    }
  }
  for (uint32_t k = 0; k < d.attributes; k++)
    fed |= 1u << d.attr[k].reg;
  TEST(!(inputs & ~fed));
  drawTime.split(ConfigVS);
  const uint32_t units = c.sources >> pica::kSrcTexture0 & 7;
  int tex[3] = {-1, -1, -1};
  float bias[3] = {};
  for (int j = 0; j < 3; j++)
    if (units >> j & 1) {
      auto &t = tex_units[j];
      uint8_t uv[2];
      if (!repeat)
        TEST(pica::texunit_config(gpu, j, &t) == pica::kNumRegs &&
             pica::texunit_coords(v, j, uv));
      targets::Patch patch;
      TEST(targets.sync_texture(t, &patch) && !patch.fbo);
      tex[j] = texture(t, at(t.addr, t.bytes),
                       source_hint ? source_hint + j : nullptr);
      bias[j] = t.bias;
    }
  drawTime.split(Textures);
  if (!repeat) {
    id = 0;
    if (native_keys)
      id = native_pair(vertex, v, c, units, f.alpha_func);
    if (!native_keys || compare_keys) {
      char text[4096];
      if (units)
        TEST(pica::texunit_glsl(c, v, units, text, sizeof text));
      drawTime.split(TexGLSL);
      fshader::Program program;
      TEST(fs.get(c, v, vsid, units ? text : nullptr, &program, f.alpha_func,
                  pica::kCountNone, &vs, false) == pica::kNumRegs);
      drawTime.split(Fragment);
      int gl_id = shader(program.id(), vsid, gpu, v, c, units ? text : nullptr,
                         f.alpha_func);
      TEST(!native_keys || id == gl_id);
      id = gl_id;
    }
#if defined(BOSS_GAME) || defined(BOSS_CATALOGUE)
    if (reuse_state)
      state.remember(gpu);
#endif
  }
  if (variant)
    check_guard(id, v);
  drawTime.split(Catalogue);
#ifdef PLUS_VULKAN
  if (active.width != fb.width || active.height != fb.height) {
    VK_LOG("pica: STOP Vulkan colour dimensions changed within pass\n");
    exit(1);
  }
  active.unknown |= d.colour_write[3] && c.unknown_alpha;
#endif
  int mask = 0;
  for (int k = 0; k < 4; k++)
    if (d.colour_write[k] && !(k == 3 && c.unknown_alpha))
      mask |= 1 << k;
  auto matches = [&](int slot) {
    auto &mat = buffers->materials[slot];
    auto &s = mat.state;
    if (s.program != id || memcmp(mat.tex, tex, sizeof tex) || s.mask != mask ||
        s.mode != (d.primitive == pica::Primitive::kTriangles
                       ? GL_TRIANGLES
                       : GL_TRIANGLE_STRIP) ||
        s.depth != int(d.depth_test ? depth[d.depth_func] : GL_ALWAYS) ||
        s.cull != cull || s.write != d.depth_write ||
        s.blend != f.blend)
      return false;
    return !f.blend ||
        (s.sr == int(factors[f.src[0]]) && s.dr == int(factors[f.dst[0]]) &&
         s.sa == int(factors[f.src[1]]) && s.da == int(factors[f.dst[1]]) &&
         s.eq == int(eq[f.eq[0]]) && s.ae == int(eq[f.eq[1]]));
  };
  // The draw and the current texture contents can change independently
  // of the decoded state. Recheck every binding even on a state hit.
  int slot = material_hint ? *material_hint : 0;
  if (slot >= buffers->states || !matches(slot)) {
    slot = 0;
    while (slot < buffers->states && !matches(slot))
      ++slot;
  }
#if defined(BOSS_CATALOGUE) || defined(PLUS_VULKAN)
  if (slot == buffers->states) {
    State s = {id, d.primitive == pica::Primitive::kTriangles ? GL_TRIANGLES : GL_TRIANGLE_STRIP,
               cull, int(d.depth_test ? depth[d.depth_func] : GL_ALWAYS),
               int(d.depth_write), int(f.blend), GL_ONE, GL_ZERO, GL_ONE, GL_ZERO,
               GL_FUNC_ADD, GL_FUNC_ADD, mask};
    if (f.blend) {
      s.sr = factors[f.src[0]];
      s.dr = factors[f.dst[0]];
      s.sa = factors[f.src[1]];
      s.da = factors[f.dst[1]];
      s.eq = eq[f.eq[0]];
      s.ae = eq[f.eq[1]];
    }
#ifdef PLUS_VULKAN
    play_material(slot, s, tex);
#else
    add_material(s, tex);
#endif
  }
#ifdef BOSS_CATALOGUE
  observe(id, v);
#endif
#endif
  TEST(slot < buffers->states);
  if (material_hint)
    *material_hint = slot;
  int i = frame.draws++;
#ifdef PLUS_VULKAN
  memcpy(frame.blend[i], f.colour, sizeof f.colour);
#endif
  buffers->slots[i] = slot;
  buffers->offsets[i] = table[mesh].offset;
  frame.d[i].count = d.count;
  frame.d[i].index = table[mesh].index;
  buffers->packed[i] = table[mesh].packed;
  if (table[mesh].packed) {
    packed_draws++;
    packed_vertices += d.count;
  }
  if (frame.d[i].index) {
    indexed_draws++;
    saved_vertices += d.count - (m.hi - m.lo + 1);
  }
  // Keep the bottom bindings stable when the upper draw count changes.
#ifdef PLUS_VULKAN
  int uniform = i;
#else
  int uniform = i - first_draw + (bottom ? LowerUniform : 0);
  TEST(uniform < (bottom ? int(MaxDraws)
                  : dual ? int(LowerUniform)
                         : int(MaxDraws)));
#endif
#ifdef BOSS_GAME
  if (overlap && (frame.frame & 1))
    uniform += MaxDraws;
#endif
  frame.d[i].uniform = uniform * Block;
  auto *u = buffers->mapped + frame.d[i].uniform;
  memcpy(u, v.c, sizeof v.c);
  memcpy(u + 96 * 16, c.constant, sizeof c.constant);
  if (fog.on) {
    memcpy(u + 102 * 16, fog.lut, sizeof fog.lut);
    float colour[] = {fog.colour[0], fog.colour[1], fog.colour[2],
                      fog.flip ? 1.f : 0.f};
    memcpy(u + 166 * 16, colour, sizeof colour);
  }
  for (int j = 0; j < 3; j++)
    memcpy(u + (167 + j) * 16, bias + j, 4);
  float z[] = {d.depth_scale, d.depth_offset}, squash[2] = {},
        ref = f.alpha_ref;
  if ((pipeline::levers & pipeline::kLeverHud) && hud::top_2d(fb.width, fb.height, v))
    hud::squash_of(hud.classify(gpu, v, d, m), squash);
  memcpy(u + 170 * 16, z, 8);
  memcpy(u + 171 * 16, squash, 8);
  memcpy(u + 172 * 16, &v.bools, 4);
  memcpy(u + 173 * 16, &ref, 4);
#ifdef PLUS_VULKAN
  memcpy(u + 174 * 16, c.buffer_colour, sizeof c.buffer_colour);
  if (c.lit) {
    memcpy(u + 175 * 16, c.lit_primary, sizeof c.lit_primary);
    memcpy(u + 176 * 16, c.lit_light, sizeof c.lit_light);
    memcpy(u + 192 * 16, c.lit_spec, sizeof c.lit_spec);
    memcpy(u + 208 * 16, c.lit_lut, sizeof c.lit_lut);
  }
#endif
  drawTime.split(Pack);
}

static GLuint shared_texture;

static GLuint import_color(ReplayBuffers &b, int height = Height) {
  EGLDisplay display = eglGetCurrentDisplay();
  const char *extensions = eglQueryString(display, EGL_EXTENSIONS);
#ifdef __ANDROID__
  (void)height;
  TEST(extensions && strstr(extensions, "EGL_ANDROID_image_native_buffer") &&
       strstr(extensions, "EGL_ANDROID_get_native_client_buffer"));
#else
  TEST(extensions && strstr(extensions, "EGL_EXT_image_dma_buf_import_modifiers"));
#endif
  auto create = reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(
      eglGetProcAddress("eglCreateImageKHR"));
  auto destroy = reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(
      eglGetProcAddress("eglDestroyImageKHR"));
  auto bind = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(
      eglGetProcAddress("glEGLImageTargetTexture2DOES"));
  TEST(create && destroy && bind);
#ifdef __ANDROID__
  auto client = reinterpret_cast<PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC>(
      eglGetProcAddress("eglGetNativeClientBufferANDROID"));
  TEST(client && b.panel);
  EGLClientBuffer buffer = client(b.panel);
  TEST(buffer);
  EGLImageKHR image = create(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, buffer, nullptr);
  b.panel = nullptr;
#else
  // R8G8B8A8 in memory is DRM_FORMAT_ABGR8888 on the little-endian Plus.
  constexpr EGLint abgr = 'A' | 'B' << 8 | '2' << 16 | '4' << 24;
  const EGLint attr[] = {EGL_WIDTH,
                         Width,
                         EGL_HEIGHT,
                         height,
                         EGL_LINUX_DRM_FOURCC_EXT,
                         abgr,
                         EGL_DMA_BUF_PLANE0_FD_EXT,
                         b.fd,
                         EGL_DMA_BUF_PLANE0_OFFSET_EXT,
                         b.offset,
                         EGL_DMA_BUF_PLANE0_PITCH_EXT,
                         b.pitch,
                         EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT,
                         0,
                         EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT,
                         0,
                         EGL_NONE};
  EGLImageKHR image =
      create(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attr);
  TEST(close(b.fd) == 0);
  b.fd = -1;
#endif
  if (image == EGL_NO_IMAGE_KHR) {
    VK_LOG("pica: STOP EGL panel import 0x%x\n", eglGetError());
    exit(1);
  }
  GLuint texture;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  bind(GL_TEXTURE_2D, image);
  // The DS box filter uses texelFetch with no sampler object. Imported
  // images have just level zero and need a non-mipmapped min filter.
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  TEST(!glGetError());
  TEST(destroy(display, image));
  glBindTexture(GL_TEXTURE_2D, 0);
  return texture;
}

static bool try_read_pixels(GLuint texture, uint32_t w, uint32_t h,
                        std::vector<uint8_t> &rgb) {
  GLint old;
  GLuint fb;
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &old);
  glGenFramebuffers(1, &fb);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
  glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                         GL_TEXTURE_2D, texture, 0);
  bool ok = glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  if (ok) glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgb.data());
  glBindFramebuffer(GL_READ_FRAMEBUFFER, old);
  glDeleteFramebuffers(1, &fb);
  return glGetError() == GL_NO_ERROR && ok;
}

static void read_pixels(GLuint texture, uint32_t w, uint32_t h,
                        std::vector<uint8_t> &rgb) {
  TEST(try_read_pixels(texture, w, h, rgb));
}

static void wait_on_gpu(int fd) {
  EGLDisplay display = eglGetCurrentDisplay();
  static auto create = reinterpret_cast<PFNEGLCREATESYNCKHRPROC>(
      eglGetProcAddress("eglCreateSyncKHR"));
  static auto wait = reinterpret_cast<PFNEGLWAITSYNCKHRPROC>(
      eglGetProcAddress("eglWaitSyncKHR"));
  static auto destroy = reinterpret_cast<PFNEGLDESTROYSYNCKHRPROC>(
      eglGetProcAddress("eglDestroySyncKHR"));
  TEST(create && wait && destroy);
  // EGL takes ownership of fd on import.
  const EGLint attr[] = {EGL_SYNC_NATIVE_FENCE_FD_ANDROID, fd, EGL_NONE};
  EGLSyncKHR sync = create(display, EGL_SYNC_NATIVE_FENCE_ANDROID, attr);
  TEST(sync != EGL_NO_SYNC_KHR);
  TEST(wait(display, sync, 0) == EGL_TRUE);
  TEST(destroy(display, sync));
}

static void verify_top(const void *pixels) {
  const int w = Width, h = Height;

  auto path = std::to_string(buffers->frame->frame) + ".stream.rgba";
  FILE *f = fopen(path.c_str(), "rb");
  std::vector<uint8_t> ref(w * h * 4);
  TEST(f && fread(ref.data(), ref.size(), 1, f) && !fclose(f));
  std::vector<uint8_t> imported;
  if (shared_texture) {
    imported.resize(w * h * 4);
    read_pixels(shared_texture, w, h, imported);
    pixels = imported.data();
  }
  auto *p = static_cast<const uint8_t *>(pixels);
  int changed = 0, over = 0, max = 0;
  for (size_t i = 0; i < ref.size(); i += 4) {
    int delta = 0;
    for (int j = 0; j < 3; j++)
      delta = std::max(delta, abs(p[i + j] - ref[i + j]));
    changed += delta != 0;
    over += delta > 2;
    max = std::max(max, delta);
  }
  printf("origin %d %d %d %d\n", buffers->frame->frame, changed, over, max);
}

uint32_t transfer(uint32_t address, uint32_t texture, uint32_t w, uint32_t h) {
  TEST(address == pending && pending && w == unsigned(Width) && h == unsigned(Height) &&
       !times.calls);
  auto submit = stamp();
  const void *pixels = render_top(&times);
  submit.split(Submit);
  if (times.sync_fd >= 0)
    wait_on_gpu(times.sync_fd);
  if (!shared_texture && getenv("VERIFY"))
    verify_top(pixels);
  pending = 0;
  drawing = -1;
  if (shared_texture)
    return shared_texture;
  double start = now();
  if (staged) {
    // Let GLES tile from ordinary RAM after one sequential read of the mapping.
    static std::vector<uint8_t> rgba;
    rgba.resize(w * h * 4);
    memcpy(rgba.data(), pixels, rgba.size());
    pixels = rgba.data();
    stage = now() - start;
  }
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                  pixels);
  TEST(!glGetError());
  upload = now() - start;
  return texture;
}

#ifdef BOSS_GAME
// The lower panel has two guest addresses. Keep their saved BGR uploads
// in slots 0 and 1. The others hold completed, fully cleared draw passes.
// Every input is checked, including the resolved bytes of recycled meshes.
// The material index identifies immutable descriptors, textures and shaders.
static struct LowerCache {
  struct Entry {
    std::vector<uint8_t> key;
    unsigned stamp;
  } entries[MaxPanelImages];
  std::vector<uint8_t> key;
  int physical[2] = {0, 1};
  bool enabled;
  unsigned hits, lookups;

  void append(const void *p, size_t n) {
    auto *bytes = static_cast<const uint8_t *>(p);
    key.insert(key.end(), bytes, bytes + n);
  }

  int resolve(int logical, int first) {
    ++lookups;
    key.clear();
    for (int i = first; i < buffers->frame->draws; ++i) {
      auto &d = buffers->frame->d[i];
      TEST(!d.index);
      int header[] = {buffers->slots[i], d.count, buffers->packed[i]};
      append(header, sizeof header);
      append(buffers->mapped + d.uniform, Block);
      append(buffers->mapped + buffers->offsets[i],
             size_t(d.count) *
                 (buffers->packed[i] ? int(PackedStride) : int(Stride)));
    }
    int victim = -1;
    for (int i = 2; i < MaxPanelImages; ++i) {
      auto &e = entries[i];
      if (e.stamp && e.key == key) {
        ++hits;
        e.stamp = lookups;
        physical[logical] = i;
        return -1;
      }
      if (i != physical[1 - logical] &&
          (victim < 0 || e.stamp < entries[victim].stamp))
        victim = i;
    }
    TEST(victim >= 0);
    entries[victim].key = key;
    entries[victim].stamp = lookups;
    physical[logical] = victim;
    return victim;
  }
} lower_cache;
#endif

void display_transfer(const pica::Transfer &t, uint32_t src,
                      const uint8_t *dst) {
  // At the Plus 2x scale the upper target already has the destination
  // width. Both transfers fetch one texel and reverse the row order.
  bool bottom = t.in_h == 320;
  // The title crops the first half of a wide attachment. Keep the
  // visible extent with the address until FBINFO selects it.
  const bool crop = t.flags == 0x1004 && t.in_w == 480 && t.out_w == 240;
  const bool full = t.in_w == t.out_w &&
                    ((t.in_w == 240 && t.flags == 0x1000) ||
                     (t.in_w == 480 && t.flags == 0x1001000));
  if (!dst || !pending || pending != src || drawing != int(bottom) ||
      (!bottom && t.in_h != 400) || t.in_h != t.out_h || (!crop && !full)) {
    fprintf(stderr,
            "pica: STOP Vulkan DisplayTransfer %ux%u to %ux%u flags %08x src "
            "%08x pending %08x\n",
            t.in_w, t.in_h, t.out_w, t.out_h, t.flags, src, pending);
    exit(1);
  }
  destination[bottom] = screen_slot(bottom, dst, nullptr);
  cropped[bottom][destination[bottom]] = crop;
#ifdef BOSS_GAME
  // With two recordings a miss always resets the one not submitted
  // last. A hit only selects a buffer. Delay the wait until both the
  // CPU and the GPU have finished, before any new submission.
  auto wait_previous = [] {
    drain_game();
    Measure measure(WaitGL);
    glFinish();
  };
  if (overlap && !record_ahead && !first_draw)
    wait_previous();
  if (bottom && lower_cache.enabled) {
    // The upper submit already drained all older work. Its fence is
    // still signalled by submit_screens when the lower pass is reused.
    TEST(first_draw && submitted == 0);
    Measure measure(Retain);
    destination[1] = lower_cache.resolve(destination[1], first_draw);
  }
#endif
  if (destination[bottom] >= 0) {
#ifdef BOSS_GAME
    Measure measure(Record);
#endif
    record_screen(bottom, destination[bottom], first_draw,
                  bottom ? &lower : &times);
  }
#ifdef BOSS_GAME
  if (record_ahead && !first_draw)
    wait_previous();
#endif
#ifdef PLUS_VULKAN
  for (auto &d : debts)
    if (d.screen == bottom && d.slot == destination[bottom])
      d.slot = -1;
  if (copied_draws != buffers->frame->draws)
    debts.push_back({active, pending, active.end(), bottom, destination[bottom]});
#endif
  first_draw = buffers->frame->draws;
  pending = 0;
  drawing = -1;
}

[[maybe_unused]] static void verify(uint32_t k, int screen, GLuint texture,
                                    uint32_t w, uint32_t h) {
  std::vector<uint8_t> rgb(w * h * 4);
  if (dual) {
    memcpy(rgb.data(), read_screen(screen, shown[screen]), rgb.size());
    for (size_t i = 3; i < rgb.size(); i += 4)
      TEST(rgb[i] == 255);
    if (!screen) {
      // The reference trace is the render of this guest frame, while
      // FBINFO still selects the other framebuffer for display.
      const uint8_t *written = read_screen(0, destination[0]);
      std::vector<uint8_t> original(rgb.size());
      for (uint32_t y = 0; y < h; ++y)
        memcpy(original.data() + y * w * 4, written + (h - 1 - y) * w * 4,
               w * 4);
      verify_top(original.data());
    }
  } else
    read_pixels(texture, w, h, rgb);
  auto path = std::to_string(k) + "." + std::to_string(screen) +
              (getenv("CHECK_HANDOFF") ? ".dma.rgba" : ".live.rgba");
  if (buffers && getenv("CHECK_HANDOFF")) {
    auto saved = path + ".cached";
    FILE *other = fopen(saved.c_str(), shared_texture ? "rb" : "wb");
    TEST(other);
    if (shared_texture) {
      std::vector<uint8_t> expected(rgb.size());
      TEST(fread(expected.data(), expected.size(), 1, other));
      TEST(expected == rgb);
    } else {
      TEST(getenv("CACHED_RGBA"));
      TEST(fwrite(rgb.data(), rgb.size(), 1, other));
    }
    TEST(!fclose(other));
  }
  FILE *f = fopen(path.c_str(), buffers ? "rb" : "wb");
  TEST(f);
  if (!buffers)
    TEST(fwrite(rgb.data(), rgb.size(), 1, f));
  else {
    std::vector<uint8_t> ref(rgb.size());
    TEST(fread(ref.data(), ref.size(), 1, f));
    int max = 0, over = 0, changed = 0;
    for (size_t i = 0; i < rgb.size(); i += 4) {
      int delta = 0;
      for (int j = 0; j < 3; j++)
        delta = std::max(delta, abs(rgb[i + j] - ref[i + j]));
      changed += delta != 0;
      over += delta > 2;
      max = std::max(max, delta);
    }
    printf("rgb %u %d %d %d %d\n", k, screen, changed, over, max);
  }
  TEST(!fclose(f));
}

static void configure(ReplayBuffers *b) {
  buffers = b;
  profile = getenv("PROFILE_DRAWS") != nullptr;
  if (b && getenv("PRELOAD_GLSL"))
    preload_catalogue();
  reuse_vertex = b && getenv("REUSE_VERTEX_GLSL");
#ifdef PLUS_VULKAN
  reuse_vertex = true;
#else
  TEST(!reuse_vertex || !catalogue.empty());
#endif
  native_keys = b && play_option("NATIVE_KEYS");
  compare_keys = b && getenv("COMPARE_KEYS");
  TEST(!compare_keys || native_keys);
  keep_commands = b && play_option("KEEP_COMMANDS");
  refit = b && getenv("REFIT_MESH");
  bool pair = keep_commands && play_option("SECOND_COMMAND");
  TEST(!refit || pair);
#ifdef PLUS_VULKAN
  TEST(dual && native_keys && pair && !compare_keys && !refit && !variant);
#else
  TEST(!native_keys || (variant && pair && !refit));
  TEST(!dual || (native_keys && !compare_keys && !count_gpu &&
                 !getenv("CHECK_HANDOFF") && !strcmp(variant, "both")));
#endif
  mixed = b && getenv("MIXED_INDEX");
  TEST(!mixed || reuse_vertex);
  bool packing = b && b->packed_stride;
  TEST(!packing || (reuse_vertex && !mixed));
  staged = b && getenv("STAGE_RGBA");
  bool cached = b && getenv("CACHED_RGBA");
  TEST(!cached || !staged);
  if (b && b->fd >= 0)
    shared_texture = import_color(*b);
  bool sync = shared_texture && getenv("DMA_SYNC");
  if (sync) {
    auto ext = eglQueryString(eglGetCurrentDisplay(), EGL_EXTENSIONS);
    TEST(ext && strstr(ext, "EGL_ANDROID_native_fence_sync") &&
         strstr(ext, "EGL_KHR_wait_sync"));
  }
  TEST(!variant || (packing && b->packed_stride == PackedStride));
  early = play_option("SUBMIT_FIRST") != nullptr;
  TEST(!early || dual);
}

static void begin_frame(ReplayBuffers *b, uint32_t k) {
  times = {};
  lower = {};
  first_draw = 0;
  submitted = -1;
  destination[0] = destination[1] = -1;
  upload = stage = 0;
  rebuilt = vertices = refreshes = refitted = 0;
  indexed_draws = saved_vertices = packed_draws = packed_vertices = 0;
  if (b) {
    b->frame->frame = k;
    b->frame->draws = 0;
  }
  pairs = reads = decoded = 0;
  std::fill_n(elapsed, Phases, Stamp{});
  gpu_frame = k;
}

#ifndef BOSS_GAME
static void run(ReplayBuffers *b) {
  configure(b);
  bool sync = shared_texture && getenv("DMA_SYNC");
  bool packing = b && b->packed_stride;
  bool cached = b && getenv("CACHED_RGBA");
  bool pair = keep_commands && play_option("SECOND_COMMAND");
  const char *name = "gl";
  if (b) {
    name = native_keys      ? (!strcmp(variant, "address") ? "native" : variant)
           : refit          ? "refit"
           : pair           ? "pair"
           : keep_commands  ? "keep"
           : variant        ? variant
           : packing        ? (b->packed_stride == Stride ? "padded" : "packed")
           : mixed          ? "mixed"
           : sync           ? "sync"
           : shared_texture ? "dma"
           : cached         ? "cached"
           : staged         ? "staged"
                            : "vk";
    if (!packing && !mixed && sync)
      name = reuse_vertex ? "reuse" : !catalogue.empty() ? "preload" : "sync";
  }
  if (dual)
    name = early ? "early" : "dual";
  bool check = getenv("VERIFY") != nullptr;
  uint32_t first;
  Session *s = session_open_state("live.state", &first);
  TEST(s && first == 9900);
  if (count_gpu) {
    TEST(!profile && !check && (!b || sync));
    glFinish();
    discover_clients(b ? 2 : 1);
    sample_gpu(nullptr, 0);
  }
  FILE *f = fopen("replay.dat", "rb");
  TEST(f);
  std::vector<uint8_t> bytes;
  for (uint32_t k = 9900; k < 10080; k++) {
    uint32_t h[2];
    TEST(fread(h, sizeof h, 1, f) && h[0] == k && h[1] &&
         h[1] < 32 * 1024 * 1024);
    bytes.resize(h[1]);
    TEST(fread(bytes.data(), bytes.size(), 1, f));
    begin_frame(b, k);
    auto frameTime = stamp();
    double start = now();
    if (session_frame(s, bytes.data(), h[1], k, nullptr)) {
      fprintf(stderr, "%s\n", session_line(s));
      exit(1);
    }
    TEST(!pending && (!b || times.calls));
    GLuint tex[2] = {};
    uint32_t w[2] = {Width, Width}, height[2] = {Height, BottomHeight};
    if (dual) {
      TEST(bool(lower.calls) == bool(k % 2));
      TEST((submitted >= 0) == (early && lower.calls));
      const uint8_t *initial[2] = {};
      for (int j = 0; j < 2; ++j) {
        uint32_t rows;
        const uint8_t *address = session_screen(s, j, &rows);
        TEST(address && rows * 2 == height[j]);
        shown[j] = screen_slot(j, address, &initial[j]);
        TEST(shown[j] != destination[j]);
      }
      double begin = now();
      submit_screens(destination, shown, initial);
      times.render += lower.render + now() - begin;
    } else
      for (int j = 0; j < 2; j++) {
        uint32_t rows;
        tex[j] = session_screen_texture(s, j, &rows, &w[j], &height[j]);
        TEST(tex[j] && w[j] == Width && height[j] == (j ? 640 : Height));
      }
    double issued = now();
    if (!dual)
      glFinish();
    if (sync || dual)
      finish_top();
    double done = now();
    frameTime.split(FrameTime);
    if (count_gpu) {
      sample_gpu("end", 0);
      draw_mask = 0;
    }
    if (profile) {
      for (bool cpu : {false, true}) {
        printf("%s %u", cpu ? "cpu" : "wall", k);
        for (auto t : elapsed)
          printf(" %.4f", cpu ? t.cpu : t.wall);
        printf(" %d %d %zu\n", pairs, reads, decoded);
      }
    }
    TEST(dual || !glGetError());
    if (early)
      printf("submitted %u %d\n", k, submitted);
    if (dual)
      printf("screens %u %d %d %d %d\n", k, times.calls, lower.calls,
             times.reused, lower.reused);
    printf("live %s %u %.4f %.4f %.4f %.4f %.4f %d %d %d %d %d %.4f\n", name, k,
           done - start, done - issued, times.render, times.copy, upload,
           b ? b->frame->draws : 0, times.calls + lower.calls, rebuilt,
           vertices, refreshes, stage);
    if (keep_commands)
      printf("commands %u %s %d %d\n", k, variant ? variant : "base",
             times.reused, refitted);
    if (packing)
      printf("packing %u %d %d %u %u\n", k, packed_draws, packed_vertices,
             b->packed_stride, end);
    if (mixed)
      printf("indices %u %d %d\n", k, indexed_draws, saved_vertices);
    // Check the imported image only after the actual transfer. A GL read
    // before sampling would mask a missing wait in the asynchronous mode.
    if (check && shared_texture)
      verify_top(nullptr);
    if (check)
      for (int j = 0; j < 2; j++)
        verify(k, j, tex[j], w[j], height[j]);
  }
  TEST(fgetc(f) == EOF && !ferror(f));
  fclose(f);
  session_close(s);
  if (shared_texture) {
    glDeleteTextures(1, &shared_texture);
    shared_texture = 0;
  }
  buffers = nullptr;
}
#else
#include "game.inc"
#endif
} // namespace boss

#if defined(BOSS_CATALOGUE)
#include "catalogue.inc"
#elif !defined(BOSS_GAME)

extern "C" void replay_boss(ReplayBuffers *b) { boss::run(b); }

int main(int argc, char **argv) {
  TEST(argc == 2 && (!strcmp(argv[1], "gl") || !strcmp(argv[1], "vk")));
  setvbuf(stdout, nullptr, _IOLBF, 0);
  const char *why;
  boss::dual = play_option("DUAL_SCREEN") != nullptr;
  TEST(!boss::dual || !strcmp(argv[1], "vk"));
  if (!boss::dual && !headless::open(&why)) {
    VK_LOG("pica: STOP %s\n", why);
    return 1;
  }
  if (!boss::dual)
    printf("GL %s\n", headless::renderer());
  boss::split_gpu = getenv("SPLIT_GPU") != nullptr;
  boss::count_gpu = boss::split_gpu || getenv("COUNT_GPU");
  if (boss::count_gpu)
    boss::discover_clients(1);
  targets::native_screens = targets::twice_screens = true;
  pipeline::levers = pipeline::renderer_levers(56, true);
  boss::variant = getenv("VS_BENCH");
  if (auto v = boss::variant) {
    TEST(!strcmp(v, "branch") || !strcmp(v, "vary") || !strcmp(v, "address") ||
         !strcmp(v, "math") || !strcmp(v, "uv") || !strcmp(v, "fold") ||
         !strcmp(v, "both"));
    boss::read_guards();
  }
  if (!strcmp(argv[1], "vk"))
    return run_native();
  replay_boss(nullptr);
}
#else
extern "C" void replay_boss(ReplayBuffers *b) { boss::play_game(b); }
#endif
