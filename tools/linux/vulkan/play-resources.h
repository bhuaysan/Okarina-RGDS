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
  VkBuffer readback;
  VkDeviceMemory cached;
  void *pixels;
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
static VkPipeline *pipeline_slot(State state, int packed, int create) {
  int j = 0;
  while (j < resources.count &&
         memcmp(&resources.cache[j].state, &state, sizeof state))
    ++j;
  if (j == resources.count) {
    if (!create) return NULL;
    TEST(j < MaxDraws);
    resources.cache[j].state = state;
    ++resources.count;
  }
  return &resources.cache[j].pipelines[packed];
}

static VkPipeline prepare_state(State state, int packed) {
  VkPipeline *cached = pipeline_slot(state, packed, 1);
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
  const uint16_t *order;
  unsigned ordered, total, next, done;
} BootQueue;

static void *build_boot_pipelines(void *data) {
  BootQueue *q = data;
  for (;;) {
    unsigned i = __atomic_fetch_add(&q->next, 1, __ATOMIC_RELAXED);
    if (i >= q->total || play_cancelled()) return NULL;
    BootJob *job = &q->jobs[i < q->ordered ? q->order[i] : i];
    VkPipeline pipeline = make_pipeline(live->device, live->layout, live->render->renderPass,
                                        job->state, 0, job->packed ? live->out.packed_stride : 0);
    // Warm Mesa without using a live slot. No command has referenced this handle.
    if (job->slot)
      *job->slot = pipeline;
    else
      vkDestroyPipeline(live->device, pipeline, NULL);
    __atomic_fetch_add(&q->done, 1, __ATOMIC_RELAXED);
  }
}

