// Host test of the app's audio sink (app/jni/audio.cpp, round 105): the very file the app runs,
// compiled against the AAudio and liblog stand-ins of tests/app/fake/ (tests/app/fake.h), with a
// real boundary file in the scratch directory. One case per process, since the sink is one global
// stream: t_audio_sink <case> <scratch dir>. Prints "PASS <case>" last, or "FAIL <case>: ..."
// and exits 1.
//   play       open, start, a callback on an empty ring (silence), three frames the guest wrote
//              (read), stop: the stream is closed and nothing runs
//   open-fails an openStream that fails: open() false, no stream
//   reopen     an error callback: the stream is closed and a new one opened and started
//   error-in-reopen  the reopened stream reports an error before the reopen has ended: one more
//              reopen (review 196: the sound was lost for the rest of the run)
//   second-run open, an error and its reopen, stop; then open again (a second run in the same
//              process): the counts start at 0, and an error reopens again
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio.h"
#include "fake.h"

namespace {

int failures = 0;
const char* g_case = "";

void check(bool ok, const char* what) {
  if (ok) return;
  printf("FAIL %s: %s\n", g_case, what);
  ++failures;
}

void sleep_ms(int ms) {
  struct timespec t = {ms / 1000, long(ms % 1000) * 1000000L};
  nanosleep(&t, nullptr);
}

// The guest's side: one audio frame of value v into the ring.
bool guest_writes(boundary::Map& m, int16_t v) {
  static boundary::AudioWriter w;
  int16_t frame[boundary::kAudioFrameSamples * 2];
  for (int16_t& s : frame) s = v;
  return boundary::write_audio(m, w, frame) == boundary::Audio::kWritten;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    printf("usage: t_audio_sink <case> <scratch dir>\n");
    return 2;
  }
  g_case = argv[1];
  char path[1024];
  snprintf(path, sizeof path, "%s/%s.bin", argv[2], g_case);
  boundary::Map m;
  const char* why = "";
  if (!boundary::create(path, 100, &m, &why, true, 8)) {
    printf("FAIL %s: boundary: %s\n", g_case, why);
    return 1;
  }
  static int16_t out[2 * 4096];

  if (strcmp(g_case, "play") == 0) {
    check(audio::open(), "open() refused");
    check(fake::streams_open() == 1 && fake::streams_running() == 0, "open() did not open one stream");
    check(audio::start(&m), "start() refused");
    AAudioStream* s = fake::stream_last();
    check(fake::streams_running() == 1, "start() did not start the stream");
    memset(out, 0x55, sizeof out);
    check(fake::pull(s, out, 960), "the stream refused a callback");
    bool silent = true;
    for (int i = 0; i < 2 * 960; ++i) silent = silent && out[i] == 0;
    check(silent && audio::counts().read == 0, "a callback on an empty ring is not silence");
    for (int i = 0; i < 3; ++i) check(guest_writes(m, 1000), "the guest could not write a frame");
    check(fake::pull(s, out, 960), "the stream refused a callback");
    check(audio::counts().read == 3, "the callback did not read the three frames");
    audio::stop();
    check(fake::stream_closed(s) && fake::streams_open() == 0, "stop() left a stream open");
  } else if (strcmp(g_case, "open-fails") == 0) {
    fake::fail_opens(1);
    check(!audio::open(), "open() accepted a stream that did not open");
    check(fake::streams_open() == 0, "a stream is open");
    check(fake::log_lines("AUDIO FAIL AAudioStreamBuilder_openStream") == 1, "no line names the failure");
    check(!audio::start(&m), "start() without a stream succeeded");
    audio::stop();
  } else if (strcmp(g_case, "reopen") == 0) {
    check(audio::open() && audio::start(&m), "open() or start() refused");
    check(fake::fire_error(fake::stream_at(0)), "the error callback was refused");
    check(fake::log_wait("AUDIO reopened after an error", 2000) != nullptr, "no reopen");
    sleep_ms(50);
    check(fake::stream_closed(fake::stream_at(0)), "the stream with the error is still open");
    check(fake::streams_opened() == 2 && fake::streams_running() == 1,
          "the reopened stream is not the one running");
    check(audio::counts().reopened == 1, "counts().reopened is not 1");
    audio::stop();
    check(fake::streams_open() == 0, "stop() left a stream open");
  } else if (strcmp(g_case, "error-in-reopen") == 0) {
    // Review 196: the reopened stream reports an error while the reopen that opened it still
    // runs (here from inside its requestStart). That error must bring a further reopen.
    fake::on_start([](AAudioStream* s) {
      static bool fired = false;
      if (s == fake::stream_at(1) && !fired) {
        fired = true;
        fake::fire_error(s);
      }
    });
    check(audio::open() && audio::start(&m), "open() or start() refused");
    check(fake::fire_error(fake::stream_at(0)), "the error callback was refused");
    int at = -1;
    check(fake::log_wait("AUDIO reopened after an error", 2000, 0, &at) != nullptr, "no reopen");
    check(fake::log_wait("AUDIO reopened after an error", 2000, at + 1) != nullptr,
          "the error of the reopened stream brought no second reopen");
    sleep_ms(50);
    check(fake::streams_opened() == 3 && fake::stream_closed(fake::stream_at(1)) &&
              fake::streams_running() == 1 && !fake::stream_closed(fake::stream_at(2)),
          "the stream that runs is not the one opened after the second error");
    check(audio::counts().reopened == 2, "counts().reopened is not 2");
    audio::stop();
    check(fake::streams_open() == 0, "stop() left a stream open");
  } else if (strcmp(g_case, "second-run") == 0) {
    int at = -1;
    for (int run = 0; run < 2; ++run) {
      check(audio::open() && audio::start(&m), "open() or start() refused");
      check(audio::counts().reopened == 0, "a run's counts do not start at 0");
      check(fake::fire_error(fake::stream_last()), "the error callback was refused");
      check(fake::log_wait("AUDIO reopened after an error", 2000, at + 1, &at) != nullptr,
            run == 0 ? "no reopen in the first run" : "no reopen in the second run");
      sleep_ms(50);
      check(audio::counts().reopened == 1, "counts().reopened is not 1");
      audio::stop();
      check(fake::streams_open() == 0, "stop() left a stream open");
    }
  } else {
    printf("FAIL %s: no such case\n", g_case);
    return 2;
  }
  check(fake::calls_after_close() == 0, "a callback was asked of a closed stream");
  if (failures != 0) return 1;
  printf("PASS %s\n", g_case);
  return 0;
}
