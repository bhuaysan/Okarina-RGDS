// okarina-linux's stand-ins for the platform services that have their own seams (app_core.h):
// no input (input.h; evdev is slice 3), and no gyro - BananaOS has no IIO gyro driver (ROADMAP
// D63; motion.h's thread is never started, the run has gyro 0). These answer the calls the core
// still makes: no press, no turn. The sound is audio_alsa.cpp's (slice 4).
#include "input.h"
#include "motion.h"

void input_attach(boundary::Control*) {}
void input_gyro(uint32_t, uint32_t, uint32_t, const int32_t*) {}
void input_place(int, int, int, int, int) {}

void motion_start(const motion::Config&) {}
void motion_pause() {}
void motion_resume() {}
void motion_stop() {}
