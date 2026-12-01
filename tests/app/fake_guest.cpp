// A host stand-in for the guest under the app's host test (round 105, tests/app/t_app.cpp): run
// by app/jni/app.cpp as <libs>/libguest.so with the app's own argument list, it takes what to do
// from the image's file name (the last part of its first argument):
//   frames  attaches to --boundary, publishes --frames N minimal frame records (boundary.h
//           next()'s checks: the record's magic, number and size) and ends as the guest does:
//           kStopped and exit 4 after N frames, exit 5 when the app asks it to stop, 6 when the
//           app is gone
//   slow    as frames, one frame every 150 ms
//   paced   as frames, frame k published at k refreshes of 60 Hz (CLOCK_MONOTONIC, from its start)
//           plus a jitter of -8 to +8 ms that repeats every 5 frames (round 130: a guest released
//           by the audio sink's callbacks, not at the refresh)
//   quiet   publishes 2 frames, then never publishes, reads nothing and never exits (a guest
//           that has gone quiet: review 122's orphan)
//   stubborn  as quiet, and it ignores SIGTERM: only the SIGKILL ends it (round 133)
//   exit    exits 2 at once without touching the boundary
//   sound   falsify round 144: as frames, one every 10 ms, each after 4 audio frames through the
//           audio ring (write_audio: the app's reading and its high-water mark pace it)
//   sound-threads  falsify round 148: as sound, with two more threads that only sleep (the guest
//           has threads besides its main one: app.cpp wake_nice walks them all)
// Round 150: with --record-input <file> (the app's recording of an owner's play) it writes the
// line "# fake guest record" into that file, as the guest makes it, and names it in its log.
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../../runtime/shared/boundary.h"

namespace {
void* sleeper(void*) {
  for (;;) pause();
  return nullptr;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  const char* mode = strrchr(argv[1], '/');
  mode = mode != nullptr ? mode + 1 : argv[1];
  const char* path = nullptr;
  uint32_t frames = 0;
  for (int i = 2; i + 1 < argc; ++i) {
    if (strcmp(argv[i], "--record-input") == 0) {
      FILE* f = fopen(argv[i + 1], "w");
      if (f == nullptr || fputs("# fake guest record\n", f) < 0 || fclose(f) != 0) return 2;
      fprintf(stderr, "fake guest: record %s\n", argv[i + 1]);
    }
    if (strcmp(argv[i], "--lever") == 0) fprintf(stderr, "fake guest: lever %s\n", argv[i + 1]);
    if (strcmp(argv[i], "--boundary") == 0) path = argv[i + 1];
    if (strcmp(argv[i], "--frames") == 0) frames = uint32_t(strtoul(argv[i + 1], nullptr, 10));
  }
  fprintf(stderr, "fake guest: %s, %u frames\n", mode, frames);
  if (strcmp(mode, "exit") == 0) return 2;
  boundary::Map m;
  const char* why = "";
  if (path == nullptr || !boundary::attach(path, &m, &why)) {
    fprintf(stderr, "fake guest: FAIL boundary: %s\n", why);
    return 2;
  }
  boundary::set_state(m, boundary::kRunning, 0);
  const bool stubborn = strcmp(mode, "stubborn") == 0;
  const bool quiet = strcmp(mode, "quiet") == 0 || stubborn, slow = strcmp(mode, "slow") == 0;
  const bool paced = strcmp(mode, "paced") == 0;
  const bool threads = strcmp(mode, "sound-threads") == 0;
  const bool sound = strcmp(mode, "sound") == 0 || threads;
  for (int i = 0; threads && i < 2; ++i) {
    pthread_t t;
    if (pthread_create(&t, nullptr, sleeper, nullptr) != 0) return 2;
  }
  boundary::AudioWriter writer;
  static const int16_t silence[2 * boundary::kAudioFrameSamples] = {};
  struct timespec start;
  clock_gettime(CLOCK_MONOTONIC, &start);
  if (quiet) frames = 2;
  if (stubborn) signal(SIGTERM, SIG_IGN);
  for (uint32_t k = 0; k < frames; ++k) {
    if (slow) usleep(150000);  // longer than the 100 ms wait: the app times out between frames
    if (paced) {
      const long long jitter_ns = (long long)(int(k * 7 % 5) - 2) * 4000000;
      const long long at = (long long)start.tv_sec * 1000000000 + start.tv_nsec +
                           (long long)k * 16666667 + jitter_ns + 50000000;
      const struct timespec t = {time_t(at / 1000000000), long(at % 1000000000)};
      while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, nullptr) != 0) {
      }
    }
    if (sound) usleep(10000);
    for (int i = 0; sound && m.control->audio_consumer != 0 && i < 4; ++i) {
      switch (boundary::write_audio(m, writer, silence)) {
        case boundary::Audio::kWritten:
        case boundary::Audio::kDropped:
          continue;
        case boundary::Audio::kStop:
          boundary::set_state(m, boundary::kStopped, 5);
          return 5;
        case boundary::Audio::kGone:
          return 6;
        case boundary::Audio::kBad:
          return 3;
      }
    }
    const uint32_t record[4] = {0x4D415246u, k, 16, 0};  // "FRAM", frame k, 16 bytes, 0 records
    switch (boundary::publish(m, k, record, sizeof record)) {
      case boundary::Publish::kOk:
        continue;
      case boundary::Publish::kStop:
        boundary::set_state(m, boundary::kStopped, 5);
        return 5;
      case boundary::Publish::kGone:
        return 6;
      case boundary::Publish::kTooBig:
        return 3;
    }
  }
  if (quiet)
    for (;;) pause();
  boundary::set_state(m, boundary::kStopped, 4);
  return 4;
}
