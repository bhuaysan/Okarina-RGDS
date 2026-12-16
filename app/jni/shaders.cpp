// The program list linked before play, on the device (ROADMAP item 141, slice 2; the rules in
// shader_prep.h, the linking in shader_link.h): Main.java runs shaderPrepare on a thread of its
// own before the run of a packaged or imported game and shows its progress in the import screen's
// look; the run starts when it returns, whatever it returns (a program that is not linked here
// links in play, and app.cpp logs each such link). This file is Android's glue: JNI, the progress
// and stops Main.java reads and asks, and the EGL of Android - the default display, a GLES 3.2
// context on a 16x16 pbuffer.
#include <EGL/egl.h>
#include <dlfcn.h>
#include <jni.h>
#include <stdio.h>

#include <mutex>

#include "app_log.h"
#include "shader_link.h"
#include "shader_prep.h"

namespace {

std::mutex g_mu;                        // held by the running prepare
shader_prep::Progress g_progress;
shader_prep::Stops g_stops;             // shaderStop's (shader_prep.h, "the stops")

EGLDisplay default_display() { return eglGetDisplay(EGL_DEFAULT_DISPLAY); }

EGLContext context32(EGLDisplay display, EGLConfig config, EGLContext share) {
  const EGLint xa[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE};
  return eglCreateContext(display, config, share, xa);
}

// The build's identity (shader_prep::build_id) from the library this code was loaded from, which
// the installer extracts (app/build.sh). Read once a process.
int64_t own_build() {
  static const int64_t id = [] {
    Dl_info at;
    return dladdr(reinterpret_cast<void*>(&default_display), &at) != 0 && at.dli_fname != nullptr
               ? shader_prep::build_id(at.dli_fname)
               : int64_t(0);
  }();
  return id;
}

}  // namespace

// "<result>\n<why>" (shader_prep::result_name; why empty for current and complete). Blocking:
// Main.java calls it on a thread of its own. `files` is the app's files directory, `romfs` the
// run's RomFS spec, `code` the run's code.elf, `pack` the APK's shader pack as such a spec or empty
// (shader_pack.h).
extern "C" JNIEXPORT jstring JNICALL Java_dev_okarina_app_Main_shaderPrepare(
    JNIEnv* env, jclass, jstring files, jstring romfs, jstring code, jstring pack,
    jlong id) {
  const char* f = env->GetStringUTFChars(files, nullptr);
  const char* r = env->GetStringUTFChars(romfs, nullptr);
  const char* e = env->GetStringUTFChars(code, nullptr);
  const char* p = env->GetStringUTFChars(pack, nullptr);
  static thread_local char result[400];  // tests/app's NewStringUTF keeps the pointer
  {
    std::lock_guard<std::mutex> l(g_mu);
    const shader_prep::Stop stop{&g_stops, int64_t(id)};
    if (const int64_t build = own_build(); build != 0) {
      const shader_link::Args a = {f, r, e, build,
                                   shader_link::Egl{default_display, context32, "GLES 3.2", false},
                                   false, p};
      const shader_prep::Outcome o = shader_link::prepare(a, &g_progress, &stop);
      snprintf(result, sizeof result, "%s\n%s", shader_prep::result_name(o.result), o.why);
    } else {
      const char* why = "the app cannot read its own library";
      LOG("shaders: failed: %s: nothing linked ahead", why);
      g_progress.reset();
      g_progress.phase.store(shader_prep::kDone);
      snprintf(result, sizeof result, "%s\n%s", shader_prep::result_name(shader_prep::kFailed), why);
    }
  }
  env->ReleaseStringUTFChars(files, f);
  env->ReleaseStringUTFChars(romfs, r);
  env->ReleaseStringUTFChars(code, e);
  env->ReleaseStringUTFChars(pack, p);
  return env->NewStringUTF(result);
}

// The running prepare's phase (shader_prep::Phase), and its jobs finished of all (0 before the
// list is made).
extern "C" JNIEXPORT jint JNICALL Java_dev_okarina_app_Main_shaderPhase(JNIEnv*, jclass) {
  return jint(g_progress.phase.load());
}
extern "C" JNIEXPORT jint JNICALL Java_dev_okarina_app_Main_shaderDone(JNIEnv*, jclass) {
  return jint(g_progress.done.load());
}
extern "C" JNIEXPORT jint JNICALL Java_dev_okarina_app_Main_shaderTotal(JNIEnv*, jclass) {
  return jint(g_progress.total.load());
}

// Stops the prepare `id` (and any earlier one) before its next link; it then writes no stamp.
extern "C" JNIEXPORT void JNICALL Java_dev_okarina_app_Main_shaderStop(JNIEnv*, jclass,
                                                                          jlong id) {
  g_stops.ask(int64_t(id));
}
