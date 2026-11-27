// Host test of the app's run (app/jni/app.cpp, round 105): the very files the app runs (app.cpp,
// audio.cpp, input.cpp), compiled against the stand-ins of tests/app/fake/ and
// tests/app/fake_*.cpp (tests/app/fake.h), started through the app's own JNI entry point. The
// guest it starts is tests/app/fake_guest.cpp, a host program that does what the image's name
// says. One case per process: t_app <case> <scratch dir> <fake guest>. Prints "PASS <case>" last,
// or "FAIL <case>: ..." and exits 1.
//   normal  a 5-frame run with sound: END ok, every frame read, the guest reaped, no stream
//   exit    a guest that exits at once: the run ends by name, the guest reaped, no stream
// Every exit after the sink exists stops it (review 196): each of these ends with an END line
// naming a start-up failure, no stream open and no guest left:
//   session-fails   session_open() returns nullptr (after audio::start)
//   session-fault   --es fault session, the same on the device
//   spawn-fails     posix_spawn fails (no guest program in the library directory)
//   spawn-fault     --es fault spawn, the same on the device
//   boundary-fails  boundary::create fails (the file's name is a directory; after audio::open)
//   quiet   a guest that publishes 2 frames and then nothing, ignoring every request (reviews
//           122, 178: an orphan until --frames): the run ends by name about quiet_ms (300) after
//           the last frame, the guest is killed after the grace and reaped, no stream is left
//   slow    20 frames 150 ms apart (3 s) with quiet_ms 400: the quiet time counts from the last
//           frame, not from the start, so the run ends ok
// The activity's end and a second start (round 105; Main.java's onDestroy and onNewIntent):
//   restart       a run, stop(), a second run in the same process, stop(): each ends ok, and
//                 after each stop() no window, EGL surface or context, session, stream or guest
//                 is left; the sink reopens after an error in both runs, its counts per run
//   activity-end  stop() while a run goes on: the run ends by name ("ended: the activity
//                 ended"), the guest is asked and ends, nothing is left, within 2 s
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

#include <jni.h>

#include "fake.h"

extern "C" void Java_dev_oot3dnative_app_Main_start(
    JNIEnv* env, jclass, jobject top, jobject bottom, jint top_display, jint bottom_display,
    jstring files, jstring libs, jint frames, jint interval, jint warmup_s, jint measure_s,
    jint wait_ms, jint depthcheck, jint profile, jint audio, jint audio_hw, jstring image,
    jstring romfs, jstring save, jstring input, jstring fault, jint quiet_ms);
extern "C" void Java_dev_oot3dnative_app_Main_stop(JNIEnv*, jclass);
extern "C" jboolean Java_dev_oot3dnative_app_Main_running(JNIEnv*, jclass);

namespace {

int failures = 0;
const char* g_case = "";
char g_files[1200], g_libs[1200];

void check(bool ok, const char* what) {
  if (ok) return;
  printf("FAIL %s: %s\n", g_case, what);
  ++failures;
}

jstring js(const char* s) { return reinterpret_cast<jstring>(const_cast<char*>(s)); }

struct Args {
  const char* image = "frames";
  int frames = 5;
  int audio = 1;
  const char* fault = "";
  int quiet = 5000;
};

void start(const Args& a) {
  static JNIEnv env;
  static int surface[2];
  Java_dev_oot3dnative_app_Main_start(&env, nullptr, reinterpret_cast<jobject>(&surface[0]),
                                      reinterpret_cast<jobject>(&surface[1]), 2, 0, js(g_files),
                                      js(g_libs), a.frames, 1, 0, 0, 100, 0, 0, a.audio, 8,
                                      js(a.image), js(""), js("save"), js(""),
                                      js(a.fault), a.quiet);
}

// The guest's pid from the app's "guest started" line; -1 when it has none.
int guest_pid(int from) {
  const char* l = fake::log_wait("guest started:", 0, from);
  const char* p = l != nullptr ? strstr(l, " pid ") : nullptr;
  return p != nullptr ? atoi(p + 5) : -1;
}

void stop() { Java_dev_oot3dnative_app_Main_stop(nullptr, nullptr); }
bool running() { return Java_dev_oot3dnative_app_Main_running(nullptr, nullptr) != 0; }

// Nothing a run makes is left after stop().
void check_released(const char* when) {
  char what[200];
  snprintf(what, sizeof what, "%s: windows %d, EGL surfaces %d, contexts %d, sessions %d, streams %d",
           when, fake::windows_live(), fake::egl_surfaces_live(), fake::egl_contexts_live(),
           fake::sessions_live(), fake::streams_open());
  check(fake::windows_live() == 0 && fake::egl_surfaces_live() == 0 &&
            fake::egl_contexts_live() == 0 && fake::sessions_live() == 0 &&
            fake::streams_open() == 0,
        what);
}

// No child of this process is left (the app's render thread runs in it, so its guest is ours).
bool reaped(int pid) {
  int status;
  return pid > 0 && waitpid(pid, &status, WNOHANG) == -1 && errno == ECHILD;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 4) {
    printf("usage: t_app <case> <scratch dir> <fake guest>\n");
    return 2;
  }
  g_case = argv[1];
  char dir[1024], link[1300];
  snprintf(dir, sizeof dir, "%s/%s", argv[2], g_case);
  snprintf(g_files, sizeof g_files, "%s/files", dir);
  snprintf(g_libs, sizeof g_libs, "%s/libs", dir);
  mkdir(dir, 0700);
  mkdir(g_files, 0700);
  mkdir(g_libs, 0700);
  snprintf(link, sizeof link, "%s/libguest.so", g_libs);
  unlink(link);
  char guest[4096];
  if (realpath(argv[3], guest) == nullptr ||
      (strcmp(g_case, "spawn-fails") != 0 && symlink(guest, link) != 0)) {
    printf("FAIL %s: cannot link the fake guest\n", g_case);
    return 1;
  }

