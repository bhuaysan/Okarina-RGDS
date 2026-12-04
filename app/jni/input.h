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

// Round 149: a touch at surface point (x, y) (MotionEvent's coordinates, from the surface's top
// left) on the bottom screen drawn at `place` = {left, top, w, h, width} (input_place: an image
// of width x 240 pixels at its top-left corner (left, top), w x h on the surface): bottom-screen
// pixel (floor((x - left) * width / w), floor((y - top) * 240 / h)), (0, 0) the image's top left
// (ledger A180), packed as boundary::Input::touch_xy (x | y << 16); true when that pixel is on
// the screen. Computed in double, where (x - left) * width is exact for every float x, so the
// floor is exact: a point on the line between two surface pixels that show image pixels n - 1
// and n gives n, at 2.0x on the RG DS surface pixel 2n and 2n + 1 both give n. A point off the
// image (left of it, above it, at or beyond its right or bottom edge), or not a number, is no
// touch: the 3DS has no touch outside its screen, and nothing is clamped onto the edge. The
// size is the one present() draws (blit.h, place), so the mapping follows its scale.
inline bool touch_pixel(const int place[5], float x, float y, uint32_t* xy) {
  const int left = place[0], top = place[1], w = place[2], h = place[3], width = place[4];
  if (w <= 0 || h <= 0 || width <= 0) return false;
  const double tx = floor((double(x) - left) * width / w);
  const double ty = floor((double(y) - top) * double(boundary::kTouchHeight) / h);
  if (!(tx >= 0 && ty >= 0 && tx < double(boundary::kTouchWidth) && tx < double(width) &&
        ty < double(boundary::kTouchHeight)))
    return false;  // also NaN
  *xy = uint32_t(tx) | uint32_t(ty) << 16;
  return true;
}

// SELECT's bit of "PAD State" (docs/reference/HID Shared Memory - 3dbrew.html, bit 2; Input.java).
constexpr uint32_t kPadSelect = 1u << 2;

// The boundary's control page, once created and before the guest starts, or nullptr (the render
// thread). Once it has returned, no write of the UI thread into the page it replaced is in flight.
void input_attach(boundary::Control* control);
// app.cpp: a savestate's save (boundary::kStateSave) or load (kStateLoad) the player asked for
// (the UI thread, chord.h); the render thread asks the guest for it at its next frame.
void state_want(uint32_t kind);
// ROADMAP item 128: the sensor thread's (motion.cpp) new accumulated angles (boundary.h,
// "Motion"), written into the sample with its other words; item 133: with the gravity (x, y, z,
// boundary::kGravityUnitsPerG units; all 0: none).
void input_gyro(uint32_t yaw, uint32_t pitch, uint32_t roll, const int32_t grav[3]);
// Where the bottom screen's image of `width` x 240 pixels is drawn on its surface: top-left
// corner (x, y), counted from the surface's top left as touches are, and size w x h (the render
// thread, at the first frame).
void input_place(int x, int y, int w, int h, int width);

#endif  // APP_JNI_INPUT_H
