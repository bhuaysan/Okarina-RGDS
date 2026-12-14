// okarina-linux's audio sink (ROADMAP item 147 slice 4, D63): audio.h over an ALSA playback PCM
// (pcm.h), in audio_alsa.cpp. What Linux adds to audio.h: the output device, chosen before the run.
#ifndef APP_LINUX_AUDIO_LINUX_H
#define APP_LINUX_AUDIO_LINUX_H

#include "pcm.h"

namespace audio {

// The device the next open() opens: `ops` (pcm::alsa() on the device, a fake in the tests), the
// PCM's name (alsa-lib's, e.g. "default") and the buffer to ask for, in frames at kRate (0:
// kBuffer). Called before open(); `name` stays valid for the run. Without it open() refuses, by name.
void configure(const pcm::Ops& ops, const char* name, unsigned long buffer = 0);

// The period and buffer the sink asks the device for, in frames at kRate (pcm.h's Params).
// ASSUMPTION: a 10 ms period and a 40 ms buffer, with the ring's high-water mark at 16 audio
// frames (78 ms, cli.h), carry the sound over the RG DS Plus's stalls of the guest; sound then
// lags the picture by up to about 120 ms. Measured on the RG DS Plus on 2026-12-14 with
// tools/linux/play.sh replay (the flip thread in, silence after the first 10 s): the boss fight
// 78 and 82 ms (0.04 %), mostly in its scene change at ~150 s, against 27 ms with 24 frames and
// 80 ms; Hyrule field 0 against 0 ms; the village 0 ms. 12 frames and 40 ms counted 0.09-0.11 %
// on the boss fight, 8 frames and 40 ms 0.13 %. Flips if a measured run counts more than D31's
// 0.1 % silence.
constexpr unsigned kRate = 48000;
constexpr unsigned long kPeriod = 480, kBuffer = 1920;

}  // namespace audio

#endif  // APP_LINUX_AUDIO_LINUX_H
