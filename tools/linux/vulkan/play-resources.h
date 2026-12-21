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
  CHECK(vkQueueWaitIdle(live->queue));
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

static void prepare_pipelines(int first) {
  for (int i = first; i < scene.draws; ++i) {
    int packed = live->out.packed[i];
    int slot = seq.slot[i];
    VkPipeline *pipeline = &live->pipelines[slot + packed * MaxDraws];
    if (*pipeline)
      continue;
    State state = seq.materials[slot].state;
    int j = 0;
    while (j < resources.count &&
           memcmp(&resources.cache[j].state, &state, sizeof state))
      ++j;
    if (j == resources.count) {
      TEST(j < MaxDraws);
      resources.cache[j].state = state;
      ++resources.count;
    }
    VkPipeline *cached = &resources.cache[j].pipelines[packed];
    if (!*cached)
      *cached = make_pipeline(live->device, live->layout, live->render->renderPass,
                              state, 0, packed ? live->out.packed_stride : 0);
    *pipeline = *cached;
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