  if (strcmp(g_case, "normal") == 0) {
    start(Args());
    const char* end = fake::log_wait("END ", 5000);
    check(end != nullptr && strncmp(end, "END ok: frames read 5, published 5,", 35) == 0,
          "the run did not end ok with 5 frames read");
    check(end != nullptr && strstr(end, "guest exit 4;") != nullptr, "the guest did not exit 4");
    check(fake::frames_replayed() == 5, "not 5 frames replayed");
    check(reaped(guest_pid(0)), "the guest was not reaped");
    check(fake::streams_open() == 0, "a stream is left open");
  } else if (strcmp(g_case, "exit") == 0) {
    Args a;
    a.image = "exit";
    start(a);
    check(fake::log_wait("FAIL the guest ended without a word, exit 2", 5000) != nullptr,
          "no line names the guest's end");
    const char* end = fake::log_wait("END ", 5000);
    check(end != nullptr && strncmp(end, "END FAIL", 8) == 0, "the run did not end FAIL");
    check(reaped(guest_pid(0)), "the guest was not reaped");
    check(fake::streams_open() == 0, "a stream is left open");
  } else if (strcmp(g_case, "restart") == 0) {
    int at = -1;
    for (int run = 0; run < 2; ++run) {
      Args a;
      a.image = "slow";  // 20 frames, 3 s: time for an error of the stream during the run
      a.frames = 20;
      const int from = fake::log_count();
      start(a);
      check(fake::log_wait("first frame shown", 5000, from) != nullptr, "no first frame");
      check(running(), "running() is false during the run");
      check(fake::fire_error(fake::stream_last()), "the error callback was refused");
      check(fake::log_wait("AUDIO reopened after an error", 2000, at + 1, &at) != nullptr,
            "the stream was not reopened after its error");
      const char* end = fake::log_wait("END ", 10000, from);
      check(end != nullptr && strncmp(end, "END ok: frames read 20, published 20,", 37) == 0,
            run == 0 ? "the first run did not end ok" : "the second run did not end ok");
      check(end != nullptr && strstr(end, "reopened 1;") != nullptr,
            "the END line's reopen count is not this run's 1");
      for (int i = 0; i < 100 && running(); ++i) usleep(10000);
      check(!running(), "running() is still true after the END line");
      check(reaped(guest_pid(from)), "the guest was not reaped");
      stop();
      check_released(run == 0 ? "after the first stop()" : "after the second stop()");
    }
    check(fake::log_lines("guest started:") == 2, "not two guests started");
  } else if (strcmp(g_case, "activity-end") == 0) {
    Args a;
    a.image = "slow";
    a.frames = 1000;
    start(a);
    check(fake::log_wait("first frame shown", 5000) != nullptr, "no first frame");
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    stop();
    clock_gettime(CLOCK_MONOTONIC, &t1);
    const double s = double(t1.tv_sec - t0.tv_sec) + double(t1.tv_nsec - t0.tv_nsec) / 1e9;
    const char* end = fake::log_wait("END ", 0);
    check(end != nullptr && strncmp(end, "END FAIL", 8) == 0 &&
              strstr(end, "ended: the activity ended") != nullptr,
          "the run did not end by name when the activity ended");
    check(end != nullptr && strstr(end, "guest exit 5;") != nullptr,
          "the guest did not end on the app's stop request (exit 5)");
    check(s < 2.0, "stop() took 2 s or more");
    check(reaped(guest_pid(0)), "the guest was not reaped");
    check_released("after stop()");
  } else if (strcmp(g_case, "slow") == 0) {
    Args a;
    a.image = "slow";
    a.frames = 20;
    a.quiet = 400;
    start(a);
    const char* end = fake::log_wait("END ", 10000);
    check(end != nullptr && strncmp(end, "END ok: frames read 20, published 20,", 37) == 0,
          "the run did not end ok with 20 frames read");
    const char* l = end != nullptr ? strstr(end, "the longest after it ") : nullptr;
    check(l != nullptr && atoi(l + 21) >= 140 && atoi(l + 21) < 400,
          "the longest wait is not one frame's 150 ms");
    check(reaped(guest_pid(0)), "the guest was not reaped");
  } else if (strcmp(g_case, "quiet") == 0) {
    Args a;
    a.image = "quiet";
    a.quiet = 300;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    start(a);
    check(fake::log_wait("FAIL the guest has published no frame for ", 5000) != nullptr,
          "no line names the quiet guest");
    const char* end = fake::log_wait("END ", 5000);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    const double s = double(t1.tv_sec - t0.tv_sec) + double(t1.tv_nsec - t0.tv_nsec) / 1e9;
    check(end != nullptr && strncmp(end, "END FAIL: frames read 2, published 2,", 37) == 0,
          "the run did not end FAIL after the guest's 2 frames");
    check(end != nullptr && strstr(end, "guest exit 137;") != nullptr, "the guest was not killed");
    check(end != nullptr && strstr(end, "ended: the guest went quiet") != nullptr,
          "the END line does not say the guest went quiet");
    check(s < 3.0, "the run took 3 s or more to end");
    check(fake::log_lines("FAIL the guest did not end within 1000 ms of the stop: killed") == 1,
          "no line names the kill");
    check(reaped(guest_pid(0)), "the guest was not reaped");
    check(fake::streams_open() == 0, "a stream is left open");
  } else if (strncmp(g_case, "session-", 8) == 0 || strncmp(g_case, "spawn-", 6) == 0 ||
             strcmp(g_case, "boundary-fails") == 0) {
    Args a;
    if (strcmp(g_case, "session-fails") == 0) fake::session_fails(true);
    if (strcmp(g_case, "session-fault") == 0) a.fault = "session";
    if (strcmp(g_case, "spawn-fault") == 0) a.fault = "spawn";
    char bdir[1300];
    snprintf(bdir, sizeof bdir, "%s/boundary.bin", g_files);
    if (strcmp(g_case, "boundary-fails") == 0) mkdir(bdir, 0700);
    start(a);
    const char* end = fake::log_wait("END ", 5000);
    check(end != nullptr && strncmp(end, "END FAIL", 8) == 0 && strstr(end, "start-up: ") != nullptr,
          "the run did not end with a named start-up failure");
    const bool spawned = strncmp(g_case, "spawn-", 6) == 0;
    check(fake::log_lines("guest started:") == (spawned ? 1 : 0),
          "a guest was started where none should be, or none was tried");
    check(guest_pid(0) == -1 || reaped(guest_pid(0)), "a guest is left");
    check(fake::streams_opened() == 1, "no stream was opened");
    check(fake::streams_open() == 0, "a stream is left open");
  } else {
    printf("FAIL %s: no such case\n", g_case);
    return 2;
  }
  check(fake::calls_after_close() == 0, "a callback was asked of a closed stream");
  // A failed case must not leave its guest behind on the host: one still running (our child,
  // not yet waited for, so its pid cannot be another process's) is killed.
  for (int i = 0, at = 0; fake::log_wait("guest started:", 0, at, &i) != nullptr; at = i + 1) {
    const int pid = guest_pid(i);
    int status;
    if (pid > 0 && waitpid(pid, &status, WNOHANG) == 0) {
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      check(false, "a guest was still running at the end");
    }
  }
  if (failures != 0) return 1;
  printf("PASS %s\n", g_case);
  return 0;
}
