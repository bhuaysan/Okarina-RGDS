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

}  // namespace platform

#endif  // APP_JNI_APP_CORE_H
