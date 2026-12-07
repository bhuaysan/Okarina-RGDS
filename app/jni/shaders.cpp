// The program list linked before play, on the device (ROADMAP item 141, slice 2; the rules in
// shader_prep.h): Main.java runs shaderPrepare on a thread of its own before the run of a
// packaged or imported game and shows its progress in the import screen's look; the run starts
// when it returns, whatever it returns (a program that is not linked here links in play, and
// app.cpp logs each such link).
//
// The driver's strings come from a context made for them; the list (shaderlist.h) from the
// RomFS the run will read and the code's materials from the code.elf it will run (a code.elf
// that cannot be read or whose tables do not decode leaves the list not whole: not stamped);
// each program is linked by fshader::prelink into <files>/shader-cache,
// the directory play() hands fshader, under the key a draw looks up, on shader_prep::kThreads
// worker threads. Design: each worker has its own EGL context and 16x16 pbuffer, all in one share
// group with the first context, as spike S29 measured them on the RG DS (12.0 s for the 1032
// fragment programs on four threads; docs/spikes/s29-shader-list/s29-link.cpp). The programs
// themselves are not shared: each is saved as a binary and deleted, and the run's own context
// loads the binaries (fshader.h). The display is never terminated: the run's render thread
// takes the same process-wide EGLDisplay later.
// ASSUMPTION: the Mali driver links in several contexts of one share group at once without
// serialising them; flips if the first start's log shows the links' wall time near their sum
// (S29 measured 2.8x faster on four threads with this setup).
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <android/log.h>
#include <fcntl.h>
#include <jni.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <new>

#include "fshader.h"
#include "private_dir.h"
#include "shader_prep.h"
#include "shaderlist.h"
#include "vshader.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "OOT3D", __VA_ARGS__)

namespace {

using shader_prep::kThreads;

std::mutex g_mu;                        // held by the running prepare
shader_prep::Progress g_progress;
std::atomic<int64_t> g_stop{0};          // prepares with an id up to this one stop
std::atomic<int64_t> g_running{0};       // the running prepare's id (0: none)
std::atomic<bool> g_stopping{false};     // the running prepare stops before its next link

double now_ms() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return double(t.tv_sec) * 1e3 + double(t.tv_nsec) / 1e6;
}

struct Device {
  EGLDisplay display = EGL_NO_DISPLAY;
  EGLConfig config = nullptr;
  EGLContext root = EGL_NO_CONTEXT;
  EGLSurface root_surface = EGL_NO_SURFACE;
  EGLContext ctx[kThreads] = {};
  EGLSurface surface[kThreads] = {};
  const char* romfs = nullptr;  // "<path>:<offset>:<size>"
  const char* code = nullptr;   // the run's code.elf
  shaderlist::List* list = nullptr;
  std::atomic<uint32_t> linked{0}, cached{0};
  double list_ms = 0, link_from = 0;
};