static void prepare_boot(void) {
  double start = now();
#ifdef LIVE_CATALOG
  play_progress(0, 0, 1);
  const BootRecipe *recipes;
  const unsigned built = build_catalog(&recipes, live->out.packed_stride != 0);
  const unsigned resident = built < 768 ? built : 768;
#else
#include "recipes.inc"
  const unsigned built = sizeof recipes / sizeof *recipes;
#ifdef PLAY_RESIDENT_COUNT
  const unsigned resident = PLAY_RESIDENT_COUNT;
#else
  const unsigned resident = built;
#endif
#endif
  const unsigned learned = load_shaders();
  const int capture = getenv("VK_CAPTURE_RECIPES") != NULL;
  const unsigned total = capture ? resident : built + learned;
  if (!total) {
    start_learning();
    return;
  }
  TEST(resident <= built && resident + learned <= MaxDraws);
  const int parallel = play_option("VK_PARALLEL_BOOT") != NULL;
  const int queued = !capture && (parallel || resident < built);
  BootJob *jobs = queued ? calloc(total, sizeof *jobs) : NULL;
  TEST(!queued || jobs);
  unsigned work = 0;
  double update = start;
  play_progress(0, total, queued);
  for (unsigned i = 0; i < total && !play_cancelled(); ++i) {
    State state;
    int packed;
    if (i < built) {
      const BootRecipe *r = &recipes[i];
      state = r->state;
      state.program = play_boot_shader(r->vertex, r->fragment, r->words, r->count);
      packed = r->packed;
    } else {
      state = learned_state(i - built, &packed);
      if (!live->out.packed_stride) packed = 0;
    }
    if (queued) {
      if (now() - update >= 200) {
        play_progress(i + 1, total, 1);
        update = now();
      }
      // Both layouts fit in one state entry. Keep the second handle when
      // warming a variant of a resident state (Kokiri, 12-vulkan.md).
      VkPipeline *slot = pipeline_slot(state, packed, i < resident || i >= built);
      if (i >= built) {
        // A live draw may have learned a transient recipe last time.
        // Promote its queued job instead of compiling the variant twice.
        unsigned j = 0;
        for (; j < work; ++j) {
          if (jobs[j].packed == packed && !memcmp(&jobs[j].state, &state, sizeof state)) {
            TEST(!jobs[j].slot || jobs[j].slot == slot);
            jobs[j].slot = slot;
            break;
          }
        }
        if (j < work) continue;
      }
      jobs[work++] = (BootJob){state, packed, slot};
      play_cost(PipelineMiss, 0);
      continue;
    }
    prepare_state(state, packed);
    if (now() - update >= 200 && i + 1 < total) {
      play_progress(i + 1, total, 0);
      update = now();
    }
  }
#ifdef LIVE_CATALOG
  release_catalog();
#endif
  if (queued && !play_cancelled()) {
    BootQueue queue = {.jobs = jobs, .total = work};
#ifdef PLAY_BOOT_ORDER
    // Built jobs keep their indices even when promoted. Extra learned jobs
    // follow them and are outside the generated permutation.
    TEST(work >= built && sizeof boot_order / sizeof *boot_order == built);
    queue.order = boot_order;
    queue.ordered = built;
#endif
    const char *limit = getenv("VK_BOOT_WORKERS");
    unsigned count = !parallel ? 1 : (limit && !strcmp(limit, "2") ? 2 :
                                     limit && !strcmp(limit, "3") ? 3 : 4);
    pthread_t workers[4];
    for (unsigned i = 0; i < count; ++i)
      TEST(!pthread_create(&workers[i], NULL, build_boot_pipelines, &queue));
    unsigned done = 0;
    while (done < work && !play_cancelled()) {
      struct timespec delay = {0, 20000000};
      nanosleep(&delay, NULL);
      done = __atomic_load_n(&queue.done, __ATOMIC_RELAXED);
      if (done && done < work && now() - update >= 200) {
        play_progress(done, work, 0);
        update = now();
      }
    }
    for (unsigned i = 0; i < count; ++i)
      TEST(!pthread_join(workers[i], NULL));
  }
  if (resident < built && queued) {
    unsigned transient = 0;
    for (unsigned i = 0; i < work; ++i) transient += !jobs[i].slot;
    VK_LOG("Vulkan: %u jobs, %u transient, %u learned\n",
            work, transient, learned);
  }
  free(jobs);
  if (play_cancelled()) return;
  play_progress(total, total, 0);
  start_learning();
  store_shaders();
  VK_LOG("Vulkan: %d states prepared in %.2f ms\n", resources.count, now() - start);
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

// DisplayTransfer has not selected a DMA-BUF yet. Replay the immutable
// prefix into the private framebuffer with the same clear and depth pass.
// The normal recording still draws the whole list, including later draws.
// Only the upload command is borrowed. Allocate on the first read.
const uint32_t *read_prefix(int screen, int first) {
  flush_uploads();
  prepare_pipelines(first);
  if (!resources.readback)
    resources.readback = cached_buffer(live->device, resources.mem, &resources.cached,
                                       &resources.pixels);
  VkCommandBuffer c = live->cmd[2];
  VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  CHECK(vkResetCommandBuffer(c, 0));
  CHECK(vkBeginCommandBuffer(c, &begin));
  VkRenderPassBeginInfo render = *live->render;
  if (screen) {
    render.framebuffer = screens.bottom_fb;
    render.renderArea.extent.height = BottomHeight;
  }
  vkCmdBeginRenderPass(c, &render, VK_SUBPASS_CONTENTS_INLINE);
  draw_range(live, c, first, scene.draws, 1, 0, 0);
  vkCmdEndRenderPass(c);
  Image image = screens.colour[screen];
  transition(c, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
             VK_ACCESS_TRANSFER_READ_BIT);
  VkBufferImageCopy copy = {
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageExtent = {Width, render.renderArea.extent.height, 1}};
  vkCmdCopyImageToBuffer(c, image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         resources.readback, 1, &copy);
  VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                          .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                          .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                       0, 1, &host, 0, NULL, 0, NULL);
  CHECK(vkEndCommandBuffer(c));
  VkSubmitInfo info = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                       .commandBufferCount = 1, .pCommandBuffers = &c};
  CHECK(vkQueueSubmit(live->queue, 1, &info, VK_NULL_HANDLE));
  CHECK(vkQueueWaitIdle(live->queue));
  VkMappedMemoryRange range = {.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                               .memory = resources.cached, .size = VK_WHOLE_SIZE};
  CHECK(vkInvalidateMappedMemoryRanges(live->device, 1, &range));
  return resources.pixels;
}

// Only between records, after draining the last frame. No recorded command
// referencing the old descriptor sets can be reused after this point.
void play_clear_textures(void) {
  flush_uploads();
  TEST(direct_panel);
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
  if (resources.readback) {
    vkUnmapMemory(live->device, resources.cached);
    vkDestroyBuffer(live->device, resources.readback, NULL);
    vkFreeMemory(live->device, resources.cached, NULL);
  }
  for (int i = 0; i < resources.count; ++i)
    for (int j = 0; j < 2; ++j)
      vkDestroyPipeline(live->device, resources.cache[i].pipelines[j], NULL);
  VK_LOG("Vulkan: %u uploads, %u materials, %d pipeline states\n",
          resources.uploaded, resources.bindings, resources.count);
}
