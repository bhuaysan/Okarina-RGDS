// The app's input half (round 082, ROADMAP item 68): Input.java's buttons and touches become one
// sample in the boundary's input block (runtime/shared/boundary.h, "Input"), written on the UI
// thread only - the block's one writer. The guest copies the latest sample into HID's shared
// memory once per frame (runtime/hle/ipc_hid.cpp).
//
// A touch is mapped to the 3DS bottom screen as the app draws it (app.cpp, present(): since
// round 149 the image at the largest size its surface holds, centred, blit.h; on the RG DS 2.0x,
// the whole lower panel): input.h, touch_pixel. A finger off the image, or before the first
// frame placed it, is no touch: the 3DS has no touch outside its screen, and nothing is clamped
// onto the edge.
//
// Round 096: the left stick is the circle pad (input.h, stick_cpad), and every sample goes
// through boundary::write_sample, whose latch keeps a press shorter than one guest frame for the
// next frame the guest reads.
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
boundary::Latch g_latch;                 // the buttons latched for the guest (UI thread only)

void publish() {
  boundary::Control* c = __atomic_load_n(&g_control, __ATOMIC_ACQUIRE);
  if (c != nullptr) boundary::write_sample(*c, g_latch, g_sample);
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
    touched = touch_pixel(p, x, y, &xy) ? 1 : 0;
  }
  if (xy == g_sample.touch_xy && touched == g_sample.touch_down) return;
  if (touched != g_sample.touch_down)
    LOG("input: touch %s at %.1f %.1f -> %u %u", touched ? "down" : "up", double(x), double(y),
        unsigned(xy & 0xFFFF), unsigned(xy >> 16));
  g_sample.touch_xy = xy;
  g_sample.touch_down = touched;
  publish();
}

extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_stick(JNIEnv*, jclass, jfloat x,
                                                                       jfloat y) {
  const uint32_t cpad = stick_cpad(x, y);
  if (cpad == g_sample.cpad) return;
  if (cpad == 0 || g_sample.cpad == 0)  // a line when the stick leaves or reaches the centre
    LOG("input: stick %.2f %.2f -> cpad %d %d", double(x), double(y), int(int16_t(cpad & 0xFFFF)),
        int(int16_t(cpad >> 16)));
  g_sample.cpad = cpad;
  publish();
}

// Round 150 (ROADMAP item 104): Input.java's L3, on the UI thread - the app_mark word's one
// writer: one mark more for the guest, which logs it and writes it into the run's recording at
// the frame it reads it (runtime/shared/boundary.h, "Marks"). Before the boundary exists there is
// no run to mark.
extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_mark(JNIEnv*, jclass) {
  boundary::Control* c = __atomic_load_n(&g_control, __ATOMIC_ACQUIRE);
  if (c == nullptr) {
    LOG("input: mark: no run to mark");
    return;
  }
  boundary::send_mark(*c);
  LOG("input: mark %u written for the guest", unsigned(boundary::load(c->app_mark)));
}

// Round 138 (ROADMAP item 74): Main.java's onPause, on the UI thread - the app_event word's one
// writer, as for the input block: HOME (boundary::kEventHome) or SLEEP (kEventSleep) for the
// game, taken by the guest at a later frame once APT can take a notification
// (runtime/shared/boundary.h, "System events"). Before the boundary exists there is no game to
// tell; after the run's end the word is written and nobody reads it.
extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Main_system(JNIEnv*, jclass, jint event) {
  const char* name = event == jint(boundary::kEventHome)    ? "HOME"
                     : event == jint(boundary::kEventSleep) ? "SLEEP"
                                                            : nullptr;
  if (name == nullptr) {
    LOG("FAIL system event %d: not HOME or SLEEP, not sent", int(event));
    return;
  }
  boundary::Control* c = __atomic_load_n(&g_control, __ATOMIC_ACQUIRE);
  if (c == nullptr) {
    LOG("system event %s: no run to tell", name);
    return;
  }
  boundary::send_event(*c, uint32_t(event));
  LOG("system event %s written for the guest (app_event 0x%08x)", name,
      unsigned(boundary::load(c->app_event)));
}
