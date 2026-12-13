// okarina-linux's stand-in for the gyro, a platform service with its own seam (app_core.h):
// the RG DS Plus has no motion sensor (measured on the device on 2026-12-14: no chip answers on
// I2C buses 0, 2 and 5, nor on the free I2C-capable pins GPIO1_A0/A1, GPIO2_B1/B2 and
// GPIO0_B5/B6; the RG DS has an ICM-42607 on bus 2 at 0x68). motion.h's thread is never started,
// the run has gyro 0. These answer the calls the core still makes: no turn. The input is the
// portable input half's (app/jni/input_core.cpp) fed by evdev.cpp; the sound is audio_alsa.cpp's.
#include "motion.h"

void motion_start(const motion::Config&) {}
void motion_pause() {}
void motion_resume() {}
void motion_stop() {}
