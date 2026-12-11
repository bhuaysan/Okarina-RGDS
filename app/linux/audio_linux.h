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
// ASSUMPTION: a 10 ms period and an 80 ms buffer, with the ring's high-water mark at 24 audio
// frames (117 ms, cli.h), carry the sound over the RG DS Plus's stalls of the guest outside load
// pauses (program-binary loads on Panfrost, 100-230 ms); round 300's screening (docs/perf.md
// 2026-12-11): 40 ms and 8 frames counted 0.25-0.66 % silence outside transition seconds, 80 ms
// and 24 frames 0.04-0.09 %; flips if a measured run counts more than D31's 0.1 % again.
constexpr unsigned kRate = 48000;
constexpr unsigned long kPeriod = 480, kBuffer = 3840;

}  // namespace audio

#endif  // APP_LINUX_AUDIO_LINUX_H
