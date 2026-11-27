// The stand-ins for EGL, GLES, the native window and the replay library under app/jni/app.cpp
// (round 105, tests/app/fake.h): every call succeeds, nothing is drawn; windows, EGL surfaces and
// contexts and replay sessions are counted from their creation to their release, so a test can
// see what a run leaves behind. GLES's prototypes are the system header's (the host's Mesa
// <GLES3/gl32.h>, D13); EGL's are tests/app/fake/EGL/egl.h.
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <time.h>
#include <android/native_window_jni.h>

#include <atomic>
#include <map>
#include <mutex>
#include <set>

#include "fake.h"
#include "profile.h"
#include "replay.h"
#include "targets.h"

struct ANativeWindow {
  int refs = 0;
};
struct Session {
  uint32_t frames = 0;
};

namespace {
// Round 107: which windows and surfaces exist and which surface each thread has current, so a test
// sees a misuse: a surface made on a released window, a present on a destroyed surface, a surface
// destroyed while a thread has it current (the pause's rule, app.cpp g_present_mu).
std::mutex g_egl_mu;
std::set<ANativeWindow*> g_live_windows;
std::set<EGLSurface> g_live_surfaces;
std::map<EGLSurface, int> g_current;  // surface -> threads that have it current
thread_local EGLSurface t_current = EGL_NO_SURFACE;
std::atomic<int> g_misuse{0};
std::atomic<bool> g_no_surfaceless{false};
std::atomic<int> g_depth_check_ms{0};
std::atomic<int> g_windows{0}, g_surfaces{0}, g_contexts{0}, g_sessions{0}, g_frames{0};
std::atomic<bool> g_session_fails{false};
int g_display, g_config, g_context;
}  // namespace

namespace fake {
int windows_live() { return g_windows.load(); }
int egl_surfaces_live() { return g_surfaces.load(); }
int egl_contexts_live() { return g_contexts.load(); }
int sessions_live() { return g_sessions.load(); }
int frames_replayed() { return g_frames.load(); }
void session_fails(bool fails) { g_session_fails.store(fails); }
int egl_misuse() { return g_misuse.load(); }
void no_surfaceless(bool none) { g_no_surfaceless.store(none); }
void depth_check_ms(int ms) { g_depth_check_ms.store(ms); }
}  // namespace fake

// --- the native window ----------------------------------------------------------------------
ANativeWindow* ANativeWindow_fromSurface(JNIEnv*, jobject) {
  ANativeWindow* w = new ANativeWindow;
  w->refs = 1;
  ++g_windows;
  std::lock_guard<std::mutex> l(g_egl_mu);
  g_live_windows.insert(w);
  return w;
}
void ANativeWindow_release(ANativeWindow* w) {
  if (w == nullptr) return;
  if (--w->refs == 0) {
    --g_windows;
    std::lock_guard<std::mutex> l(g_egl_mu);
    g_live_windows.erase(w);
    delete w;
  }
}

// --- EGL ------------------------------------------------------------------------------------
EGLDisplay eglGetDisplay(EGLNativeDisplayType) { return &g_display; }
EGLBoolean eglInitialize(EGLDisplay, EGLint*, EGLint*) { return EGL_TRUE; }
EGLBoolean eglChooseConfig(EGLDisplay, const EGLint*, EGLConfig* configs, EGLint, EGLint* n) {
  *configs = &g_config;
  *n = 1;
  return EGL_TRUE;
}
EGLContext eglCreateContext(EGLDisplay, EGLConfig, EGLContext, const EGLint*) {
  ++g_contexts;
  return &g_context;
}
EGLSurface eglCreateWindowSurface(EGLDisplay, EGLConfig, EGLNativeWindowType win, const EGLint*) {
  if (win == nullptr) return EGL_NO_SURFACE;
  std::lock_guard<std::mutex> l(g_egl_mu);
  if (g_live_windows.count(win) == 0) {
    ++g_misuse;
    return EGL_NO_SURFACE;
  }
  ++g_surfaces;
  g_live_surfaces.insert(win);
  return win;  // a distinct, non-null handle per window
}
EGLBoolean eglMakeCurrent(EGLDisplay, EGLSurface draw, EGLSurface, EGLContext ctx) {
  std::lock_guard<std::mutex> l(g_egl_mu);
  if (draw != EGL_NO_SURFACE && g_live_surfaces.count(draw) == 0) {
    ++g_misuse;
    return EGL_FALSE;
  }
  if (draw == EGL_NO_SURFACE && ctx != EGL_NO_CONTEXT && g_no_surfaceless.load()) return EGL_FALSE;
  if (t_current != EGL_NO_SURFACE && --g_current[t_current] == 0) g_current.erase(t_current);
  t_current = draw;
  if (draw != EGL_NO_SURFACE) ++g_current[draw];
  return EGL_TRUE;
}
const char* eglQueryString(EGLDisplay, EGLint name) {
  if (name != EGL_EXTENSIONS) return nullptr;
  return g_no_surfaceless.load() ? "EGL_KHR_fence_sync" : "EGL_KHR_fence_sync EGL_KHR_surfaceless_context";
}
EGLint eglGetError(void) { return EGL_SUCCESS; }
EGLBoolean eglQuerySurface(EGLDisplay, EGLSurface, EGLint attribute, EGLint* value) {
  *value = attribute == EGL_WIDTH ? 640 : 480;
  return EGL_TRUE;
}
EGLBoolean eglSwapInterval(EGLDisplay, EGLint) { return EGL_TRUE; }
EGLBoolean eglSwapBuffers(EGLDisplay, EGLSurface s) {
  std::lock_guard<std::mutex> l(g_egl_mu);
  if (g_live_surfaces.count(s) == 0 || s != t_current) {
    ++g_misuse;
    return EGL_FALSE;
  }
  return EGL_TRUE;
}
__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char*) { return nullptr; }
EGLBoolean eglDestroySurface(EGLDisplay, EGLSurface s) {
  if (s == EGL_NO_SURFACE) return EGL_TRUE;
  std::lock_guard<std::mutex> l(g_egl_mu);
  if (g_live_surfaces.erase(s) == 0 || g_current.count(s) != 0) ++g_misuse;
  --g_surfaces;
  return EGL_TRUE;
}
EGLBoolean eglDestroyContext(EGLDisplay, EGLContext c) {
  if (c != EGL_NO_CONTEXT) --g_contexts;
  return EGL_TRUE;
}
EGLBoolean eglReleaseThread(void) { return EGL_TRUE; }

