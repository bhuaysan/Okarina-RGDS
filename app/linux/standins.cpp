// okarina-linux's stand-in for the gyro, a platform service with its own seam (app_core.h):
// BananaOS has no IIO gyro driver (ROADMAP D63; motion.h's thread is never started, the run has
// gyro 0). These answer the calls the core still makes: no turn. The input is the portable input
// half's (app/jni/input_core.cpp) fed by evdev.cpp; the sound is audio_alsa.cpp's (slice 4).
#include "motion.h"

void motion_start(const motion::Config&) {}
void motion_pause() {}
void motion_resume() {}
void motion_stop() {}
