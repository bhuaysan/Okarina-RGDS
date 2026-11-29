// pica-live: the boundary's 64-bit reader on the host (round 078-b; ROADMAP D13, D17). It is
// what the app does on the device, headless: creates the boundary file, starts the guest
// command, and renders every frame the guest publishes through runtime/pica as it arrives.
//
//   pica-live <boundary-file> <out-dir> <wait-ms> [--stop-after <n> | --die-after <n>] -- <cmd...>
//
// <cmd...> is run with the boundary file already made (it must pass --boundary <boundary-file>
// to the guest). For frame k the screens are written as <out-dir>/top-<k>.png and
// <out-dir>/bottom-<k>.png (as pica-replay writes them, replay.h Shot) once a DisplayTransfer
// has loaded them, and the line "frame <k> bytes <size> crc32 <8 hex>" of the slot's record goes
// to <out-dir>/frames.txt. Every wait on either side ends after <wait-ms> (boundary.h wait_ms).
//   --stop-after n  after n frames, once the guest has filled the ring and waits, the reader asks
//                   it to stop and prints "pica-live: stop answered after <us> us"
//   --die-after n   after n frames the reader exits at once (status 0), leaving the guest behind
// Last lines: "pica-live: <k> frames, timeouts guest <g> app <a>, audio timeouts <t> dropped <d>,
// run_state <s> exit_code <c>" (audio: the guest's audio_timeouts/audio_dropped, as the app's END)
// and "pica-live: command exit <code>". Exit 0 when the replay of every frame ended without a
// STOP or FAIL and the protocol held; 1 otherwise ("pica-live: FAIL ..." or the STOP line);
// 2 for a usage error.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../../shared/boundary.h"
#include "egl.h"
#include "png.h"
#include "replay.h"