// --- GLES: what app.cpp calls ------------------------------------------------------------------
GLuint GL_APIENTRY glCreateShader(GLenum) { return 1; }
void GL_APIENTRY glShaderSource(GLuint, GLsizei, const GLchar* const*, const GLint*) {}
void GL_APIENTRY glCompileShader(GLuint) {}
void GL_APIENTRY glGetShaderiv(GLuint, GLenum, GLint* params) { *params = GL_TRUE; }
void GL_APIENTRY glDeleteShader(GLuint) {}
const GLubyte* GL_APIENTRY glGetString(GLenum) {
  return reinterpret_cast<const GLubyte*>("fake");
}
void GL_APIENTRY glBindFramebuffer(GLenum, GLuint) {}
void GL_APIENTRY glDisable(GLenum) {}
void GL_APIENTRY glColorMask(GLboolean, GLboolean, GLboolean, GLboolean) {}
void GL_APIENTRY glViewport(GLint, GLint, GLsizei, GLsizei) {}
void GL_APIENTRY glClearColor(GLfloat, GLfloat, GLfloat, GLfloat) {}
void GL_APIENTRY glClear(GLbitfield) {}
void GL_APIENTRY glActiveTexture(GLenum) {}
void GL_APIENTRY glBindTexture(GLenum, GLuint) {}
void GL_APIENTRY glBindSampler(GLuint, GLuint) {}
void GL_APIENTRY glUseProgram(GLuint) {}
void GL_APIENTRY glUniform1i(GLint, GLint) {}
GLint GL_APIENTRY glGetUniformLocation(GLuint, const GLchar*) { return 0; }
void GL_APIENTRY glBindVertexArray(GLuint) {}
void GL_APIENTRY glDrawArrays(GLenum, GLint, GLsizei) {}
void GL_APIENTRY glFinish(void) {}
GLenum GL_APIENTRY glGetError(void) { return GL_NO_ERROR; }
void GL_APIENTRY glGetIntegerv(GLenum, GLint* data) { *data = 0; }
GLuint GL_APIENTRY glCreateProgram(void) { return 2; }
void GL_APIENTRY glAttachShader(GLuint, GLuint) {}
void GL_APIENTRY glLinkProgram(GLuint) {}
void GL_APIENTRY glDeleteProgram(GLuint) {}
void GL_APIENTRY glGenVertexArrays(GLsizei n, GLuint* arrays) {
  for (GLsizei i = 0; i < n; ++i) arrays[i] = 3;
}
void GL_APIENTRY glDeleteVertexArrays(GLsizei, const GLuint*) {}

// --- the replay library (runtime/pica/replay): a session that accepts every frame --------------
Session* session_open() {
  if (g_session_fails.load()) return nullptr;
  ++g_sessions;
  return new Session;
}
int session_frame(Session* s, const uint8_t*, uint32_t, uint32_t, const Shot*) {
  ++s->frames;
  ++g_frames;
  return 0;
}
const char* session_line(const Session*) { return "pica: fake session"; }
uint32_t session_screen_texture(Session*, int screen, uint32_t* rows) {
  *rows = screen == 0 ? 400 : 320;
  return 7;
}
bool session_screen_loaded(const Session*, int) { return true; }
void session_close(Session* s) {
  if (s == nullptr) return;
  --g_sessions;
  delete s;
}

namespace targets {
Targets::~Targets() {}
bool Targets::flush(const pica::Gpu&, uint32_t*) { return true; }
bool Targets::invalidate(const pica::Gpu&, uint32_t*) { return true; }
bool Targets::depth_check(uint32_t, uint32_t, uint32_t) {
  // Round 107: a start-up of a given length (fake::depth_check_ms, per part).
  const int ms = g_depth_check_ms.load();
  if (ms > 0) {
    struct timespec t = {ms / 1000, long(ms % 1000) * 1000000L};
    nanosleep(&t, nullptr);
  }
  return true;
}
}  // namespace targets

namespace profile {
bool on = false, finish = false;
uint64_t ns[kStages];
void reset() {
  for (uint64_t& v : ns) v = 0;
}
}  // namespace profile
