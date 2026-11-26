// The app's native library (round 078-c, PLAN.md §4.5, ROADMAP D17): one render thread that owns
// the one EGL context, with a window surface on display 0 (the top screen) and one on display 2
// (the bottom screen, a Presentation; docs/spikes/S13-display2-surface-touch.md). It creates the
// boundary file (runtime/shared/boundary.h) in the app's private storage, starts the 32-bit
// guest from the native-library directory (docs/spikes/S8-app-launch.md), and for each frame the
// guest publishes: replays it through runtime/pica (replay.h, Session, in this context), frees
// its slot, and shows the two screens' images as the library hands them over today (240-pixel
// rows, row 0 at the top; card 077 settles the screens' orientation), each centred at its own
// size, or scaled down to fit. Everything it reports goes to logcat, tag "OOT3D".
//
// Measurement (docs/perf.md): every presented frame's time (CLOCK_MONOTONIC, after both swaps)
// is kept from warmup seconds after the first frame for measure seconds; then the frame
// intervals' p50/p95, the app's and the guest's RSS are logged, the guest is asked to stop, and
// the frames still in the ring are read so that frames read equals frames published.
#include <android/log.h>
#include <android/native_window_jni.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <fcntl.h>
#include <jni.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../../runtime/shared/boundary.h"
#include "replay.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "OOT3D", __VA_ARGS__)

extern char** environ;

namespace {

struct Options {
  char files[1024];
  char libs[1024];
  int frames, interval, warmup_s, measure_s, wait_ms;
};

ANativeWindow* g_window[2];
Options g_opt;
pthread_t g_thread;
volatile bool g_quit = false;

uint64_t now_ns() {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
}

// VmRSS of a process in kB, from /proc/<pid>/status; -1 when unreadable.
long rss_kb(pid_t pid) {
  char path[64], line[256];
  snprintf(path, sizeof path, "/proc/%d/status", int(pid));
  FILE* f = fopen(path, "r");
  long kb = -1;
  while (f != nullptr && fgets(line, sizeof line, f) != nullptr)
    if (strncmp(line, "VmRSS:", 6) == 0) kb = strtol(line + 6, nullptr, 10);
  if (f != nullptr) fclose(f);
  return kb;
}

// The blit: one quad covering the viewport, sampling an RGB texture whose bytes are B, G, R.
const char* const kVertex =
    "#version 300 es\n"
    "out vec2 uv;\n"
    "void main() {\n"
    "  vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  uv = vec2(p.x, 1.0 - p.y);\n"  // image row 0 at the top of the viewport
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";
const char* const kFragment =
    "#version 300 es\n"
    "precision mediump float;\n"
    "uniform sampler2D image;\n"
    "in vec2 uv;\n"
    "out vec4 colour;\n"
    "void main() { colour = vec4(texture(image, uv).bgr, 1.0); }\n";

GLuint compile(GLenum kind, const char* text) {
  const GLuint s = glCreateShader(kind);
  glShaderSource(s, 1, &text, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) LOG("FAIL blit shader does not compile");
  return s;
}

struct Screen {
  EGLSurface surface = EGL_NO_SURFACE;
  GLuint texture = 0;
  EGLint width = 0, height = 0;
  int x = 0, y = 0, w = 0, h = 0;  // where the image goes
  bool placed = false;
};

// Shows screen i's image on its surface and swaps.
bool present(EGLDisplay display, EGLContext context, Screen& s, const uint8_t* image,
             uint32_t rows, GLuint program, GLuint vao, int index) {
  if (!eglMakeCurrent(display, s.surface, s.surface, context)) return false;
  if (!s.placed) {
    eglQuerySurface(display, s.surface, EGL_WIDTH, &s.width);
    eglQuerySurface(display, s.surface, EGL_HEIGHT, &s.height);
    // Its own size when it fits, else scaled down keeping its shape.
    float scale = 1.0f;
    if (240 > s.width || int(rows) > s.height)
      scale = fminf(float(s.width) / 240.0f, float(s.height) / float(rows));
    s.w = int(240 * scale), s.h = int(float(rows) * scale);
    s.x = (s.width - s.w) / 2, s.y = (s.height - s.h) / 2;
    s.placed = true;
    glGenTextures(1, &s.texture);
    glBindTexture(GL_TEXTURE_2D, s.texture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGB8, 240, GLsizei(rows));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    eglSwapInterval(display, g_opt.interval);
    // Surface y counts from the bottom; the log gives the top-left corner as screencap sees it.
    LOG("present display %d surface %dx%d image 240x%u at x=%d y=%d size %dx%d", index == 0 ? 0 : 2,
        s.width, s.height, rows, s.x, s.height - s.y - s.h, s.w, s.h);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glDisable(GL_BLEND);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_STENCIL_TEST);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glViewport(0, 0, s.width, s.height);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, s.texture);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);  // 720-byte rows
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 240, GLsizei(rows), GL_RGB, GL_UNSIGNED_BYTE, image);
  glViewport(s.x, s.y, s.w, s.h);
  glUseProgram(program);
  glBindVertexArray(vao);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  return eglSwapBuffers(display, s.surface) == EGL_TRUE;
}

