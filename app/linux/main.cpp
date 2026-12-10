// okarina-linux (ROADMAP item 147, D63): the app's portable core (app/jni/app.cpp, app_core.h) on
// Linux - the RG DS under BananaOS. The two 3DS screens go to two DRM connectors by KMS, each a
// GBM surface with an EGL window surface on EGL_PLATFORM_GBM_KHR
// (`docs/reference/EGL_KHR_platform_gbm - Khronos.txt`), shown by page flips (kms.h); the log
// goes to stderr; the run is the core's, started from the command line (cli.h) and ended by its
// own end, SIGINT or SIGTERM. Sound, input and the gyro are stand-ins (standins.cpp).
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <atomic>

#include "app_core.h"
#include "app_log.h"
#include "cli.h"
#include "drm_ops.h"
#include "kms.h"

// app_log.h on Linux: one line on stderr, written whole by one write().
void app_log(const char* fmt, ...) {
  char line[4096];
  va_list a;
  va_start(a, fmt);
  int n = vsnprintf(line, sizeof line - 1, fmt, a);
  va_end(a);
  if (n < 0) return;
  if (size_t(n) > sizeof line - 2) n = int(sizeof line - 2);
  line[n++] = '\n';
  (void)!write(2, line, size_t(n));
}

namespace {
kms::Device* g_device = nullptr;
kms::Screens g_screens;
// The windows the core may make surfaces on: both, from the start to the end of the run (there
// is no pause on Linux yet).
bool g_window[2] = {false, false};
std::atomic<int> g_signal{0};
void on_signal(int s) { g_signal.store(s); }
}  // namespace

namespace platform {
EGLDisplay egl_display() {
  return eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, kms::gbm(g_device), nullptr);
}
bool has_window(int i) { return g_window[i]; }
// The panel's GBM surface in the config's format: for EGL_PLATFORM_GBM_KHR "the
// EGL_NATIVE_VISUAL_ID attribute is a GBM color format", and a surface whose format differs from
// it fails (the page).
EGLSurface window_surface(int i, EGLDisplay display, EGLConfig config) {
  EGLint visual = 0;
  if (!eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &visual)) return EGL_NO_SURFACE;
  void* s = g_screens.surface(i, uint32_t(visual));
  if (s == nullptr) return EGL_NO_SURFACE;
  return eglCreatePlatformWindowSurface(display, config, s, nullptr);
}
void release_window(int i) {
  g_screens.release(i);
  g_window[i] = false;
}
bool swap(int i, EGLDisplay display, EGLSurface s) {
  return eglSwapBuffers(display, s) == EGL_TRUE && g_screens.present(i);
}
// No per-picture times here: the presents are shown as soon as they are ready, uncounted
// (app_core.h). Pacing and MEASURE on the page flips' events are slice 2c.
DisplayTimes display_times(const char*) {
  LOG("display clock: none on Linux KMS yet (presents unpaced beyond the page flip, unmeasured)");
  return DisplayTimes{false, false, false};
}
bool frame_times_on(EGLDisplay, EGLSurface) { return false; }
bool frame_time_supported(EGLDisplay, EGLSurface, Stamp) { return false; }
bool next_frame(EGLDisplay, EGLSurface, uint64_t*) { return false; }
bool frame_times(EGLDisplay, EGLSurface, uint64_t, int, const Stamp*, int64_t*) { return false; }
bool compositor_timing(EGLDisplay, EGLSurface, int64_t*) { return false; }
bool present_at(EGLDisplay, EGLSurface, int64_t) { return false; }
}  // namespace platform

int main(int argc, char** argv) {
  cli::Options o;
  char err[512];
  const int p = cli::parse(argc, argv, &o, err, sizeof err);
  if (p == 1) {
    fputs(cli::usage(), stdout);
    return 0;
  }
  if (p != 0) {
    LOG("%s", err);
    fputs(cli::usage(), stderr);
    return 2;
  }
  g_device = kms::device_open(o.card, err, sizeof err);
  if (g_device == nullptr) {
    LOG("FAIL %s", err);
    return 1;
  }
  int nconn = 0, ncrtc = 0;
  const kms::Connector* conn = kms::connectors(g_device, &nconn);
  const uint32_t* crtc = kms::crtcs(g_device, &ncrtc);
  const char* const names[2] = {o.top, o.bottom};
  kms::Panel panels[2];
  if (!kms::choose(conn, nconn, crtc, ncrtc, names, panels, err, sizeof err)) {
    LOG("FAIL %s", err);
    kms::device_close(g_device);
    return 1;
  }
  g_screens.open(kms::ops(g_device), panels);
  struct sigaction sa = {};
  sa.sa_handler = on_signal;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
  char source[1024];
  const core::Start a = cli::start(o, source, sizeof source);
  g_window[0] = g_window[1] = true;
  const uint64_t id = core::start(a);
  if (id == 0) {
    kms::device_close(g_device);
    return 1;
  }
  const struct timespec tick = {0, 100000000};
  while (core::running(id) && g_signal.load() == 0) nanosleep(&tick, nullptr);
  if (g_signal.load() != 0) LOG("okarina-linux: signal %d: the run is ended", g_signal.load());
  const char* end = core::ended(id);
  char line[800];
  snprintf(line, sizeof line, "%s", end != nullptr ? end : "");
  core::stop(id);
  if (line[0] != '\0') LOG("okarina-linux: %s", line);
  kms::device_close(g_device);
  return 0;
}
