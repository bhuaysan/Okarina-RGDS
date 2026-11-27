// A host stand-in for the guest under the app's host test (round 105, tests/app/t_app.cpp): run
// by app/jni/app.cpp as <libs>/libguest.so with the app's own argument list, it takes what to do
// from the image's file name (the last part of its first argument):
//   frames  attaches to --boundary, publishes --frames N minimal frame records (boundary.h
//           next()'s checks: the record's magic, number and size) and ends as the guest does:
//           kStopped and exit 4 after N frames, exit 5 when the app asks it to stop, 6 when the
//           app is gone
//   slow    as frames, one frame every 150 ms
//   quiet   publishes 2 frames, then never publishes, reads nothing and never exits (a guest
//           that has gone quiet: review 122's orphan)
//   exit    exits 2 at once without touching the boundary
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../runtime/shared/boundary.h"

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  const char* mode = strrchr(argv[1], '/');
  mode = mode != nullptr ? mode + 1 : argv[1];
  const char* path = nullptr;
  uint32_t frames = 0;
  for (int i = 2; i + 1 < argc; ++i) {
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
  const bool quiet = strcmp(mode, "quiet") == 0, slow = strcmp(mode, "slow") == 0;
  if (quiet) frames = 2;
  for (uint32_t k = 0; k < frames; ++k) {
    if (slow) usleep(150000);  // longer than the 100 ms wait: the app times out between frames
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