int compare_u64(const void* a, const void* b) {
  const uint64_t x = *static_cast<const uint64_t*>(a), y = *static_cast<const uint64_t*>(b);
  return x < y ? -1 : x > y;
}

void* run(void*) {
  // --- EGL: one context, a window surface per display --------------------------------------
  EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  eglInitialize(display, nullptr, nullptr);
  const EGLint config_attribs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE,
                                   EGL_WINDOW_BIT,      EGL_RED_SIZE,        8,
                                   EGL_GREEN_SIZE,      8,                   EGL_BLUE_SIZE,
                                   8,                   EGL_NONE};
  EGLConfig config;
  EGLint count = 0;
  eglChooseConfig(display, config_attribs, &config, 1, &count);
  const EGLint context_attribs[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2,
                                    EGL_NONE};
  EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attribs);
  Screen screen[2];
  for (int i = 0; i < 2; ++i)
    screen[i].surface = eglCreateWindowSurface(display, config, g_window[i], nullptr);
  if (count != 1 || context == EGL_NO_CONTEXT || screen[0].surface == EGL_NO_SURFACE ||
      screen[1].surface == EGL_NO_SURFACE ||
      !eglMakeCurrent(display, screen[0].surface, screen[0].surface, context)) {
    LOG("FAIL EGL: configs %d, error 0x%x", count, eglGetError());
    return nullptr;
  }
  LOG("GL_RENDERER %s GL_VERSION %s", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  const GLuint program = glCreateProgram();
  glAttachShader(program, compile(GL_VERTEX_SHADER, kVertex));
  glAttachShader(program, compile(GL_FRAGMENT_SHADER, kFragment));
  glLinkProgram(program);
  glUseProgram(program);
  glUniform1i(glGetUniformLocation(program, "image"), 0);
  GLuint vao;
  glGenVertexArrays(1, &vao);

  // --- the boundary and the guest ----------------------------------------------------------
  char path[1200], guest[1200], image[1200], frames[32], save[1200], log[1200];
  snprintf(path, sizeof path, "%s/boundary.bin", g_opt.files);
  snprintf(guest, sizeof guest, "%s/libguest.so", g_opt.libs);
  snprintf(image, sizeof image, "%s/libf_boundary_draw.so", g_opt.libs);
  snprintf(frames, sizeof frames, "%d", g_opt.frames);
  snprintf(save, sizeof save, "%s/save", g_opt.files);
  snprintf(log, sizeof log, "%s/guest.log", g_opt.files);
  mkdir(save, 0700);
  boundary::Map m;
  const char* why;
  if (!boundary::create(path, uint32_t(g_opt.wait_ms), &m, &why)) {
    LOG("FAIL boundary: %s", why);
    return nullptr;
  }
  Session* session = session_open();
  if (session == nullptr) {
    LOG("FAIL out of memory");
    return nullptr;
  }
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, 1, log, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  posix_spawn_file_actions_adddup2(&actions, 1, 2);
  char* argv[] = {guest, image, const_cast<char*>("--frames"), frames,
                  const_cast<char*>("--save-dir"), save, const_cast<char*>("--boundary"), path,
                  nullptr};
  pid_t child = -1;
  const int sp = posix_spawn(&child, guest, &actions, nullptr, argv, environ);
  LOG("guest started: %s pid %d (spawn %d), frames %s, wait %d ms, swap interval %d", guest,
      int(child), sp, frames, g_opt.wait_ms, g_opt.interval);
  if (sp != 0) return nullptr;

  // --- the frames --------------------------------------------------------------------------
  boundary::Control& c = *m.control;
  const size_t max_times = 1u << 20;
  uint64_t* times = static_cast<uint64_t*>(malloc(max_times * sizeof(uint64_t)));
  // The work of a frame without the display: from the slot found to the slot freed (the replay
  // through runtime/pica and the GL calls it queues, not their completion on the GPU).
  uint64_t* work = static_cast<uint64_t*>(malloc(max_times * sizeof(uint64_t)));
  size_t ntimes = 0, nwork = 0;
  uint64_t first = 0, measure_from = 0, measure_to = 0;
  bool stopping = false, ok = true, exited = false;
  int code = -1;
  uint32_t k = 0;
  while (!g_quit) {
    const uint8_t* record;
    uint32_t size;
    bool bad;
    const boundary::Next r = boundary::next(m, k, &record, &size, &bad, &why);
    if (r == boundary::Next::kTimeout) {
      int status;
      if (waitpid(child, &status, WNOHANG) == child) {
        exited = true;
        code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        LOG("FAIL the guest ended without a word, exit %d", code);
        ok = false;
        break;
      }
      continue;
    }
    if (r == boundary::Next::kStopped) {
      if (bad) {
        LOG("FAIL frame %u: %s", k, why);
        boundary::request_stop(m);  // the guest must not wait for ever on a ring nobody reads
      }
      ok = ok && !bad;
      break;
    }
    const uint64_t w0 = now_ns();
    const int rc = session_frame(session, record, size, k, nullptr);
    boundary::done(m, k);
    if (!stopping && measure_from != 0 && w0 >= measure_from && nwork < max_times)
      work[nwork++] = now_ns() - w0;
    if (rc != 0) {
      LOG("%s%s", rc == 2 ? "FAIL " : "", session_line(session));
      ok = false;
      boundary::request_stop(m);
      break;
    }
    ++k;
    uint32_t rows[2];
    const uint8_t* img[2] = {session_screen(session, 0, &rows[0]), session_screen(session, 1, &rows[1])};
    if (img[0] == nullptr || img[1] == nullptr) continue;
    for (int i = 0; i < 2; ++i)
      if (!present(display, context, screen[i], img[i], rows[i], program, vao, i)) {
        LOG("FAIL present display %d: EGL error 0x%x", i, eglGetError());
        ok = false;
      }
    const uint64_t t = now_ns();
    if (first == 0) {
      first = t;
      measure_from = first + uint64_t(g_opt.warmup_s) * 1000000000ull;
      measure_to = measure_from + uint64_t(g_opt.measure_s) * 1000000000ull;
      LOG("first frame shown");
    }
    if (!stopping && t >= measure_from && ntimes < max_times) times[ntimes++] = t;
    if (!stopping && g_opt.measure_s > 0 && t >= measure_to) {
      // The measurement: intervals between frames shown, sorted.
      const size_t n = ntimes - 1;
      for (size_t i = 0; i < n; ++i) times[i] = times[i + 1] - times[i];
      qsort(times, n, sizeof(uint64_t), compare_u64);
      const double p50 = double(times[n / 2]) / 1e6, p95 = double(times[n * 95 / 100]) / 1e6;
      LOG("MEASURE interval %d: %zu frames in %d s after %d s warm-up; frame time p50 %.3f ms "
          "p95 %.3f ms max %.3f ms; fps p50 %.2f p95 %.2f; RSS app %ld kB guest %ld kB",
          g_opt.interval, n, g_opt.measure_s, g_opt.warmup_s, p50, p95,
          double(times[n - 1]) / 1e6, 1000.0 / p50, 1000.0 / p95, rss_kb(getpid()), rss_kb(child));
      qsort(work, nwork, sizeof(uint64_t), compare_u64);
      LOG("MEASURE frame work without the display (%zu frames): p50 %.3f ms p95 %.3f ms max %.3f ms",
          nwork, double(work[nwork / 2]) / 1e6, double(work[nwork * 95 / 100]) / 1e6,
          double(work[nwork - 1]) / 1e6);
      stopping = true;
      boundary::request_stop(m);  // the frames already in the ring are still read
    }
  }
  if (!exited) {
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
    }
    code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
  }
  // A clean end has read every frame the guest published (review 178).
  if (ok && k != boundary::load(c.frame_seq)) {
    LOG("FAIL frames read %u, published %u", k, boundary::load(c.frame_seq));
    ok = false;
  }
  LOG("END %s: frames read %u, published %u, done %u, timeouts guest %u app %u, run_state %u "
      "exit_code %d, guest exit %d",
      ok ? "ok" : "FAIL", k, c.frame_seq, c.frame_done, c.guest_timeouts, c.app_timeouts,
      c.run_state, c.exit_code, code);
  free(times);
  free(work);
  // The last frame stays on both screens until the activity ends.
  return nullptr;
}

}  // namespace

extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Main_start(
    JNIEnv* env, jclass, jobject top, jobject bottom, jstring files, jstring libs, jint frames,
    jint interval, jint warmup_s, jint measure_s, jint wait_ms) {
  g_window[0] = ANativeWindow_fromSurface(env, top);
  g_window[1] = ANativeWindow_fromSurface(env, bottom);
  const char* f = env->GetStringUTFChars(files, nullptr);
  const char* l = env->GetStringUTFChars(libs, nullptr);
  snprintf(g_opt.files, sizeof g_opt.files, "%s", f);
  snprintf(g_opt.libs, sizeof g_opt.libs, "%s", l);
  env->ReleaseStringUTFChars(files, f);
  env->ReleaseStringUTFChars(libs, l);
  g_opt.frames = frames, g_opt.interval = interval, g_opt.warmup_s = warmup_s;
  g_opt.measure_s = measure_s, g_opt.wait_ms = wait_ms;
  pthread_create(&g_thread, nullptr, run, nullptr);
}
