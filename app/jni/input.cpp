// The app's input half (round 082, ROADMAP item 68): Input.java's buttons and touches become one
// sample in the boundary's input block (runtime/shared/boundary.h, "Input"), written on the UI
// thread and (its angles) the sensor thread, one at a time under g_mu (below). The guest copies the latest sample into HID's shared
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
//
// The control page is used only under g_mu: input_attach (the render thread) swaps it under the
// lock, so once input_attach(nullptr) has returned no UI-thread write into the old page is in
// flight, and the render thread may unmap it - as it does between the runs of a savestate's load
// (app.cpp, run()) while the UI thread goes on taking events.
//
// ROADMAP item 128: the sensor thread (motion.cpp) writes the sample's angles (input_gyro). The
// sample's two writers take turns under g_mu: each changes its own fields of g_sample and writes
// the whole sample (boundary::write_sample) inside the lock, so the boundary's input block still
// has one writer at a time (its sequence lock needs no more), every sample holds the newest
// buttons, stick, touch and angles together, and the latch sees every sample in order. A field is
// read outside the lock only by the thread that writes it.
#include "input.h"

#include <android/log.h>
#include <jni.h>
#include <math.h>

#include <mutex>

#include "chord.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "OOT3D", __VA_ARGS__)

extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_counter(JNIEnv*, jclass);  // app.cpp
extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_mark(JNIEnv*, jclass);  // below

namespace {

std::mutex g_mu;                         // g_control, and every write through it
boundary::Control* g_control = nullptr;  // under g_mu: set by the render thread, used by the UI thread
int g_place[5];                          // x, y, w, h, width; valid once g_placed is 1
uint32_t g_placed = 0;
boundary::Input g_sample;                // the UI thread's latest sample
boundary::Latch g_latch;                 // the buttons latched for the guest (UI thread only)
Chord g_chord;                           // the stick clicks (UI thread only, chord.h)
uint32_t g_pad_held = 0;                 // the pad as Input.java gave it last, SELECT included

// Changes the sample by `set` and writes it, under g_mu.
template <class F>
void publish(F set) {
  std::lock_guard<std::mutex> l(g_mu);
  set(g_sample);
  if (g_control != nullptr) boundary::write_sample(*g_control, g_latch, g_sample);
  // Before the boundary exists the sample is only kept: it is written with the next event.
}

// The game's pad from the held one: SELECT left out while a load's chord holds it (chord.h).
void set_pad(uint32_t held) {
  const uint32_t pad = g_chord.pad(held, kPadSelect);
  if (pad == g_sample.pad) return;
  publish([pad](boundary::Input& in) { in.pad = pad; });
  LOG("input: pad 0x%03x", unsigned(pad));
}

}  // namespace

void input_attach(boundary::Control* control) {
  std::lock_guard<std::mutex> l(g_mu);
  g_control = control;
}

void input_gyro(uint32_t yaw, uint32_t pitch, uint32_t roll, const int32_t grav[3]) {
  const int32_t gx = grav[0], gy = grav[1], gz = grav[2];
  publish([yaw, pitch, roll, gx, gy, gz](boundary::Input& in) {
    in.gyro_yaw = yaw;
    in.gyro_pitch = pitch;
    in.gyro_roll = roll;
    in.grav_x = gx;
    in.grav_y = gy;
    in.grav_z = gz;
  });
}

void input_place(int x, int y, int w, int h, int width) {
  const int v[5] = {x, y, w, h, width};
  for (int i = 0; i < 5; ++i) __atomic_store_n(&g_place[i], v[i], __ATOMIC_RELAXED);
  __atomic_store_n(&g_placed, 1u, __ATOMIC_RELEASE);
  LOG("input: bottom screen %dx240 drawn at x=%d y=%d size %dx%d takes the touches", width, x, y,
      w, h);
}

extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_pad(JNIEnv*, jclass, jint bits) {
  g_pad_held = uint32_t(bits) & boundary::kPadMask;
  set_pad(g_pad_held);
}

// ROADMAP item 131 (chord.h): Input.java's L3 (0) and R3 (1), pressed or released, on the UI
// thread: a mark, R3's counter, or a savestate's save or load for the render thread
// (app.cpp, state_want), which asks the guest at its next frame.
extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_thumb(JNIEnv* env, jclass cls,
                                                                       jint which, jboolean down) {
  const bool select = (g_pad_held & kPadSelect) != 0;
  switch (g_chord.click(int(which), down != 0, select)) {
    case ChordAction::kNone:
      break;
    case ChordAction::kMark:
      Java_dev_oot3dnative_app_Input_mark(env, cls);
      break;
    case ChordAction::kCounter:
      Java_dev_oot3dnative_app_Input_counter(env, cls);
      break;
    case ChordAction::kSave:
      LOG("input: L3+R3: save the state");
      state_want(boundary::kStateSave);
      break;
    case ChordAction::kLoad:
      LOG("input: SELECT+L3+R3: load the state; SELECT is kept from the game until it is released");
      set_pad(g_pad_held);  // SELECT taken back from the game
      state_want(boundary::kStateLoad);
      break;
  }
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
  publish([xy, touched](boundary::Input& in) {
    in.touch_xy = xy;
    in.touch_down = touched;
  });
}

extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_stick(JNIEnv*, jclass, jfloat x,
                                                                       jfloat y) {
  const uint32_t cpad = stick_cpad(x, y);
  if (cpad == g_sample.cpad) return;
  if (cpad == 0 || g_sample.cpad == 0)  // a line when the stick leaves or reaches the centre
    LOG("input: stick %.2f %.2f -> cpad %d %d", double(x), double(y), int(int16_t(cpad & 0xFFFF)),
        int(int16_t(cpad >> 16)));
  publish([cpad](boundary::Input& in) { in.cpad = cpad; });
}

// ROADMAP item 146: Main.java's window lost the focus (Input.focusLost, on the UI thread). An
// unfocused window gets no key or joystick events, so what is held now would stay held for the
// game until the same control moves again: every button (SELECT included) is released, the
// stick centred and both clicks counted as up with no action (chord.h, release). The touch is
// left alone: the view's own ACTION_UP/CANCEL ends it, as before.
extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_lost(JNIEnv*, jclass) {
  g_chord.release();
  g_pad_held = 0;
  const bool held = g_sample.pad != 0 || g_sample.cpad != 0;
  if (held) {
    publish([](boundary::Input& in) {
      in.pad = 0;
      in.cpad = 0;
    });
  }
  g_chord.pad(0, kPadSelect);  // ends a load's hold on SELECT
  LOG("input: focus lost: %s", held ? "the buttons and the stick released" : "nothing held");
}

// Round 150 (ROADMAP item 104): Input.java's L3, on the UI thread - the app_mark word's one
// writer: one mark more for the guest, which logs it and writes it into the run's recording at
// the frame it reads it (runtime/shared/boundary.h, "Marks"). Before the boundary exists there is
// no run to mark.
extern "C" JNIEXPORT void JNICALL Java_dev_oot3dnative_app_Input_mark(JNIEnv*, jclass) {
  std::lock_guard<std::mutex> l(g_mu);
  boundary::Control* c = g_control;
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
  std::lock_guard<std::mutex> l(g_mu);
  boundary::Control* c = g_control;
  if (c == nullptr) {
    LOG("system event %s: no run to tell", name);
    return;
  }
  boundary::send_event(*c, uint32_t(event));
  LOG("system event %s written for the guest (app_event 0x%08x)", name,
      unsigned(boundary::load(c->app_event)));
}
