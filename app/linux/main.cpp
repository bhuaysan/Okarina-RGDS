// okarina-linux (ROADMAP item 147, D63): the app's portable core (app/jni/app.cpp, app_core.h) on
// Linux - the RG DS under BananaOS. The two 3DS screens go to two DRM connectors by KMS, each a
// GBM surface with an EGL window surface on EGL_PLATFORM_GBM_KHR
// (`docs/reference/EGL_KHR_platform_gbm - Khronos.txt`), shown by page flips and paced and
// measured on their events (kms.h, platform_linux.cpp); the log
// goes to stderr; the run is the core's, started from the command line (cli.h) and ended by its
// own end, SIGINT or SIGTERM. The sound goes to an ALSA PCM (audio_alsa.cpp); input and the gyro
// are stand-ins (standins.cpp).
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
#include "audio_linux.h"
#include "cli.h"
#include "drm_ops.h"
#include "kms.h"
#include "pcm.h"
#include "platform_linux.h"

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
std::atomic<int> g_signal{0};
void on_signal(int s) { g_signal.store(s); }
}  // namespace

// The EGL display of the GBM device; the other platform functions are platform_linux.cpp's.
namespace platform {
EGLDisplay egl_display() {
  return eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, kms::gbm(g_device), nullptr);
}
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
  linux_platform::open(kms::ops(g_device), panels, o.flip);
  audio::configure(pcm::alsa(), o.audio_device,
                   (unsigned long)o.audio_buffer_ms * audio::kRate / 1000);
  struct sigaction sa = {};
  sa.sa_handler = on_signal;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
  char source[1024];
  const core::Start a = cli::start(o, source, sizeof source);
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
