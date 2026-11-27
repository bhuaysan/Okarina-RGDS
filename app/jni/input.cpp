// The app's input half (round 082, ROADMAP item 68): Input.java's buttons and touches become one
// sample in the boundary's input block (runtime/shared/boundary.h, "Input"), written on the UI
// thread only - the block's one writer. The guest copies the latest sample into HID's shared
// memory once per frame (runtime/hle/ipc_hid.cpp).
//
// A touch is mapped to the 3DS bottom screen as the app draws it (app.cpp, present(): the image,
// centred on its surface, scaled down only when it does not fit): pixel ((x - left) * width / w,
// (y - top) * 240 / h), rounded down, (0, 0) at the image's top left (ledger A180). A finger off
// the image, or before the first frame placed it, is no touch: the 3DS has no touch outside its
// screen, and nothing is clamped onto the edge.
#include "input.h"

#include <android/log.h>
#include <jni.h>
#include <math.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "OOT3D", __VA_ARGS__)

namespace {

boundary::Control* g_control = nullptr;  // set by the render thread, read by the UI thread
int g_place[5];                          // x, y, w, h, width; valid once g_placed is 1
uint32_t g_placed = 0;
boundary::Input g_sample;                // the UI thread's latest sample

void publish() {
  boundary::Control* c = __atomic_load_n(&g_control, __ATOMIC_ACQUIRE);
  if (c != nullptr) boundary::write_input(*c, g_sample);
  // Before the boundary exists the sample is only kept: it is written with the next event.
}

}  // namespace

void input_attach(boundary::Control* control) {
  __atomic_store_n(&g_control, control, __ATOMIC_RELEASE);
}

void input_place(int x, int y, int w, int h, int width) {
  const int v[5] = {x, y, w, h, width};
  for (int i = 0; i < 5; ++i) __atomic_store_n(&g_place[i], v[i], __ATOMIC_RELAXED);
  __atomic_store_n(&g_placed, 1u, __ATOMIC_RELEASE);
  LOG("input: bottom screen %dx240 drawn at x=%d y=%d size %dx%d takes the touches", width, x, y,
      w, h);
}

extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_pad(JNIEnv*, jclass, jint bits) {
  const uint32_t pad = uint32_t(bits) & boundary::kPadMask;
  if (pad == g_sample.pad) return;
  g_sample.pad = pad;
  LOG("input: pad 0x%03x", unsigned(pad));
  publish();
}

extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_touch(JNIEnv*, jclass,
                                                                       jboolean down, jfloat x,
                                                                       jfloat y) {
  uint32_t xy = 0, touched = 0;
  if (down && __atomic_load_n(&g_placed, __ATOMIC_ACQUIRE) != 0) {
    int p[5];
    for (int i = 0; i < 5; ++i) p[i] = __atomic_load_n(&g_place[i], __ATOMIC_RELAXED);
    const float tx = floorf((x - float(p[0])) * float(p[4]) / float(p[2]));
    const float ty = floorf((y - float(p[1])) * float(boundary::kTouchHeight) / float(p[3]));
    if (tx >= 0 && ty >= 0 && tx < float(boundary::kTouchWidth) && tx < float(p[4]) &&
        ty < float(boundary::kTouchHeight)) {
      xy = uint32_t(tx) | uint32_t(ty) << 16;
      touched = 1;
    }
  }
  if (xy == g_sample.touch_xy && touched == g_sample.touch_down) return;
  if (touched != g_sample.touch_down)
    LOG("input: touch %s at %.1f %.1f -> %u %u", touched ? "down" : "up", double(x), double(y),
        unsigned(xy & 0xFFFF), unsigned(xy >> 16));
  g_sample.touch_xy = xy;
  g_sample.touch_down = touched;
  publish();
}
