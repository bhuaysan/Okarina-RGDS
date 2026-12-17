// Aiming by motion, the app's sensor thread (ROADMAP item 128, D42; app/jni/motion.cpp): the RG
// DS's gyroscope, integrated by motion_core.h, written into the boundary's input sample through
// input.cpp (input_gyro). Every call here is the UI thread's (app.cpp's JNI entry points).
#ifndef APP_JNI_MOTION_H
#define APP_JNI_MOTION_H

#include "motion_core.h"

// A run starts (Main.java start()): the sensor thread starts with the sensors on, unless
// cfg.enable is false (then there is no thread and the angles stay 0). A thread of an earlier run
// is stopped first.
void motion_start(const motion::Config& cfg);
// The lower screen's Display.getRotation() (0-3), for motion::to_screen; set before the run starts,
// taken by motion_start's thread. 0 until it is set.
void motion_rotation(int rotation);
// The activity left the screen (Main.java pause()): the sensors are turned off.
void motion_pause();
// It is back (Main.java resume()): the sensors are turned on again; their first event only
// re-anchors the time, so the pause is no turn.
void motion_resume();
// The run is released (Main.java stop(), a newer activity's start()): the thread ends, the
// sensors off, and is joined. Returns once it has: no write of it into the boundary is in flight.
void motion_stop();

#endif  // APP_JNI_MOTION_H
