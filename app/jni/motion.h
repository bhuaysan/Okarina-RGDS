// Aiming by motion, the app's sensor thread (D42; app/jni/motion.cpp): the RG
// DS's gyroscope, integrated by motion_core.h, written into the boundary's input sample through
// input.cpp (input_gyro). The UI and render threads serialize lifecycle
// calls under g_present_mu.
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
// The menu opened or the Activity left the screen. Stop accepting events immediately.
void motion_pause();
// Both pauses ended. The sensors are turned on again and their first fresh event only
// re-anchors the time, so the pause is no turn.
void motion_resume();
// The run is released (Main.java stop(), a newer activity's start()): the thread ends, the
// sensors off, and is joined. Returns once it has: no write of it into the boundary is in flight.
void motion_stop();

#endif  // APP_JNI_MOTION_H
