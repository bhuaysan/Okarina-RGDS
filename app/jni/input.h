// The app's input half (round 082, app/jni/input.cpp): the render thread tells it where the
// boundary's control page is and where the bottom screen is drawn; Input.java's events arrive on
// the UI thread and are written into the boundary's input block from there.
#ifndef APP_JNI_INPUT_H
#define APP_JNI_INPUT_H

#include <math.h>

#include "../../runtime/shared/boundary.h"

// The RG DS's left stick as the 3DS circle pad (round 096, ledger A254): Android's AXIS_X and
// AXIS_Y, each -1..1 with +1 right and +1 down (MotionEvent's joystick axes), become X and Y of
// boundary::Input::cpad, each -kCpadMax..kCpadMax with Y positive up (HID Shared Memory, PAD
// entry +0xC; ledger A200). Within a radius of kStickDeadZone of the centre the pad is centred
// (0, 0) - a choice of round 096, to keep a resting stick's noise out of the guest; outside it
// each axis is scaled by kCpadMax, rounded to the nearest integer and clamped to the range. The
// game has its own dead zone of 40 (A200), far larger. A value that is not a number is centred.
constexpr float kStickDeadZone = 0.10f;
inline uint32_t stick_cpad(float x, float y) {
  if (!(x == x) || !(y == y) || x * x + y * y < kStickDeadZone * kStickDeadZone) return 0;
  const float m = float(boundary::kCpadMax);
  float cx = roundf(x * m), cy = roundf(-y * m);
  cx = cx < -m ? -m : cx > m ? m : cx;
  cy = cy < -m ? -m : cy > m ? m : cy;
  return boundary::cpad_word(int32_t(cx), int32_t(cy));
}

// The boundary's control page, once created and before the guest starts (the render thread).
void input_attach(boundary::Control* control);
// Where the bottom screen's image of `width` x 240 pixels is drawn on its surface: top-left
// corner (x, y), counted from the surface's top left as touches are, and size w x h (the render
// thread, at the first frame).
void input_place(int x, int y, int w, int h, int width);

#endif  // APP_JNI_INPUT_H
