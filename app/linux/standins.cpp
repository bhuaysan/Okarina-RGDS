// okarina-linux's stand-ins for the platform services that have their own seams (app_core.h):
// no sound sink (audio.h; ALSA is slice 4), no input (input.h; evdev is slice 3), and no gyro -
// BananaOS has no IIO gyro driver (ROADMAP D63; motion.h's thread is never started, the run has
// gyro 0). The core starts the run with audio 0 (cli.cpp), so it never opens the sink; these
// answer the calls it still makes: every count zero, nothing played, no press, no turn.
#include "audio.h"
#include "cbtime.h"
#include "input.h"
#include "motion.h"

namespace audio {
bool open() { return false; }
bool start(boundary::Map*) { return false; }
void pause() {}
void resume() {}
void stop() {}
Counts counts() { return Counts(); }
void callback_times(uint32_t* out) {
  for (int k = 0; k < cbtime::kBuckets; ++k) out[k] = 0;  // no callback ran
}
uint32_t callback_max_take() { return 0; }
}  // namespace audio

void input_attach(boundary::Control*) {}
void input_gyro(uint32_t, uint32_t, uint32_t, const int32_t*) {}
void input_place(int, int, int, int, int) {}

void motion_start(const motion::Config&) {}
void motion_pause() {}
void motion_resume() {}
void motion_stop() {}
