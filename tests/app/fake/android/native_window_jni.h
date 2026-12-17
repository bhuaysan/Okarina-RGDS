// A host stand-in for <android/native_window_jni.h> (round 105): a window is counted from
// ANativeWindow_fromSurface (one reference) to ANativeWindow_release (tests/app/fake.h).
#pragma once

#include <jni.h>
#include <stdint.h>

struct ANativeWindow;

ANativeWindow* ANativeWindow_fromSurface(JNIEnv* env, jobject surface);
void ANativeWindow_release(ANativeWindow* window);
// The RG DS's panels.
inline int32_t ANativeWindow_getWidth(ANativeWindow*) { return 640; }
inline int32_t ANativeWindow_getHeight(ANativeWindow*) { return 480; }
