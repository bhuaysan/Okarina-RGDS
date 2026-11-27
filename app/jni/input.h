// The app's input half (round 082, app/jni/input.cpp): the render thread tells it where the
// boundary's control page is and where the bottom screen is drawn; Input.java's events arrive on
// the UI thread and are written into the boundary's input block from there.
#ifndef APP_JNI_INPUT_H
#define APP_JNI_INPUT_H

#include "../../runtime/shared/boundary.h"

// The boundary's control page, once created and before the guest starts (the render thread).
void input_attach(boundary::Control* control);
// Where the bottom screen's image of `width` x 240 pixels is drawn on its surface: top-left
// corner (x, y), counted from the surface's top left as touches are, and size w x h (the render
// thread, at the first frame).
void input_place(int x, int y, int w, int h, int width);

#endif  // APP_JNI_INPUT_H
