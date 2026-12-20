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
//   states  item 131: as frames, one every 20 ms, and the guest's half of the savestates
//           (boundary.h, "Savestates") at each frame before it is published: the app's save
//           request writes <dir>.tmp/fake.txt ("fake state <k>"), asks the app for renderer.bin
//           there and puts <dir> in place (answer kStateSaved, "guest: STATE saved at frame <k>
//           to <dir>"), or refuses ("guest: STATE refused at frame <k>: <why>", kStateRefused);
//           a load request of a directory with fake.txt and renderer.bin is answered kStateLoading
//           and the guest ends (exit 7), else refused by a "guest: STATE load refused" line.
//           With --state-load <dir> it starts at fake.txt's frame (attach's first frame).
//   states-path  as states, but --state-part-fd is not taken: the renderer's part goes into the
//           state's directory, as where the app has no shared memory
//   states-behind  as states, but a save is on the disk and answered only 2 s after its copy, frames
//           going on meanwhile; a guest that ends waits for it first
//   states-refuse  as states, but every save is refused as the guest refuses a module in use
//   states-slow  falsify round 186: as states, but a load request is answered only 1.5 s after it
//           is taken, publishing nothing meanwhile (the app's turns go on by their timeouts)
//   stop    item 126: as frames, then, instead of exit 4, the guest's STOP as hle_stop ends it:
//           "guest: STOP forced at frame N (test)" (--stop-at-frame's text), kStopped, exit 3
//   states-load-exit3  falsify round 186: as states, but after answering a load kStateLoading the
//           guest ends with exit 3 (a STOP), not 7: the app must not start a run from the state
// Round 150: with --record-input <file> (the app's recording of an owner's play) it writes the
// line "# fake guest record" into that file, as the guest makes it, and names it in its log.
// Item 126: --stop-at-frame is named in its log ("fake guest: stop-at-frame <n>"), nothing more.
// Item 131: --state-load and --state-saves are named in its log ("fake guest: state-load <dir>",
// "fake guest: state-saves <mode>"), and --record-input with --state-load exits 2 as the guest does.
#include <dirent.h>
#include <limits.h>

#include <initializer_list>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../../runtime/shared/boundary.h"
#include "../../runtime/shared/state_dir.h"