namespace {

uint64_t now_us() {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return uint64_t(t.tv_sec) * 1000000 + uint64_t(t.tv_nsec) / 1000;
}

int usage() {
  fprintf(stderr, "usage: pica-live <boundary-file> <out-dir> <wait-ms> "
                  "[--stop-after <n> | --die-after <n>] -- <cmd...>\n");
  return 2;
}

// Waits for the command to end; its exit code, or 128 + its signal.
int reap(pid_t child) {
  int status = 0;
  while (waitpid(child, &status, 0) < 0) {
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 6) return usage();
  const char* file = argv[1];
  const char* out = argv[2];
  const uint32_t wait_ms = uint32_t(strtoul(argv[3], nullptr, 10));
  int i = 4;
  long stop_after = -1, die_after = -1;
  if (strcmp(argv[i], "--stop-after") == 0 && i + 1 < argc) stop_after = strtol(argv[i + 1], nullptr, 10), i += 2;
  else if (strcmp(argv[i], "--die-after") == 0 && i + 1 < argc) die_after = strtol(argv[i + 1], nullptr, 10), i += 2;
  if (wait_ms == 0 || i >= argc || strcmp(argv[i], "--") != 0 || i + 1 >= argc) return usage();
  char** cmd = argv + i + 1;
  setvbuf(stdout, nullptr, _IOLBF, 0);
  mkdir(out, 0755);
  char path[4096];
  snprintf(path, sizeof path, "%s/frames.txt", out);
  FILE* frames = fopen(path, "w");
  boundary::Map m;
  const char* why = "";
  if (frames == nullptr || !boundary::create(file, wait_ms, &m, &why)) {
    printf("pica-live: FAIL %s%s\n", frames == nullptr ? "cannot write " : "",
           frames == nullptr ? path : why);
    return 1;
  }
  if (!headless::open(&why)) {
    printf("pica-live: FAIL EGL: %s\n", why);
    return 1;
  }
  Session* session = session_open();
  if (session == nullptr) {
    printf("pica-live: FAIL out of memory\n");
    return 1;
  }
  const pid_t child = fork();
  if (child == 0) {
    execvp(cmd[0], cmd);
    _exit(127);
  }
  boundary::Control& c = *m.control;
  bool ok = true, exited = false;
  int code = -1;
  uint32_t k = 0;
  for (;;) {
    const uint8_t* record;
    uint32_t size;
    bool bad;
    const boundary::Next r = boundary::next(m, k, &record, &size, &bad, &why);
    if (r == boundary::Next::kTimeout) {
      // The guest process may have died without a word (a crash): then nothing more comes.
      int status;
      if (waitpid(child, &status, WNOHANG) == child) {
        exited = true;
        code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        break;
      }
      continue;
    }
    if (r == boundary::Next::kStopped) {
      if (bad) {
        printf("pica-live: FAIL frame %u: %s\n", k, why);
        boundary::request_stop(m);  // the guest must not wait for ever on a ring nobody reads
      }
      ok = ok && !bad;
      break;
    }
    char top[4096], bottom[4096];
    snprintf(top, sizeof top, "%s/top-%u.png", out, k);
    snprintf(bottom, sizeof bottom, "%s/bottom-%u.png", out, k);
    const int rc = session_frame(session, record, size, k, nullptr);
    fprintf(frames, "frame %u bytes %u crc32 %08X\n", k, size, png::crc32(record, size));
    boundary::done(m, k);
    if (rc != 0) {
      printf("%s%s\n", rc == 2 ? "pica-live: FAIL " : "", session_line(session));
      ok = false;
      boundary::request_stop(m);
      break;
    }
    // The screens are written once a DisplayTransfer has loaded both (replay.h, session_shot).
    uint32_t rows;
    const Shot shot = {k, {top, bottom}};
    if (session_screen(session, 0, &rows) != nullptr && session_screen(session, 1, &rows) != nullptr &&
        !session_shot(session, &shot)) {
      printf("pica-live: FAIL %s\n", session_line(session));
      ok = false;
      boundary::request_stop(m);
      break;
    }
    ++k;
    if (die_after >= 0 && k == uint32_t(die_after)) {
      fclose(frames);
      printf("pica-live: dying after %u frames\n", k);
      _exit(0);
    }
    if (stop_after >= 0 && k == uint32_t(stop_after)) {
      // The guest fills the ring and waits on it; then the stop must wake it at once.
      while (boundary::load(c.frame_seq) - k < boundary::kFrameSlots && boundary::load(c.run_state) != boundary::kStopped) {
        struct timespec t = {0, 1000000};
        nanosleep(&t, nullptr);
      }
      struct timespec t = {0, 50000000};
      nanosleep(&t, nullptr);
      const uint64_t t0 = now_us();
      boundary::request_stop(m);
      for (;;) {
        const uint32_t seen = boundary::load(c.guest_signal);
        if (boundary::load(c.run_state) == boundary::kStopped) break;
        if (!boundary::wait(c.guest_signal, seen, c.wait_ms)) boundary::store(c.app_timeouts, c.app_timeouts + 1);
      }
      printf("pica-live: stop answered after %llu us\n", (unsigned long long)(now_us() - t0));
      break;
    }
  }
  fclose(frames);
  if (!exited) code = reap(child);
  // A clean end has read every frame the guest published (review 178); --stop-after stops reading
  // on purpose and leaves the ring's frames unread.
  if (ok && stop_after < 0 && k != boundary::load(c.frame_seq)) {
    printf("pica-live: FAIL frames read %u, published %u\n", k, boundary::load(c.frame_seq));
    ok = false;
  }
  printf("pica-live: %u frames, timeouts guest %u app %u, audio timeouts %u dropped %u, run_state %u "
         "exit_code %d\n",
         k, c.guest_timeouts, c.app_timeouts, boundary::load(c.audio_timeouts),
         boundary::load(c.audio_dropped), c.run_state, c.exit_code);
  printf("pica-live: command exit %d\n", code);
  session_close(session);
  return ok ? 0 : 1;
}
