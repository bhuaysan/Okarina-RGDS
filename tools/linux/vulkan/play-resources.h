// Device resources for a free play session. Uploads use their own staging
// space and command buffer. The frame fence may still belong to an older
// submission, so the upload never resets it.
enum { UploadBytes = 8 << 20 };
typedef struct {
  const VkPhysicalDeviceMemoryProperties *mem;
  Image *src;
  VkDescriptorImageInfo *images;
  VkDescriptorSetLayout layout;
  VkDescriptorPool pool;
  uint32_t staging, bytes;
  struct {
    State state;
    VkPipeline pipelines[2];
  } cache[MaxDraws];
  int count;
  unsigned uploaded, bindings;
} Resources;
static Resources resources;

static void flush_uploads(void) {
  if (!resources.bytes)
    return;
  VkCommandBuffer command = live->cmd[2];
  CHECK(vkEndCommandBuffer(command));
  VkSubmitInfo info = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                       .commandBufferCount = 1,
                       .pCommandBuffers = &command};
  CHECK(vkQueueSubmit(live->queue, 1, &info, VK_NULL_HANDLE));
  PLAY_START(wait);
  CHECK(vkQueueWaitIdle(live->queue));
  PLAY_END(UploadWait, wait);
  resources.bytes = 0;
}

void play_upload(int id, const uint8_t *pixels, size_t size) {
  TEST(size && size <= UploadBytes && id < MaxTextures);
  if (resources.bytes + size > UploadBytes)
    flush_uploads();
  VkCommandBuffer command = live->cmd[2];
  if (!resources.bytes) {
    VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    CHECK(vkResetCommandBuffer(command, 0));
    CHECK(vkBeginCommandBuffer(command, &begin));
  }
  Texture t = scene.t[id];
  t.offset = resources.staging + resources.bytes;
  memcpy(live->out.mapped + t.offset, pixels, size);
  resources.bytes += size;
  upload_texture(live->device, resources.mem, command, live->buffer, t,
                 resources.src, resources.images, id);
  ++resources.uploaded;
}

void play_material(int slot, State state, const int tex[3]) {
  TEST(slot == live->out.states && slot < MaxDraws && scene.textures);
  Draw *d = &seq.materials[slot];
  d->state = state;
  memcpy(d->tex, tex, sizeof d->tex);
  bind_material(live->device, resources.pool, resources.layout, live->buffer, d,
                resources.images, live->sets, slot, 0, 1);
  live->pipelines[slot] = live->pipelines[slot + MaxDraws] = VK_NULL_HANDLE;
  ++live->out.states;
  ++resources.bindings;
}

// The generated list uses the same lookup as a live miss. A changed
// shader gets a separate program id, even with identical fixed state.
static VkPipeline *pipeline_slot(State state, int packed) {
  int j = 0;
  while (j < resources.count &&
         memcmp(&resources.cache[j].state, &state, sizeof state))
    ++j;
  if (j == resources.count) {
    TEST(j < MaxDraws);
    resources.cache[j].state = state;
    ++resources.count;
  }
  return &resources.cache[j].pipelines[packed];
}

static VkPipeline prepare_state(State state, int packed) {
  VkPipeline *cached = pipeline_slot(state, packed);
  play_cost(*cached ? PipelineHit : PipelineMiss, 0);
  if (!*cached) {
    if (getenv("VK_CAPTURE_RECIPES"))
      save_recipe(state, packed);
    learn_state(state, packed);
    *cached = make_pipeline(live->device, live->layout, live->render->renderPass,
                            state, 0, packed ? live->out.packed_stride : 0);
  }
  return *cached;
}

#ifdef PLAY_PREPARE
void play_progress(unsigned done, unsigned total, int stages);
typedef struct {
  State state;
  int packed;
  const char *vertex, *fragment;
} BootRecipe;

// Finish all stage and slot allocation on the render thread before
// workers take immutable references to shader words. Each slot has
// exactly one writer. No submissions or guest draws until the join.
#include <pthread.h>
typedef struct {
  State state;
  int packed;
  VkPipeline *slot;
} BootJob;
typedef struct {
  BootJob *jobs;
  unsigned total, next, done;
} BootQueue;