namespace {
void* sleeper(void*) {
  for (;;) pause();
  return nullptr;
}

bool is_file(const char* dir, const char* name) {
  char p[1200];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  return access(p, R_OK) == 0;
}
void remove_state(const char* dir) {
  char p[1200];
  for (const char* n : {"fake.txt", "renderer.bin", "renderer.bin.tmp", "picture.ppm", state_dir::kMarker}) {
    snprintf(p, sizeof p, "%s/%s", dir, n);
    unlink(p);
  }
  rmdir(dir);
}

// The shared memory for the renderer's part (--state-part-fd, boundary.h StatePart; -1: none, or the
// mode "states-path"), and a save that is written behind the game: at g_due (frames go on until
// then), or at the guest's end.
int g_part = -1;
bool g_behind = false;
int g_slow_save = 0;  // seconds: "states-behind" 2
uint32_t g_behind_word = 0, g_behind_frame = 0;
char g_behind_dir[boundary::kStatePathBytes];
timespec g_due;

bool put_part(const char* dir, const char* name, uint32_t at, uint32_t bytes) {
  char p[700];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  char* b = static_cast<char*>(malloc(bytes));
  FILE* f = fopen(p, "w");
  const bool ok = b != nullptr && f != nullptr && pread(g_part, b, bytes, at) == ssize_t(bytes) &&
                  fwrite(b, 1, bytes, f) == bytes;
  free(b);
  return f != nullptr && fclose(f) == 0 && ok;
}

void behind_step(boundary::Map& m, bool now) {
  if (!g_behind) return;
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  const long long left = (long long)(g_due.tv_sec - t.tv_sec) * 1000000 + (g_due.tv_nsec - t.tv_nsec) / 1000;
  if (left > 0 && !now) return;
  if (left > 0) usleep(useconds_t(left));
  g_behind = false;
  char tmp[600], txt[700];
  snprintf(tmp, sizeof tmp, "%s.tmp", g_behind_dir);
  remove_state(tmp);
  snprintf(txt, sizeof txt, "%s/fake.txt", tmp);
  boundary::StatePart h;
  struct stat st;
  FILE* f = mkdir(tmp, 0700) == 0 ? fopen(txt, "w") : nullptr;
  bool ok = f != nullptr && fprintf(f, "fake state %u\n", g_behind_frame) > 0;
  ok = f != nullptr && fclose(f) == 0 && ok;
  ok = ok && pread(g_part, &h, sizeof h, 0) == ssize_t(sizeof h) && fstat(g_part, &st) == 0 &&
       memcmp(h.magic, boundary::kStatePartMagic, 8) == 0 &&
       uint64_t(st.st_size) == sizeof h + uint64_t(h.renderer_bytes) + h.picture_bytes &&
       put_part(tmp, "renderer.bin", sizeof h, h.renderer_bytes) &&
       (h.picture_bytes == 0 || put_part(tmp, "picture.ppm", sizeof h + h.renderer_bytes, h.picture_bytes));
  if (ok) remove_state(g_behind_dir);
  ok = ok && rename(tmp, g_behind_dir) == 0;
  if (ok) fprintf(stderr, "guest: STATE saved at frame %u to %s: fake, behind\n", g_behind_frame, g_behind_dir);
  else fprintf(stderr, "guest: STATE refused at frame %u: the part is not whole (fake)\n", g_behind_frame);
  boundary::answer_state(m, g_behind_word, ok ? boundary::kStateSaved : boundary::kStateRefused);
}

// The app's request at frame k, answered as the guest answers it; the exit code when the guest
// ends here (7 for a load, 5 or 6 when the app stops or is gone during the ask), else 0.
int state_request(boundary::Map& m, uint32_t k, uint32_t* answered, bool refuse, bool slow_load = false,
                  bool load_exit3 = false) {
  if (g_behind) return 0;  // the next request waits for this save's answer
  char dir[boundary::kStatePathBytes];
  const uint32_t w = boundary::load_state_request(*m.control, dir);
  if (w == 0 || (w >> 8) == *answered) return 0;
  *answered = w >> 8;
  if ((w & 0xFF) == boundary::kStateSave) {
    if (refuse) {
      fprintf(stderr, "guest: STATE refused at frame %u: --measure (fake): in use, not stored yet\n", k);
      boundary::answer_state(m, w, boundary::kStateRefused);
      return 0;
    }
    if (g_part >= 0) {
      switch (boundary::ask_renderer(m, k, "")) {
        case boundary::Ask::kWritten:
          break;
        case boundary::Ask::kNotWritten:
          fprintf(stderr, "guest: STATE refused at frame %u: the app did not write the renderer's part\n", k);
          boundary::answer_state(m, w, boundary::kStateRefused);
          return 0;
        case boundary::Ask::kStop:
          boundary::set_state(m, boundary::kStopped, 5);
          return 5;
        case boundary::Ask::kGone:
          return 6;
      }
      g_behind = true, g_behind_word = w, g_behind_frame = k;
      snprintf(g_behind_dir, sizeof g_behind_dir, "%s", dir);
      clock_gettime(CLOCK_MONOTONIC, &g_due);
      g_due.tv_sec += g_slow_save;
      behind_step(m, false);
      return 0;
    }
    char tmp[600], abs[PATH_MAX], txt[700];
    snprintf(tmp, sizeof tmp, "%s.tmp", dir);
    remove_state(tmp);
    snprintf(txt, sizeof txt, "%s/fake.txt", tmp);
    FILE* f = mkdir(tmp, 0700) == 0 ? fopen(txt, "w") : nullptr;
    if (f == nullptr || fprintf(f, "fake state %u\n", k) < 0 || fclose(f) != 0 || realpath(tmp, abs) == nullptr) {
      fprintf(stderr, "guest: STATE refused at frame %u: cannot make %s\n", k, tmp);
      boundary::answer_state(m, w, boundary::kStateRefused);
      return 0;
    }
    switch (boundary::ask_renderer(m, k, abs)) {
      case boundary::Ask::kWritten:
        break;
      case boundary::Ask::kNotWritten:
        remove_state(tmp);
        fprintf(stderr, "guest: STATE refused at frame %u: the app did not write the renderer's part (renderer.bin)\n", k);
        boundary::answer_state(m, w, boundary::kStateRefused);
        return 0;
      case boundary::Ask::kStop:
        boundary::set_state(m, boundary::kStopped, 5);
        return 5;
      case boundary::Ask::kGone:
        return 6;
    }
    remove_state(dir);
    if (!is_file(tmp, "renderer.bin") || rename(tmp, dir) != 0) {
      fprintf(stderr, "guest: STATE refused at frame %u: no renderer.bin, or %s not put in place\n", k, dir);
      boundary::answer_state(m, w, boundary::kStateRefused);
      return 0;
    }
    fprintf(stderr, "guest: STATE saved at frame %u to %s: fake\n", k, dir);
    boundary::answer_state(m, w, boundary::kStateSaved);
    return 0;
  }
  state_dir::recover_old(dir);
  char path[1024];
  snprintf(path, sizeof path, "%s/fake.txt", dir);
  FILE* f = fopen(path, "r");
  unsigned frame = 0;
  const bool valid = f && fscanf(f, "fake state %u", &frame) == 1;
  if (f) fclose(f);
  if (!valid || !is_file(dir, "renderer.bin")) {
    fprintf(stderr, "guest: STATE load refused at frame %u: %s: its guest.bin is missing or not a state of this image and format\n", k, dir);
    boundary::answer_state(m, w, boundary::kStateRefused);
    return 0;
  }
  if (!boundary::ask_begin(m, frame, "", boundary::kStateLoad) ||
      boundary::ask_wait(m) != boundary::Ask::kWritten) {
    fprintf(stderr, "guest: STATE load refused at frame %u: renderer.bin failed validation\n", k);
    boundary::answer_state(m, w, boundary::kStateRefused);
    return 0;
  }
  if (slow_load) usleep(1500000);
  fprintf(stderr, "guest: STATE load of %s at frame %u: the app starts the guest from it\n", dir, k);
  boundary::answer_state(m, w, boundary::kStateLoading);
  if (load_exit3) {
    fprintf(stderr, "guest: STOP fake: ended after taking the load\n");
    boundary::set_state(m, boundary::kStopped, 3);
    return 3;
  }
  boundary::set_state(m, boundary::kStopped, 7);
  fprintf(stderr, "guest: END the app asked for a load of %s after %u frames\n", dir, k);
  return 7;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  const char* mode = strrchr(argv[1], '/');
  mode = mode != nullptr ? mode + 1 : argv[1];
  const char* path = nullptr;
  const char* load = nullptr;
  bool record = false;
  uint32_t frames = 0;
  for (int i = 2; i + 1 < argc; ++i) {
    if (strcmp(argv[i], "--state-load") == 0) load = argv[i + 1];
    if (strcmp(argv[i], "--record-input") == 0) record = true;
  }
  if (load != nullptr && record) {
    fprintf(stderr, "guest: FAIL record-input: a run loaded from a state is not recorded\n");
    return 2;
  }
  for (int i = 2; i + 1 < argc; ++i) {
    if (strcmp(argv[i], "--state-load") == 0) fprintf(stderr, "fake guest: state-load %s\n", argv[i + 1]);
    if (strcmp(argv[i], "--state-saves") == 0) fprintf(stderr, "fake guest: state-saves %s\n", argv[i + 1]);
    if (strcmp(argv[i], "--save-dir") == 0) fprintf(stderr, "fake guest: save-dir %s\n", argv[i + 1]);
    if (strcmp(argv[i], "--record-input") == 0) {
      FILE* f = strcmp(argv[i + 1], "fd:3") == 0 ? fdopen(3, "w") : fopen(argv[i + 1], "w");
      if (f == nullptr || fputs("# fake guest record\n", f) < 0 || fclose(f) != 0) return 2;
      fprintf(stderr, "fake guest: record %s\n", argv[i + 1]);
    }
    if (strcmp(argv[i], "--romfs") == 0) fprintf(stderr, "fake guest: romfs %s\n", argv[i + 1]);
    if (strcmp(argv[i], "--lever") == 0) fprintf(stderr, "fake guest: lever %s\n", argv[i + 1]);
    if (strcmp(argv[i], "--language") == 0) fprintf(stderr, "fake guest: language %s\n", argv[i + 1]);
    if (strcmp(argv[i], "--stop-at-frame") == 0) fprintf(stderr, "fake guest: stop-at-frame %s\n", argv[i + 1]);
    if (strcmp(argv[i], "--boundary") == 0) path = argv[i + 1];
    if (strcmp(argv[i], "--state-part-fd") == 0 && strcmp(mode, "states-path") != 0) g_part = atoi(argv[i + 1]);
    if (strcmp(argv[i], "--frames") == 0) frames = uint32_t(strtoul(argv[i + 1], nullptr, 10));
  }
  for (int i = 2; i < argc; ++i)
    if (strcmp(argv[i], "--frames") == 0) fprintf(stderr, "fake guest: --frames given\n");
  fprintf(stderr, "fake guest: %s, %u frames\n", mode, frames);
  fprintf(stderr, "guest: title US language 1\n");  // as runtime/guest/main.cpp prints it; app.cpp title_step
  if (strcmp(mode, "exit") == 0) return 2;
  uint32_t first = 0;
  if (load != nullptr) {
    char txt[1200];
    snprintf(txt, sizeof txt, "%s/fake.txt", load);
    FILE* f = fopen(txt, "r");
    unsigned n = 0;
    const bool ok = f != nullptr && fscanf(f, "fake state %u", &n) == 1;
    if (f != nullptr) fclose(f);
    if (!ok) {
      fprintf(stderr, "guest: FAIL state-load: cannot open <dir>/guest.bin\n");
      return 2;
    }
    first = n;
    fprintf(stderr, "guest: STATE loaded from %s: frame %u, fake\n", load, first);
  }
  boundary::Map m;
  const char* why = "";
  if (path == nullptr || !boundary::attach(path, &m, &why, first)) {
    fprintf(stderr, "fake guest: FAIL boundary: %s\n", why);
    return 2;
  }
  boundary::set_state(m, boundary::kRunning, 0);
  const bool stubborn = strcmp(mode, "stubborn") == 0;
  const bool quiet = strcmp(mode, "quiet") == 0 || stubborn, slow = strcmp(mode, "slow") == 0;
  const bool paced = strcmp(mode, "paced") == 0;
  const bool threads = strcmp(mode, "sound-threads") == 0;
  const bool sound = strcmp(mode, "sound") == 0 || threads;
  const bool refuse = strcmp(mode, "states-refuse") == 0;
  const bool slow_load = strcmp(mode, "states-slow") == 0;
  const bool load_exit3 = strcmp(mode, "states-load-exit3") == 0;
  if (strcmp(mode, "states-behind") == 0) g_slow_save = 2;
  const bool states = strcmp(mode, "states") == 0 || strcmp(mode, "states-path") == 0 ||
                      g_slow_save != 0 || refuse || slow_load || load_exit3;
  uint32_t answered = 0;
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
  for (uint32_t k = first; k < frames; ++k) {
    if (states) {
      usleep(20000);
      behind_step(m, false);
      if (const int code = state_request(m, k, &answered, refuse, slow_load, load_exit3); code != 0) return code;
    }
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
        behind_step(m, true);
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
  behind_step(m, true);
  if (strcmp(mode, "stop") == 0) {
    fprintf(stderr, "guest: STOP forced at frame %u (test)\n", frames);
    boundary::set_state(m, boundary::kStopped, 3);
    return 3;
  }
  boundary::set_state(m, boundary::kStopped, 4);
  return 4;
}
