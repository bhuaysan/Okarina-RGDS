// Fail one cache allocation at a time in the host renderer, including after a hit.
#include <EGL/egl.h>
#include <dirent.h>
#include <initializer_list>
#include <unistd.h>

#include "cache_alloc.h"
#include "cache_storage.h"
#include "egl.h"
#include "fshader.h"
#include "glsl_test.h"
#include "kept.h"
#include "texture.h"
#include "textures.h"

using namespace vt;
using cache_storage::kNoRoom;

namespace {
int fail_zeroed;
void* partial;
}  // namespace

extern "C" void* __real_calloc(size_t, size_t);
extern "C" void* __wrap_calloc(size_t n, size_t size) {
  if (!fail_zeroed) return __real_calloc(n, size);
  if (!--fail_zeroed) return nullptr;
  return partial = __real_calloc(n, size);
}
extern "C" void __real_free(void*);
extern "C" void __wrap_free(void* p) {
  if (p == partial) partial = nullptr;
  __real_free(p);
}

namespace {

void arrays() {
  kept::Cache cache;
  pica::Draw d = {};
  d.count = 3;
  const uint32_t offsets[12] = {};
  for (int fail : {1, 2, 2}) {
    fail_zeroed = fail;
    cache.put(d, 0, 2, 0, offsets);
    CHECK(!fail_zeroed && !partial && !cache.find(d));
    cache.written(0, 1);
  }
  cache.put(d, 0, 2, 0, offsets);
  CHECK(cache.find(d) && cache.good(*cache.find(d)));
  cache.written(0, 1);
  CHECK(!cache.good(*cache.find(d)));
}

void images() {
  GLuint names[17] = {};
  {
    textures::Cache cache;
    uint8_t pixels[256] = {};
    pica::TexUnit t = {};
    t.format = pica::kTexRGBA8;
    t.width = t.height = 8;
    t.bytes = sizeof pixels;
    t.levels = 1;
    auto bind = [&](unsigned i) {
      t.addr = 0x18000000 + i * 4096;
      return cache.bind(0, t, pixels);
    };
    fault::growth();
    CHECK(bind(0) == kNoRoom && !cache.size() && !cache.decodes());
    fail_zeroed = 1;
    for (unsigned i = 0; i < 16; ++i) {
      CHECK(bind(i) == pica::kNumRegs && !fail_zeroed);
      names[i] = cache.bound(0);
    }
    for (int repeat = 0; repeat < 2; ++repeat) {
      fault::growth();
      CHECK(bind(16) == kNoRoom && cache.size() == 16 && cache.decodes() == 16);
      CHECK(bind(0) == pica::kNumRegs && cache.bound(0) == names[0]);
    }
    CHECK(bind(16) == pica::kNumRegs);
    names[16] = cache.bound(0);
    CHECK(cache.made_from(0x180000ff, 1));
    cache.written(0x180000ff, 1);
    CHECK(!cache.made_from(0x180000ff, 1) && !glIsTexture(names[0]));
    for (unsigned i = 1; i < 17; ++i) CHECK(glIsTexture(names[i]));
  }
  for (GLuint name : names) CHECK(!glIsTexture(name));
}

void save_pair(uint64_t key, const char* vs, const char* fs) {
  CHECK(fshader::prelink_pair(key, vs, fs) == fshader::Prelinked::kLinked);
}

void shaders() {
  pica::Gpu g;
  const uint32_t code[] = {f1(kMov, o(0), v(0), 0, 0), f1(kMov, o(1), c(0), 0, 0), kEnd};
  const uint32_t d = desc(kAll);
  load(g, code, 3, &d, 1);
  config(g, 0, 0, 2, kMap);
  pica::VshConfig v;
  pica::Combiner c;
  CHECK(pica::vsh_config(g, &v) == pica::kNumRegs && pica::combiner_config(g, &c) == pica::kNumRegs);
  vshader::Cache vc;
  uint32_t vs, inputs;
  fault::growth();
  CHECK(vc.get(g, v, &vs, &inputs) == kNoRoom && !vc.size());
  CHECK(vc.get(g, v, &vs, &inputs) == pica::kNumRegs);
  fshader::Program p, first;
  auto get = [&](fshader::Cache& cache, uint8_t alpha, bool linked = false) {
    return cache.get(c, v, vs, nullptr, &p, alpha, pica::kCountNone, &vc, linked);
  };
  {
    fshader::Cache cache;
    fault::growth();
    CHECK(get(cache, 0) == kNoRoom && !cache.size());
    // Eight stage records, each a 64-bit key and a GL name with tail padding.
    for (int stage : {1, 2, 1}) {
      fault::growth(8 * 16, stage);
      CHECK(get(cache, 0) == kNoRoom && !cache.size() && !p.pipeline);
    }
    CHECK(cache.vertex_programs() == 1 && !cache.fragment_programs());
    CHECK(get(cache, 0) == pica::kNumRegs);
    first = p;
    for (int i = 1; i < 8; ++i) CHECK(get(cache, i) == pica::kNumRegs);
    for (int repeat = 0; repeat < 2; ++repeat) {
      fault::growth();
      CHECK(get(cache, 1, true) == kNoRoom && cache.size() == 8);
      CHECK(get(cache, 0) == pica::kNumRegs && p.pipeline == first.pipeline);
    }
    // Entry growth succeeds but pair storage fails. Reuse the separable stages.
    fault::growth(8 * 24);
    CHECK(get(cache, 1, true) == pica::kNumRegs && p.pipeline && !p.linked);
    CHECK(!fault::remaining && !cache.linked_programs());
  }
  CHECK(!glIsProgramPipeline(first.pipeline) && !glIsProgram(first.vertex) &&
        !glIsProgram(first.fragment));

  char dir[] = "/tmp/g_cache_alloc-XXXXXX";
  CHECK(mkdtemp(dir));
  fshader::set_binary_dir(dir);
  fshader::set_pair_queue(save_pair);
  {
    fshader::Cache cache;
    fault::growth(8 * 32);  // pending pairs
    CHECK(get(cache, 1, true) == pica::kNumRegs && p.pipeline && !cache.pending());
    CHECK(!fault::remaining);
    CHECK(get(cache, 2, true) == pica::kNumRegs && p.pipeline && cache.pending() == 1);
    first = p;
    fault::growth();  // retired pipelines
    CHECK(get(cache, 2, true) == pica::kNumRegs && p.pipeline == first.pipeline);
    CHECK(!fault::remaining && cache.pending() == 1);
    CHECK(get(cache, 2, true) == pica::kNumRegs && p.linked && !cache.pending());
    CHECK(glIsProgramPipeline(first.pipeline));
  }
  CHECK(!glIsProgramPipeline(first.pipeline) && !glIsProgram(p.linked));
  fshader::set_pair_queue(nullptr);
  fshader::set_binary_dir(nullptr);
  DIR* files = opendir(dir);
  CHECK(files);
  while (const auto* entry = readdir(files))
    if (entry->d_name[0] != '.') CHECK(unlinkat(dirfd(files), entry->d_name, 0) == 0);
  closedir(files);
  CHECK(rmdir(dir) == 0);
}
}  // namespace

int main() {
  arrays();
  const char* why = "";
  CHECK(headless::open(&why));
  images();
  shaders();
  CHECK(glGetError() == GL_NO_ERROR);
  const EGLDisplay display = eglGetCurrentDisplay();
  const EGLContext context = eglGetCurrentContext();
  CHECK(eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT));
  CHECK(eglDestroyContext(display, context));
  CHECK(eglTerminate(display));
  return pass("cache_alloc");
}
