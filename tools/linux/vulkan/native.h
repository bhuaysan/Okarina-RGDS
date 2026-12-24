#pragma once
#include "scene.h"
#ifdef __cplusplus
extern "C" {
#endif
// Register 0 is float3, 1 signed byte4, 3 signed short2. The other
// inputs use unsigned byte4. Registers 4 and 5 share one checked constant.
enum { PackedStride = 36, LowerUniform = MaxDraws == 640 ? 560 : 1024 };
static const uint8_t packed_offset[8] = {0, 12, 16, 20, 24, 24, 28, 32};

// Each screen has its own uniform range and retains all live meshes.
// The player can alternate two banks while decoding the next frame.
typedef struct {
  const Draw *materials;
  int states;
  const uint8_t *textures;
  uint8_t *mapped;
  uint64_t *offsets;
  int *slots;
  Scene *frame;
  int capacity;
  int fd, pitch, offset; // EGL imports a duplicate of the Vulkan allocation.
  uint32_t packed_stride;
  uint8_t packed[MaxDraws];
#ifdef BOSS_GAME
  uint8_t *shadow;
#endif
#ifdef __ANDROID__
  struct AHardwareBuffer *panel;
#endif
} ReplayBuffers;
typedef struct {
  double render, copy;
  int calls, sync_fd, reused;
} ReplayTimes;

#ifdef PLUS_VULKAN
typedef struct {
  State state;
  int packed;
  const char *vertex, *fragment;
  const uint32_t *words;
  size_t count;
} BootRecipe;

#ifdef LIVE_CATALOG
unsigned build_catalog(const BootRecipe **recipes, int allow_packed);
void release_catalog(void);
#endif
enum PlayCost { SourceCost, ConvertCost, CompileCost, SpirvCost, ModuleCost,
                PipelineCost, DecodeCost, UploadCost, UploadWait, FenceWait,
                StageHit, StageMiss, PipelineHit, PipelineMiss, CostCount };
double play_clock(void);
void play_trace_live(void);
void play_cost(enum PlayCost cost, double start);
#define PLAY_START(var) double var = play_clock()
#define PLAY_END(cost, var) play_cost(cost, var)
void reset_shaders(void);
unsigned load_shaders(void);
State learned_state(unsigned i, int *packed);
void start_learning(void);
void learn_state(State state, int packed);
void store_shaders(void);
void save_recipe(State state, int packed);
int play_boot_shader(const char *vertex, const char *fragment, const uint32_t *words, size_t count);
int play_shader(const char *vertex, const char *fragment);
const uint32_t *play_spirv(int id, int index, size_t *bytes);
void play_upload(int id, const uint8_t *pixels, size_t size);
void play_material(int slot, State state, const int tex[3]);
void play_clear_textures(void);
void restore_panel(int screen, int slot, const uint8_t *rgba);
#else
#define PLAY_START(var) ((void)0)
#define PLAY_END(cost, var) ((void)0)
#endif
int run_native(void);
#ifdef BOSS_GAME
enum { MaxPanelImages = 12 };
int panel_images(int screen);
void export_screen(int i, int slot, ReplayBuffers *out);
#endif
#ifdef PLUS_VULKAN
const uint32_t *read_prefix(int screen, int first);
#endif
void record_screen(int screen, int slot, int first, ReplayTimes *times);
void submit_first(int screen, int slot);
void submit_screens(int dst[2], int shown[2], const uint8_t *initial[2]);
const uint8_t *read_screen(int screen, int slot);
void wait_top(void);
void finish_top(void);
void replay_boss(ReplayBuffers *buffers);
const void *render_top(ReplayTimes *times);
#ifdef __cplusplus
}
#endif