static void *build_boot_pipelines(void *data) {
  BootQueue *q = data;
  for (;;) {
    unsigned i = __atomic_fetch_add(&q->next, 1, __ATOMIC_RELAXED);
    if (i >= q->total) return NULL;
    BootJob *job = &q->jobs[i];
    *job->slot = make_pipeline(live->device, live->layout, live->render->renderPass,
                               job->state, 0, job->packed ? live->out.packed_stride : 0);
    __atomic_fetch_add(&q->done, 1, __ATOMIC_RELAXED);
  }
}

static void prepare_boot(void) {
  double start = now();
#include "recipes.inc"
  const unsigned built = sizeof recipes / sizeof *recipes;
  const unsigned total = built + load_shaders();
  if (!total) {
    start_learning();
    return;
  }
  BootJob jobs[MaxDraws];
  TEST(total <= MaxDraws);
  int parallel = getenv("VK_PARALLEL_BOOT") && !getenv("VK_CAPTURE_RECIPES");
  double update = start;
  play_progress(0, total, parallel);
  for (unsigned i = 0; i < total; ++i) {
    State state;
    int packed;
    if (i < built) {
      const BootRecipe *r = &recipes[i];
      state = r->state;
      state.program = play_shader(r->vertex, r->fragment);
      packed = r->packed;
    } else {
      state = learned_state(i - built, &packed);
    }
    if (parallel) {
      if (now() - update >= 200) {
        play_progress(i + 1, total, 1);
        update = now();
      }
      jobs[i] = (BootJob){state, packed, pipeline_slot(state, packed)};
      for (unsigned j = 0; j < i; ++j)
        TEST(jobs[i].slot != jobs[j].slot);
      play_cost(PipelineMiss, 0);
      continue;
    }
    prepare_state(state, packed);
    if (now() - update >= 200 && i + 1 < total) {
      play_progress(i + 1, total, 0);
      update = now();
    }
  }
  if (parallel) {
    BootQueue queue = {.jobs = jobs, .total = total};
    const char *limit = getenv("VK_BOOT_WORKERS");
    unsigned count = limit && !strcmp(limit, "2") ? 2 : 3;
    pthread_t workers[3];
    for (unsigned i = 0; i < count; ++i)
      TEST(!pthread_create(&workers[i], NULL, build_boot_pipelines, &queue));
    unsigned done = 0;
    while (done < total) {
      struct timespec delay = {0, 20000000};
      nanosleep(&delay, NULL);
      done = __atomic_load_n(&queue.done, __ATOMIC_RELAXED);
      if (done && done < total && now() - update >= 200) {
        play_progress(done, total, 0);
        update = now();
      }
    }
    for (unsigned i = 0; i < count; ++i)
      TEST(!pthread_join(workers[i], NULL));
  }
  play_progress(total, total, 0);
  start_learning();
  fprintf(stderr, "Vulkan: %d states prepared in %.2f ms\n", resources.count, now() - start);
}
#endif

static void prepare_pipelines(int first) {
  for (int i = first; i < scene.draws; ++i) {
    int packed = live->out.packed[i];
    int slot = seq.slot[i];
    VkPipeline *pipeline = &live->pipelines[slot + packed * MaxDraws];
    if (*pipeline)
      continue;
    *pipeline = prepare_state(seq.materials[slot].state, packed);
  }
}

// Only between records, after draining the last frame. No recorded command
// referencing the old descriptor sets can be reused after this point.
void play_clear_textures(void) {
  TEST(!resources.bytes && direct_panel);
  for (int i = 0; i < 2; ++i)
    for (int j = 0; j < 2; ++j)
      recordings[i][j].count = 0;
  // Direct rendering never binds the two transfer sets from create_screens.
  CHECK(vkResetDescriptorPool(live->device, resources.pool, 0));
  live->out.states = 0;
  for (int i = 0; i < scene.textures; ++i) {
    vkDestroySampler(live->device, resources.images[i].sampler, NULL);
    release_image(live->device, resources.src[i]);
  }
  scene.textures = 0;
}

static void end_resources(void) {
  flush_uploads();
  CHECK(vkQueueWaitIdle(live->queue));
  for (int i = 0; i < resources.count; ++i)
    for (int j = 0; j < 2; ++j)
      vkDestroyPipeline(live->device, resources.cache[i].pipelines[j], NULL);
  fprintf(stderr, "Vulkan: %u uploads, %u materials, %d pipeline states\n",
          resources.uploaded, resources.bindings, resources.count);
}
