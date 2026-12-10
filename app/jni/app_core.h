// The app's portable core (app.cpp; ROADMAP item 147, D63) and what it asks of the platform it
// runs on. The core is the run: the render thread, the guest's start and end, saves and
// savestates, the end log and the end reason, the layout, the presents and their pacing; it
// includes no Android header (tests/app/run.sh compiles it with none on the include path). The
// platform - on Android the glue in app_android.cpp (JNI, the native windows, liblog, the
// display's frame timestamps) - defines the functions of namespace platform below and app_log
// (app_log.h), and calls the core's entry points (namespace core). The other platform services
// keep their own seams: the audio sink (audio.h), input (input.h), the gyroscope (motion.h).
#ifndef APP_JNI_APP_CORE_H
#define APP_JNI_APP_CORE_H

#include <EGL/egl.h>
#include <stdint.h>

namespace platform {

// --- The two windows: 0 the 3DS top screen, 1 the bottom screen ---------------------------
// Each is called on the core's present lock (g_present_mu: the render thread at its start, the
// core's pause() and resume()), never at the same time as another of them.

// Whether window i is there to make a surface on.
bool has_window(int i);
// A window surface on window i (which is there) for `config`; EGL_NO_SURFACE when none can be
// made (the core logs eglGetError()).
EGLSurface window_surface(int i, EGLDisplay display, EGLConfig config);
// Window i is released (nothing when it is not there); its surface was destroyed before.
void release_window(int i);

// --- The display's clock: when the presented pictures reach the display --------------------
// All on the render thread; times are CLOCK_MONOTONIC nanoseconds. A surface is one the core
// made with window_surface. The core paces and measures its presents on these (DisplayClock in
// app.cpp: the queue to a refresh, the MEASURE and LATE lines); a platform without them returns
// frames false and the presents are shown as soon as they are ready, uncounted.

// A picture's times, in the order the core reads them (late_cause, app.cpp).
enum Stamp : int {
  kRenderingComplete,       // the application's rendering to the surface completed
  kLatch,                   // the compositor chose the picture for its next composition
  kFirstCompositionStart,   // its first composition started
  kCompositionGpuFinished,  // that composition's GPU work finished (0: composed by the display)
  kDisplayPresentTime,      // it started to scan out to the display
  kLastCompositionStart,    // its last composition started
  kStamps
};
// A time not known: the picture was never shown / the event did not occur, or not yet.
constexpr int64_t kStampInvalid = -1, kStampPending = -2;

struct DisplayTimes {
  bool frames;        // per picture: next_frame, frame_times, frame_time_supported
  bool compositor;    // compositor_timing
  bool presentation;  // present_at
};
// Once per run, before the first surface is used, with the EGL display's extension string. May log.
DisplayTimes display_times(const char* egl_ext);
// Collection of the times on for surface s (a new surface: each once, before its first frame).
bool frame_times_on(EGLDisplay display, EGLSurface s);
// Whether surface s reports `name` (a time not supported is never asked for).
bool frame_time_supported(EGLDisplay display, EGLSurface s, Stamp name);
// The id of the next frame swapped on s.
bool next_frame(EGLDisplay display, EGLSurface s, uint64_t* id);
// n times of frame `id` of s into times[] (each a time, kStampInvalid or kStampPending); false
// when they cannot be read (the frame is past the platform's history).
bool frame_times(EGLDisplay display, EGLSurface s, uint64_t id, int n, const Stamp* names,
                 int64_t* times);
// The compositor's next deadline for a new picture, its interval (the refresh period) and its
// latency from composition to the display: v[0], v[1], v[2].
bool compositor_timing(EGLDisplay display, EGLSurface s, int64_t v[3]);
// The next swap on s is shown no earlier than `t`.
bool present_at(EGLDisplay display, EGLSurface s, int64_t t);

}  // namespace platform

#endif  // APP_JNI_APP_CORE_H