// A 16x16 pbuffer and a GLES 3.2 context in `share`'s group, current on this thread.
bool make_current(Device& d, EGLContext share, EGLContext* ctx, EGLSurface* surface) {
  const EGLint sa[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
  const EGLint xa[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  *surface = eglCreatePbufferSurface(d.display, d.config, sa);
  *ctx = *surface != EGL_NO_SURFACE ? eglCreateContext(d.display, d.config, share, xa)
                                    : EGL_NO_CONTEXT;
  if (*ctx != EGL_NO_CONTEXT && eglMakeCurrent(d.display, *surface, *surface, *ctx)) return true;
  if (*ctx != EGL_NO_CONTEXT) eglDestroyContext(d.display, *ctx);
  if (*surface != EGL_NO_SURFACE) eglDestroySurface(d.display, *surface);
  *ctx = EGL_NO_CONTEXT, *surface = EGL_NO_SURFACE;
  return false;
}

void release(Device& d, EGLContext* ctx, EGLSurface* surface) {
  eglMakeCurrent(d.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  if (*ctx != EGL_NO_CONTEXT) eglDestroyContext(d.display, *ctx);
  if (*surface != EGL_NO_SURFACE) eglDestroySurface(d.display, *surface);
  *ctx = EGL_NO_CONTEXT, *surface = EGL_NO_SURFACE;
}

bool driver(void* c, char* renderer, size_t rs, char* version, size_t vs, char* err, size_t es) {
  Device& d = *static_cast<Device*>(c);
  d.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if (d.display == EGL_NO_DISPLAY || !eglInitialize(d.display, nullptr, nullptr))
    return snprintf(err, es, "no EGL display (0x%x)", eglGetError()), false;
  const EGLint ca[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                       EGL_NONE};
  EGLint n = 0;
  if (!eglChooseConfig(d.display, ca, &d.config, 1, &n) || n != 1)
    return snprintf(err, es, "no GLES 3 pbuffer config (0x%x)", eglGetError()), false;
  if (!make_current(d, EGL_NO_CONTEXT, &d.root, &d.root_surface))
    return snprintf(err, es, "no GLES 3.2 context (0x%x)", eglGetError()), false;
  const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
  const char* v = reinterpret_cast<const char*>(glGetString(GL_VERSION));
  const bool ok = r != nullptr && v != nullptr;
  if (ok) snprintf(renderer, rs, "%s", r), snprintf(version, vs, "%s", v);
  else snprintf(err, es, "no GL_RENDERER or GL_VERSION");
  // The first context stays (the workers' share group) but is current nowhere.
  eglMakeCurrent(d.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  return ok;
}

// The code's materials from the code.elf at `path` (List::add_code). False, with the reason in
// `err`, when the file cannot be read or is no ELF; the list is then not whole.
bool add_code(shaderlist::List* list, const char* path, char* err, size_t es) {
  const int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return snprintf(err, es, "%s cannot be opened", path), false;
  const off_t n = lseek(fd, 0, SEEK_END);
  uint8_t* d = n > 0 && n < (64 << 20) ? static_cast<uint8_t*>(malloc(size_t(n))) : nullptr;
  size_t got = 0;
  while (d != nullptr && got < size_t(n)) {
    const ssize_t r = pread(fd, d + got, size_t(n) - got, off_t(got));
    if (r <= 0) break;
    got += size_t(r);
  }
  close(fd);
  const bool read = d != nullptr && got == size_t(n);
  const bool ok = read && list->add_code(d, got, err, es);
  if (!read) snprintf(err, es, "%s cannot be read", path);
  free(d);
  return ok;
}

// The list from the RomFS spec "<path>:<offset>:<size>" (apk_romfs.h, game_romfs.h; decimal or
// 0x hex) and the code's materials from d.code, logged as slice 1 logged it at start. Code
// materials that cannot be read count as undecoded materials (shader_prep: no stamp).
bool make_list(void* c, uint32_t* jobs, uint32_t* undecoded, char* err, size_t es) {
  Device& d = *static_cast<Device*>(c);
  char spec[1300];
  if (size_t(snprintf(spec, sizeof spec, "%s", d.romfs)) >= sizeof spec)
    return snprintf(err, es, "the RomFS spec is too long"), false;
  shaderlist::RomFs fs = {-1, 0, 0};
  char* b = strrchr(spec, ':');
  char* a = nullptr;
  if (b != nullptr) *b = 0, a = strrchr(spec, ':');
  if (a != nullptr) {
    *a = 0;
    fs.base = strtoull(a + 1, nullptr, 0);
    fs.size = strtoull(b + 1, nullptr, 0);
    fs.fd = open(spec, O_RDONLY | O_CLOEXEC);
  }
  if (fs.fd < 0 || fs.size == 0) {
    if (fs.fd >= 0) close(fs.fd);
    return snprintf(err, es, "the RomFS \"%s\" cannot be opened", spec), false;
  }
  d.list = new (std::nothrow) shaderlist::List;
  const double t0 = now_ms();
  const bool made = d.list != nullptr && d.list->make(fs, err, es);
  close(fs.fd);
  if (d.list == nullptr) return snprintf(err, es, "no memory for the list"), false;
  if (!made) return false;
  char why[256] = "";
  const bool code = add_code(d.list, d.code, why, sizeof why);
  const shaderlist::List::CodeCounts& cc = d.list->code_counts();
  const uint32_t code_undecoded = code ? cc.undecoded : 1;
  d.list_ms = now_ms() - t0;
  const shaderlist::Counts& n = d.list->counts();
  uint32_t none = 0;
  for (int s = 0; s < shaderlist::kSkips; ++s) none += d.list->skipped(shaderlist::Skip(s));
  LOG("shader list: %u programs from %u materials in %.0f ms", d.list->size(), n.rows, d.list_ms);
  LOG("shader list: %u count programs, vertex %016llx, %u of %u variants make none, %u "
      "materials undecoded, %u texture texts", d.list->count_programs(),
      (unsigned long long)d.list->vertex().glsl_hash, none, d.list->variants(), n.undecoded_rows,
      d.list->texts());
  if (code)
    LOG("shader list: %u of them from %u code materials (%u templates filled at start), %u "
        "undecoded", d.list->code_programs(), cc.materials, cc.filled, cc.undecoded);
  else
    LOG("shader list: no code materials: %s", why);
  if (n.undecoded_rows + code_undecoded > 0)
    LOG("shader list: %u materials undecoded: the list is not whole, it is linked but not "
        "stamped", n.undecoded_rows + code_undecoded);
  *jobs = d.list->size() + 2;  // job 0 the vertex program, job 1 its instanced variant
  *undecoded = n.undecoded_rows + code_undecoded;
  d.link_from = now_ms();
  return true;
}

bool begin(void* c, int w) {
  Device& d = *static_cast<Device*>(c);
  if (make_current(d, d.root, &d.ctx[w], &d.surface[w])) return true;
  LOG("shaders: FAIL worker %d has no context (0x%x)", w, eglGetError());
  return false;
}

bool job(void* c, int, uint32_t i) {
  Device& d = *static_cast<Device*>(c);
  char* source = nullptr;
  const char* text = nullptr;
  uint64_t hash = 0;
  if (i == 0) {
    text = d.list->vertex_glsl(), hash = d.list->vertex().glsl_hash;
  } else if (i == 1) {
    // The variant the renderer draws repeats with (pipeline.h, repeats; vshader::instance_slots
    // on this worker's context, the device's GL as the render thread's): linked from source on
    // the RG DS it takes as long as the vertex program (~7 s, docs/perf.md 2026-12-06 S29), a
    // stop in play at the first repeat if not linked here. None on a GL without room for two
    // instances: the renderer then draws every draw by itself and never asks for it.
    const uint32_t slots = vshader::instance_slots();
    if (slots == 0) return true;
    text = source = vshader::instanced_source(d.list->vertex_glsl(), slots);
  } else {
    hash = (*d.list)[i - 2].glsl_hash;
    if (d.list->glsl(i - 2, &source)) text = source;
  }
  const fshader::Prelinked r =
      text != nullptr ? fshader::prelink(i <= 1, text) : fshader::Prelinked::kFailed;
  free(source);
  if (r == fshader::Prelinked::kLinked) d.linked.fetch_add(1);
  if (r == fshader::Prelinked::kCached) d.cached.fetch_add(1);
  if (r != fshader::Prelinked::kFailed) return true;
  LOG("shaders: FAIL the %s program glsl %016llx (list entry %u) was not linked and saved",
      i == 0 ? "vertex" : i == 1 ? "instanced vertex" : "fragment", (unsigned long long)hash, i);
  return false;
}

void end(void* c, int w) {
  Device& d = *static_cast<Device*>(c);
  release(d, &d.ctx[w], &d.surface[w]);
  eglReleaseThread();
}

}  // namespace

// "<result>\n<why>" (shader_prep::result_name; why empty for current and complete). Blocking:
// Main.java calls it on a thread of its own. `files` is the app's files directory, `romfs` the
// run's RomFS spec, `code` the run's code.elf, `version_code` the APK's versionCode.
extern "C" JNIEXPORT jstring JNICALL Java_dev_oot3dnative_app_Main_shaderPrepare(
    JNIEnv* env, jclass, jstring files, jstring romfs, jstring code, jlong version_code, jlong id) {
  const char* f = env->GetStringUTFChars(files, nullptr);
  const char* r = env->GetStringUTFChars(romfs, nullptr);
  const char* e = env->GetStringUTFChars(code, nullptr);
  static thread_local char result[400];  // tests/app's NewStringUTF keeps the pointer
  {
    std::lock_guard<std::mutex> l(g_mu);
    g_stopping.store(false);
    g_running.store(id);
    if (id <= g_stop.load()) g_stopping.store(true);
    const double t0 = now_ms();
    char dir[1200], stamp[1300], why[128];
    snprintf(dir, sizeof dir, "%s/shader-cache", f);
    snprintf(stamp, sizeof stamp, "%s/list.stamp", dir);
    shader_prep::Outcome o = {};
    Device d;
    d.romfs = r;
    d.code = e;
    // The directory play() takes (round 128: the app's own, 0700); refused, the cache is off and
    // nothing is linked here.
    const PrivateDir pd = private_dir(dir, why, sizeof why);
    if (pd == PrivateDir::kRefused) {
      g_progress.reset();
      o.result = shader_prep::kFailed;
      snprintf(o.why, sizeof o.why, "the shader cache %s is refused: %s", dir, why);
      g_progress.phase.store(shader_prep::kDone);
    } else {
      if (pd == PrivateDir::kRepaired) LOG("repaired %s: %s, now 700", dir, why);
      fshader::set_binary_dir(dir);
      const shader_prep::Io io = {&d, driver, make_list,
                                  shader_prep::Worker{&d, begin, job, end}};
      o = shader_prep::prepare(stamp, version_code, kThreads, io, &g_progress, &g_stopping);
    }
    if (d.root != EGL_NO_CONTEXT) release(d, &d.root, &d.root_surface);
    if (d.display != EGL_NO_DISPLAY) eglReleaseThread();
    delete d.list;
    const double ms = now_ms() - t0;
    if (o.result == shader_prep::kCurrent) {
      LOG("shaders: current for versionCode %lld, %s, %s: nothing linked (%.0f ms)",
          (long long)version_code, o.renderer, o.version, ms);
    } else if (o.jobs == 0) {
      LOG("shaders: %s in %.0f ms: %s", shader_prep::result_name(o.result), ms, o.why);
    } else {
      LOG("shaders: first start %s in %.0f ms (list %.0f ms, links %.0f ms on %d threads): %u "
          "programs, %u linked, %u already saved, %u failed, %u not reached; stamp %s%s%s",
          shader_prep::result_name(o.result), ms, d.list_ms, now_ms() - d.link_from, kThreads,
          o.jobs, d.linked.load(), d.cached.load(), o.failed, o.jobs - o.ran,
          o.result == shader_prep::kComplete ? "written" : "not written",
          o.why[0] != '\0' ? ": " : "", o.why);
    }
    g_running.store(0);
    snprintf(result, sizeof result, "%s\n%s", shader_prep::result_name(o.result), o.why);
  }
  env->ReleaseStringUTFChars(files, f);
  env->ReleaseStringUTFChars(romfs, r);
  env->ReleaseStringUTFChars(code, e);
  return env->NewStringUTF(result);
}

// The running prepare's phase (shader_prep::Phase), and its jobs finished of all (0 before the
// list is made).
extern "C" JNIEXPORT jint JNICALL Java_dev_oot3dnative_app_Main_shaderPhase(JNIEnv*, jclass) {
  return jint(g_progress.phase.load());
}
extern "C" JNIEXPORT jint JNICALL Java_dev_oot3dnative_app_Main_shaderDone(JNIEnv*, jclass) {
  return jint(g_progress.done.load());
}
extern "C" JNIEXPORT jint JNICALL Java_dev_oot3dnative_app_Main_shaderTotal(JNIEnv*, jclass) {
  return jint(g_progress.total.load());
}

// Stops the prepare `id` (and any earlier one) before its next link; it then writes no stamp.
extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Main_shaderStop(JNIEnv*, jclass,
                                                                          jlong id) {
  int64_t was = g_stop.load();
  while (was < id && !g_stop.compare_exchange_weak(was, id)) {
  }
  const int64_t running = g_running.load();
  if (running != 0 && running <= id) g_stopping.store(true);
}
