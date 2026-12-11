// okarina-linux's audio sink (ROADMAP item 147 slice 4, D63): audio.h over an ALSA playback PCM
// (pcm.h), in audio_alsa.cpp. What Linux adds to audio.h: the output device, chosen before the run.
#ifndef APP_LINUX_AUDIO_LINUX_H
#define APP_LINUX_AUDIO_LINUX_H

#include "pcm.h"

namespace audio {

// The device the next open() opens: `ops` (pcm::alsa() on the device, a fake in the tests) and the
// PCM's name (alsa-lib's, e.g. "default"). Called before open(); `name` stays valid for the run.
// Without it open() refuses, by name.
void configure(const pcm::Ops& ops, const char* name);

// The period and buffer the sink asks the device for, in frames at kRate (pcm.h's Params).
// ASSUMPTION: a 10 ms period and a 40 ms buffer keep the sound without underruns on the RG DS
// Plus while the render thread and the guest's four threads share its four cores - on Android the
// RG DS's mixer pulled 20 ms bursts (S15 Q3) and the ring's high-water mark of 8 audio frames
// (39 ms) was sized on them; flips if a measured run with sound counts underruns outside its
// load pauses (MEASURE audio), then the buffer grows first.
constexpr unsigned kRate = 48000;
constexpr unsigned long kPeriod = 480, kBuffer = 1920;

}  // namespace audio

#endif  // APP_LINUX_AUDIO_LINUX_H
