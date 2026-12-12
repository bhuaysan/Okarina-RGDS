// okarina-linux's first-start links on the device (prelink.h run()): shader_link::prepare on a
// thread of its own, on the GBM display the run draws on, while this thread shows its progress on
// the panels and asks it to stop on a signal.
//
// The display: platform::egl_display(), the run's own (main.cpp), so the driver's GL_RENDERER and
// GL_VERSION - which the binaries' keys and the stamp hold (fshader.cpp binary_key) - are the run's,
// and no second driver instance stays loaded beside the run's (the display is not terminated:
// the run's render thread initialises the same EGLDisplay again, as on Android). Contexts by
// glcompat::create_context, the run's way (GLES 3.2, else 3.1: Panfrost under BananaOS offers 3.1,
// spike S28); a pbuffer config if the display offers one, else no surface (Mesa's GBM platform;
// spike S45 linked on EGL_PLATFORM_SURFACELESS_MESA with pbuffer configs).
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "app_core.h"
#include "app_log.h"
#include "glcompat.h"
#include "message.h"
#include "prelink.h"
#include "shader_link.h"

namespace prelink {

namespace {

struct Job {
  shader_link::Args args;
  shader_prep::Progress progress;
  shader_prep::Stops stops;
  shader_prep::Stop stop{&stops, 1};
  shader_prep::Outcome outcome = {};
};

void* thread(void* arg) {
  Job& j = *static_cast<Job*>(arg);
  j.outcome = shader_link::prepare(j.args, &j.progress, &j.stop);
  return nullptr;
}

int64_t now_ms() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return int64_t(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}

void sleep_ms(int ms) {
  const timespec t = {ms / 1000, long(ms % 1000) * 1000000};
  nanosleep(&t, nullptr);
}

// The progress is redrawn at most this often (the text changes with every link: 1064 in ~25 s).
constexpr int kTickMs = 250;
// How long a list that is not whole says so before the run starts.
constexpr int kOutcomeMs = 5000;
constexpr char kWait[] = "Please wait";

}  // namespace

shader_prep::Outcome run(kms::Device* device, const kms::Panel panels[2], const char* files,
                         const char* romfs, const char* image, const std::atomic<int>* signal) {
  Job j;
  char spec[1300], code[1300];
  const int64_t id = build_id("/proc/self/exe");
  if (id == 0 || !romfs_spec(files, romfs, spec, sizeof spec) ||
      size_t(snprintf(code, sizeof code, "%s/%s", files, image)) >= sizeof code) {
    j.outcome.result = shader_prep::kFailed;
    snprintf(j.outcome.why, sizeof j.outcome.why, "%s",
             id == 0 ? "okarina-linux cannot read itself (/proc/self/exe)" : "a path is too long");
    LOG("shaders: failed: %s: nothing linked ahead", j.outcome.why);
    return j.outcome;
  }
  j.args = shader_link::Args{files, spec, code, id,
                             shader_link::Egl{platform::egl_display, glcompat::create_context,
                                              "GLES 3", true}};
  pthread_t t;
  if (pthread_create(&t, nullptr, thread, &j) != 0) {
    j.outcome.result = shader_prep::kFailed;
    snprintf(j.outcome.why, sizeof j.outcome.why, "no thread for the links");
    LOG("shaders: failed: %s: nothing linked ahead", j.outcome.why);
    return j.outcome;
  }
  message::Board board;
  bool tried = false;
  const int64_t t0 = now_ms();
  char top[1200], last[1200] = "";
  while (j.progress.phase.load() != shader_prep::kDone) {
    if (signal->load() != 0) j.stops.ask(1);
    const uint32_t phase = j.progress.phase.load();
    // The board from the list on: a current stamp shows nothing (Main.java's rule).
    if (!tried && (phase == shader_prep::kList || phase == shader_prep::kLink)) {
      tried = true;
      char err[256];
      if (!message::board_open(device, panels, &board, err, sizeof err))
        LOG("shaders: the progress is not shown: %s", err);
    }
    if (board.open) {
      progress_text(phase, j.progress.done.load(), j.progress.total.load(),
                    int((now_ms() - t0) / 1000), top, sizeof top);
      if (strcmp(top, last) != 0) {
        message::board_draw(&board, panels, top, kWait);
        snprintf(last, sizeof last, "%s", top);
      }
    }
    sleep_ms(kTickMs);
  }
  pthread_join(t, nullptr);
  // The links' memory peak (S45: ~110 MB on four threads), on a 1 GB device whose run's preload
  // is bounded by MemAvailable (cli.h kPreloadReserveMb).
  if (FILE* f = fopen("/proc/self/status", "re")) {
    char line[128];
    while (fgets(line, sizeof line, f) != nullptr)
      if (strncmp(line, "VmHWM:", 6) == 0 || strncmp(line, "VmRSS:", 6) == 0)
        LOG("shaders: after the links %.*s", int(strcspn(line, "\n")), line);
    fclose(f);
  }
  char why[1200];
  outcome_text(j.outcome, why, sizeof why);
  if (why[0] != '\0' && j.outcome.result != shader_prep::kStopped && signal->load() == 0) {
    char err[256];
    if (!board.open && !message::board_open(device, panels, &board, err, sizeof err))
      LOG("shaders: the outcome is not shown: %s", err);
    message::board_draw(&board, panels, why, "The game starts in a moment");
    for (int ms = 0; ms < kOutcomeMs && signal->load() == 0; ms += kTickMs) sleep_ms(kTickMs);
  }
  message::board_close(device, &board);
  return j.outcome;
}

}  // namespace prelink
