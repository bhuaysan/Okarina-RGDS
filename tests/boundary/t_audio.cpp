// The boundary's audio ring (runtime/shared/boundary.h, "Audio"), with the guest's writer and a fake
// consumer (the app's side) in two host processes:
//   t_audio <dir>
//     layout     the ring's words on the control page, the ring after the frame slots, attach()
//                refusing a high-water mark of 0 or past the ring and a consumer word of 2;
//     wrap       the guest writes 20,000 frames (the ring wraps 625 times) while the consumer
//                reads 1-6 at a time with pauses; every frame arrives once, in order, whole
//                (each made from its own number: a torn or stale frame fails), never more than
//                the high-water mark unread, no wait timed out, none dropped;
//                (also at high-water 32, the whole ring: a frame being read is never overwritten);
//                a broken ring ends the case at once (first torn frame, 10 s at most), not at a kill;
//     high-water the consumer reads nothing: the guest stops at 8 written and waits (alive, no
//                timeout); one read lets it write the 9th at once; the same at 32 and 33;
//     reserve    the Plus's audio reserve distinguishes low sound, enough sound and no playback;
//     resume     raising the mark wakes a waiting writer without a read or a timeout;
//     stop       the app's stop request wakes the guest waiting at the high-water mark, at once;
//     stall      the consumer stops reading for 500 ms (wait_ms 100): one wait times out, the
//                guest then drops frames at once (counted) instead of waiting each one, and
//                writes again once the consumer reads; the frames seen and the dropped ones add
//                up, with one gap exactly as long as the drop count;
//     gone       the consumer process dies: the guest's wait times out and it sees the app gone;
//     bad        an audio_read ahead of audio_written is refused by both sides.
//   t_audio live|live-noconsumer <file> <out.raw> -- <command...>
//     the app's side for a guest program: creates the boundary file with a consumer, reads the
//     audio ring on a thread of its own into <out.raw> and every frame on this one, runs the
//     command (the guest with --boundary <file>) until it ends, drains the ring, prints
//     "t_audio: <f> frames, <a> audio frames, timeouts guest <g> audio <t>, dropped <d>" and
//     "t_audio: audio_written <w>" and "t_audio: command exit <n>"; exits 0 when it could do that,
//     1 otherwise. live-noconsumer creates the file without a consumer (audio_consumer 0): the
//     guest must then write nothing to the ring (audio_written 0).
#include "boundary.h"

#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

namespace {

using namespace boundary;

char g_path[4096];
int g_fail = 0;

#define CHECK(c)                                                       \
  do {                                                                 \
    if (!(c)) {                                                        \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);               \
      g_fail = 1;                                                      \
    }                                                                  \
  } while (0)

constexpr uint32_t kSamples = 2 * kAudioFrameSamples;   // s16 per frame

uint64_t now_us() {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return uint64_t(t.tv_sec) * 1000000 + uint64_t(t.tv_nsec) / 1000;
}
void sleep_us(uint32_t us) {
  struct timespec t = {time_t(us / 1000000), long(us % 1000000) * 1000};
  nanosleep(&t, nullptr);
}

// Frame k: its number in the first two samples, then samples only k makes.
void make(uint32_t k, int16_t* f) {
  f[0] = int16_t(k & 0xFFFF);
  f[1] = int16_t(k >> 16);
  uint32_t x = k * 0x9E3779B9u + 1;
  for (uint32_t j = 2; j < kSamples; ++j) {
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    f[j] = int16_t(x);
  }
}
// The frame's number, or UINT32_MAX when its samples are not one frame's.
uint32_t number(const int16_t* f) {
  const uint32_t k = uint16_t(f[0]) | uint32_t(uint16_t(f[1])) << 16;
  int16_t want[kSamples];
  make(k, want);
  return memcmp(want, f, sizeof want) == 0 ? k : UINT32_MAX;
}

bool make_file(uint32_t wait_ms, Map* m, bool consumer = true) {
  const char* why = "";
  if (!create(g_path, wait_ms, m, &why, consumer)) {
    printf("FAIL create: %s\n", why);
    return false;
  }
  return true;
}
void unmap(Map& m) {
  munmap(m.base, kFileBytes);
  close(m.fd);
}

// The guest's side in a child: writes frames from..from+count-1, sleeping `pause_us` after each;
// exits with the number of the first result that was not kWritten (kDropped counted, not an
// end), 0 when every frame was written or dropped.
[[noreturn]] void guest(uint32_t count, uint32_t pause_us) {
  Map g;
  const char* why;
  if (!attach(g_path, &g, &why)) _exit(10);
  AudioWriter w;
  int16_t f[kSamples];
  for (uint32_t k = 0; k < count; ++k) {
    make(k, f);
    const Audio a = write_audio(g, w, f);
    if (a != Audio::kWritten && a != Audio::kDropped) _exit(20 + int(a));
    if (pause_us != 0) sleep_us(pause_us);
  }
  _exit(0);
}
int child_exit(pid_t p) {
  int status = 0;
  while (waitpid(p, &status, 0) < 0) {
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

void layout() {
  CHECK(offsetof(Control, audio_written) == 0x200 && offsetof(Control, audio_read) == 0x240);
  CHECK(offsetof(Control, audio_signal) == 0x280 && offsetof(Control, audio_ring_frames) == 0x2c0);
  CHECK(offsetof(Control, audio_high_water) == 0x2cc && offsetof(Control, audio_consumer) == 0x2d0);
  CHECK(offsetof(Control, audio_timeouts) == 0x300 && offsetof(Control, audio_dropped) == 0x304);
  CHECK(kLayoutVersion == 13 && kAudioRingOffset == 0x1000 + 3 * kFrameSlotBytes);
  CHECK(kFileBytes == kAudioRingOffset + 32 * 640 && kAudioHighWater == 8);
  Map m;
  if (!make_file(2000, &m)) return;
  CHECK(m.control->audio_consumer == 1 && m.control->audio_high_water == 8 &&
        m.control->audio_ring_frames == 32 && m.control->audio_frame_samples == 160 &&
        m.control->audio_rate == 32728);
  CHECK(reinterpret_cast<uint8_t*>(audio_entry(m, 33)) == m.base + 0x1801000 + 640);
  Map g;
  const char* why;
  CHECK(attach(g_path, &g, &why));
  unmap(g);
  const uint32_t refused[] = {0u, 33u};
  for (const uint32_t v : refused) {
    m.control->audio_high_water = v;
    CHECK(!attach(g_path, &g, &why));
    if (g.base != nullptr) unmap(g), g = Map();
  }
  m.control->audio_high_water = 8;
  m.control->audio_consumer = 2;
  CHECK(!attach(g_path, &g, &why));
  if (g.base != nullptr) unmap(g);
  unmap(m);
  Map n;   // without a consumer the word is 0
  if (!make_file(2000, &n, false)) return;
  CHECK(n.control->audio_consumer == 0);
  unmap(n);
}

void wrap(uint32_t hw, uint32_t kFrames) {
  Map m;
  if (!make_file(2000, &m)) return;
  m.control->audio_high_water = hw;
  const pid_t p = fork();
  if (p == 0) guest(kFrames, 0);
  Control& c = *m.control;
  int16_t buf[6 * kSamples];
  uint32_t want = 0, torn = 0, over = 0, reads = 0;
  uint32_t x = 12345;
  const uint64_t t0 = now_us();
  // Ends at the first broken frame or index, or after 10 s (a healthy run takes well under 1 s).
  while (want < kFrames && torn == 0 && over == 0 && now_us() - t0 < 10000000) {
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    if (load(c.audio_written) - load(c.audio_read) > c.audio_high_water) ++over;
    bool bad;
    const uint32_t n = read_audio(m, buf, 1 + x % 6, &bad);
    CHECK(!bad);
    ++reads;
    for (uint32_t i = 0; i < n; ++i) {
      const uint32_t k = number(buf + i * kSamples);
      if (k != want) ++torn;
      want = k == UINT32_MAX ? want + 1 : k + 1;
    }
    if (x % 8 == 0) sleep_us(x % 200);   // pauses: the guest meets the high-water mark often
  }
  if (want < kFrames) request_stop(m);   // the guest ends at once instead of waiting at the mark
  const int code = child_exit(p);
  printf("wrap (high-water %u): %u frames read in %u reads, %u not the next frame or not whole, %u reads saw more "
         "than the high-water mark unread, timeouts %u, dropped %u\n",
         hw, want, reads, torn, over, c.audio_timeouts, c.audio_dropped);
  CHECK(code == 0 && want == kFrames && torn == 0 && over == 0);
  CHECK(c.audio_written == kFrames && c.audio_read == kFrames);
  CHECK(c.audio_timeouts == 0 && c.audio_dropped == 0);
  unmap(m);
}

void high_water(uint32_t hw) {
  Map m;
  if (!make_file(2000, &m)) return;
  m.control->audio_high_water = hw;
  const pid_t p = fork();
  if (p == 0) guest(hw + 1, 0);
  Control& c = *m.control;
  sleep_us(300000);
  int status;
  const bool alive = waitpid(p, &status, WNOHANG) == 0;
  const uint32_t written = load(c.audio_written);
  int16_t buf[kSamples];
  bool bad;
  const uint64_t t0 = now_us();
  const uint32_t n = read_audio(m, buf, 1, &bad);
  while (load(c.audio_written) < hw + 1 && now_us() - t0 < 5000000) {
  }
  const uint64_t woke = now_us() - t0;
  const int code = child_exit(p);
  printf("high-water %u: %u written while nothing was read (guest waiting: %d); after one read "
         "the next in %llu us; timeouts %u\n",
         hw, written, int(alive), (unsigned long long)woke, c.audio_timeouts);
  CHECK(alive && written == hw && n == 1 && number(buf) == 0);
  CHECK(code == 0 && load(c.audio_written) == hw + 1 && woke < 500000 && c.audio_timeouts == 0);
  unmap(m);
}

// Requeue one waiter onto the same shared futex, waking none. The return count tells us
// the guest is actually asleep, even if it was descheduled just after publishing frame 16.
bool audio_waiting(Control& c) {
  const uint64_t start = now_us();
  do {
    const long n = syscall(SYS_futex, &c.audio_signal, FUTEX_REQUEUE, 0, 1, &c.audio_signal, 0);
    if (n != 0) return n == 1;
    sched_yield();
  } while (now_us() - start < 2000000);
  return false;
}

void resume() {
  Map m;
  if (!make_file(1000, &m)) return;
  Control& c = *m.control;
  c.audio_high_water = 16;
  const pid_t p = fork();
  if (p == 0) guest(33, 0);
  CHECK(audio_waiting(c) && load(c.audio_written) == 16);
  const uint32_t seen = load(c.audio_signal);
  set_audio_high_water(c, 16);
  set_audio_high_water(c, 8);
  CHECK(load(c.audio_signal) == seen && load(c.audio_high_water) == 8);
  CHECK(audio_waiting(c) && load(c.audio_written) == 16);
  set_audio_high_water(c, kAudioRingFrames);
  CHECK(load(c.audio_signal) == seen + 1);
  CHECK(audio_waiting(c) && load(c.audio_written) == kAudioRingFrames);
  request_stop(m);
  CHECK(child_exit(p) == 20 + int(Audio::kStop));
  CHECK(c.audio_read == 0 && c.audio_written == kAudioRingFrames);
  CHECK(c.audio_timeouts == 0 && c.audio_dropped == 0);
  unmap(m);
}

void stop() {
  Map m;
  if (!make_file(2000, &m)) return;
  const pid_t p = fork();
  if (p == 0) guest(100, 0);
  Control& c = *m.control;
  sleep_us(200000);
  const uint32_t written = load(c.audio_written);
  const uint64_t t0 = now_us();
  request_stop(m);
  const int code = child_exit(p);
  const uint64_t took = now_us() - t0;
  printf("stop: the guest waiting at %u frames ended %llu us after the request, exit %d, "
         "timeouts %u\n", written, (unsigned long long)took, code, c.audio_timeouts);
  CHECK(written == 8 && code == 20 + int(Audio::kStop) && took < 1000000 && c.audio_timeouts == 0);
  unmap(m);
}

void stall() {
  constexpr uint32_t kFrames = 400;
  Map m;
  if (!make_file(100, &m)) return;
  const pid_t p = fork();
  if (p == 0) guest(kFrames, 2000);   // about 2 ms a frame: a guest whose clock goes on
  Control& c = *m.control;
  int16_t buf[kSamples * 4];
  uint32_t seen = 0, gaps = 0, gap = 0, torn = 0, last = UINT32_MAX;
  bool stalled = false;
  const uint64_t t0 = now_us();
  int status = 0;
  bool ended = false;
  for (;;) {
    if (!stalled && seen >= 50) {
      stalled = true;
      sleep_us(500000);   // the consumer stops reading
    }
    if (!ended) ended = waitpid(p, &status, WNOHANG) == p;
    bool bad;
    const uint32_t n = read_audio(m, buf, 4, &bad);
    CHECK(!bad);
    for (uint32_t i = 0; i < n; ++i) {
      const uint32_t k = number(buf + i * kSamples);
      if (k == UINT32_MAX || (last != UINT32_MAX && k <= last)) {
        ++torn;
        continue;
      }
      if (k != last + 1) ++gaps, gap += k - last - 1;
      last = k, ++seen;
    }
    if (ended && n == 0) break;
    if (n == 0) sleep_us(500);
    if (now_us() - t0 > 30000000) break;
  }
  const uint64_t took = now_us() - t0;
  const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  printf("stall: %u frames seen, %u dropped, %u gap(s) of %u frames, %u torn, timeouts %u, the "
         "guest's %u frames took %llu ms\n", seen, c.audio_dropped, gaps, gap, torn,
         c.audio_timeouts, kFrames, (unsigned long long)(took / 1000));
  CHECK(ended && code == 0 && torn == 0);
  CHECK(c.audio_timeouts == 1 && c.audio_dropped > 0 && seen + c.audio_dropped == kFrames);
  CHECK(gaps == 1 && gap == c.audio_dropped && last == kFrames - 1);
  unmap(m);
}

// gone: the app (a child here) creates the file, reads three frames and dies without a word.
void gone() {
  int ready[2];
  if (pipe(ready) != 0) return;
  const pid_t app = fork();
  if (app == 0) {
    Map m;
    if (!make_file(200, &m)) _exit(1);
    if (write(ready[1], "r", 1) != 1) _exit(1);
    int16_t buf[kSamples];
    bool bad;
    uint32_t got = 0;
    const uint64_t t0 = now_us();
    while (got < 3 && now_us() - t0 < 5000000) got += read_audio(m, buf, 1, &bad);
    _exit(got == 3 ? 0 : 1);   // dies holding its lock: the kernel releases it
  }
  char r;
  CHECK(read(ready[0], &r, 1) == 1);
  Map g;
  const char* why;
  if (!attach(g_path, &g, &why)) {
    CHECK(false);
    return;
  }
  AudioWriter w;
  int16_t f[kSamples];
  Audio a = Audio::kWritten;
  uint32_t k = 0;
  const uint64_t t0 = now_us();
  for (; k < 1000 && a == Audio::kWritten; ++k) {
    make(k, f);
    a = write_audio(g, w, f);
  }
  const uint64_t took = now_us() - t0;
  const int code = child_exit(app);
  printf("gone: the guest saw the app gone at frame %u after %llu us, %u timeouts\n", k - 1,
         (unsigned long long)took, g.control->audio_timeouts);
  CHECK(code == 0 && a == Audio::kGone && k - 1 == 11 && g.control->audio_timeouts == 1);
  CHECK(took < 2000000);
  unmap(g);
}

void bad() {
  Map m;
  if (!make_file(2000, &m)) return;
  Control& c = *m.control;
  store(c.audio_read, 1);   // ahead of audio_written (0)
  AudioWriter w;
  int16_t f[kSamples] = {};
  CHECK(write_audio(m, w, f) == Audio::kBad && c.audio_written == 0);
  bool b;
  CHECK(read_audio(m, f, 1, &b) == 0 && b);
  unmap(m);
}

#ifdef BOSS_GAME
void frame_pacing(bool notify, bool before_step = false) {
  Map m;
  if (!make_file(2000, &m)) return;
  Control& c = *m.control;
  c.audio_high_water = 22;
  c.audio_written = 15;
  const pid_t p = fork();
  CHECK(p >= 0);
  if (p == 0) {
    pace_reserve = 14;
    for (uint32_t k = 0; k < 4; ++k) {
      // Reusing slot zero is legal only once the parent calls done.
      uint32_t data[4] = {0, k, 16, 0};
      uint8_t* payload = slot(m, k) + kSlotHeaderBytes;
      if (k < 3) memcpy(payload, data, sizeof data);
      if (publish(m, k, k < 3 ? static_cast<void*>(payload) : data, sizeof data) != Publish::kOk)
        _exit(1);
    }
    _exit(0);
  }
  if (p > 0) {
    auto wait_for = [&](uint32_t n) {
      for (int i = 0; i < 500 && load(c.frame_seq) < n; ++i) sleep_us(1000);
    };
    wait_for(2);
    sleep_us(20000);
    CHECK(load(c.frame_seq) == 2);
    notify_below = notify ? 14 : 0;
    notify_before_step = before_step;
    int16_t block[kSamples];
    bool bad;
    const auto before = load(c.app_signal);
    CHECK(read_audio(m, block, 1, &bad) == 1 && !bad);
    CHECK(load(c.app_signal) == before);  // still at the pacing threshold
    CHECK(read_audio(m, block, 1, &bad) == 1 && !bad);
    CHECK(load(c.app_signal) == before + unsigned(notify));
    if (notify) {
      wait_for(3);
      CHECK(load(c.frame_seq) == 3 && load(c.frame_done) == 0);
      // A low reserve must never allow overwriting a full ring.
      CHECK(read_audio(m, block, 1, &bad) == 1 && !bad);
      CHECK(load(c.app_signal) == before + (before_step ? 1u : 2u));
      sleep_us(10000);
      CHECK(load(c.frame_seq) == 3);
    }
    notify_below = 0;
    notify_before_step = false;
    done(m, 0);
    wait_for(4);
    CHECK(load(c.frame_seq) == 4);  // all three slots after the reserve fell
    request_stop(m);
    CHECK(child_exit(p) == 0);
    for (uint32_t i = 1; i <= 3; ++i) {
      uint32_t got;
      memcpy(&got, slot(m, i) + kSlotHeaderBytes + 4, sizeof got);
      CHECK(got == i);
    }
  }
  unmap(m);
}
#endif

void reserve() {
  Control c{};
  c.audio_high_water = 16;
  c.audio_consumer = 1;
  c.audio_written = 10;
  CHECK(interp_audio(c) == InterpAudio::kInactive);  // still filling, no read yet
  c.audio_read = 100;
  c.audio_written = 116;
  CHECK(interp_audio(c) == InterpAudio::kReady);
  c.audio_written = 111;
  CHECK(interp_audio(c) == InterpAudio::kReady);
  CHECK(interp_audio(c, 16) == InterpAudio::kLow);
  c.audio_read = 101;
  CHECK(interp_audio(c) == InterpAudio::kLow);
  c.audio_read = c.audio_written;
  CHECK(interp_audio(c) == InterpAudio::kLow);
  c.audio_consumer = 0;
  CHECK(interp_audio(c) == InterpAudio::kInactive);
  c.audio_consumer = 1;
#ifdef BOSS_GAME
  for (uint32_t target = 18; target <= 26; target += 2) {
    set_audio_high_water(c, target);
    c.audio_written = c.audio_read + 16;
    CHECK(interp_audio(c, 16) == InterpAudio::kReady);
    --c.audio_written;
    CHECK(interp_audio(c, 16) == InterpAudio::kLow);
    c.audio_written = c.audio_read + target;
    CHECK(interp_audio(c) == InterpAudio::kReady);
    c.audio_written = c.audio_read + 11;
    CHECK(interp_audio(c) == InterpAudio::kReady);
    --c.audio_written;
    CHECK(interp_audio(c) == InterpAudio::kLow);
  }
  c.audio_written = c.audio_read;
#endif
  c.audio_high_water = 8;  // Android
  CHECK(interp_audio(c) == InterpAudio::kInactive);
  set_audio_high_water(c, kAudioRingFrames);  // temporary refill on resume
  c.audio_written += 16;
  CHECK(interp_audio(c) == InterpAudio::kInactive);
  CHECK(interp_audio(c, 16) == InterpAudio::kInactive);
  ++c.audio_written;
  set_audio_high_water(c, 16);
  CHECK(interp_audio(c) == InterpAudio::kInactive);  // one extra block left after refill
  ++c.audio_read;
  CHECK(interp_audio(c) == InterpAudio::kReady);
  c.audio_read = UINT32_MAX - 5;
  c.audio_written = 4;
  CHECK(interp_audio(c) == InterpAudio::kLow);  // ten unread across the counter wrap
  ++c.audio_written;
  CHECK(interp_audio(c) == InterpAudio::kReady);
}

int tests(const char* dir) {
  snprintf(g_path, sizeof g_path, "%s/audio.bin", dir);
  layout();
  wrap(8, 20000);
  wrap(32, 20000);
  high_water(8);
  high_water(32);
  reserve();
#ifdef BOSS_GAME
  frame_pacing(false);
  frame_pacing(true);
  frame_pacing(true, true);
#endif
  resume();
  stop();
  stall();
  gone();
  bad();
  unlink(g_path);
  if (g_fail) return 1;
  printf("PASS audio\n");
  return 0;
}

// --- live ---------------------------------------------------------------------------------------
Map g_live;
FILE* g_raw = nullptr;
bool g_live_end = false;   // __atomic: set by the main thread, read by the audio thread
uint32_t g_audio_frames = 0;
bool g_audio_bad = false;

void* audio_thread(void*) {
  int16_t buf[8 * kSamples];
  for (;;) {
    // Loaded before the read: a guest that ended before it has written all it will write.
    const bool end = __atomic_load_n(&g_live_end, __ATOMIC_ACQUIRE);
    bool bad;
    const uint32_t n = read_audio(g_live, buf, 8, &bad);
    if (bad) g_audio_bad = true;
    if (n != 0 && fwrite(buf, 2 * kSamples, n, g_raw) != n) g_audio_bad = true;
    g_audio_frames += n;
    if (n == 0 && (end || bad)) return nullptr;
    if (n == 0) sleep_us(1000);
  }
}

int live(int argc, char** argv, bool consumer) {
  if (argc < 6 || strcmp(argv[4], "--") != 0) {
    printf("usage: t_audio live <file> <out.raw> -- <command...>\n");
    return 1;
  }
  const char* why = "";
  if (!create(argv[2], 2000, &g_live, &why, consumer)) {
    printf("FAIL create: %s\n", why);
    return 1;
  }
  g_raw = fopen(argv[3], "wb");
  if (g_raw == nullptr) return 1;
  pthread_t t;
  if (pthread_create(&t, nullptr, audio_thread, nullptr) != 0) return 1;
  const pid_t child = fork();
  if (child == 0) {
    execvp(argv[5], argv + 5);
    _exit(127);
  }
  uint32_t k = 0;
  int status = 0;
  bool reaped = false;
  for (;;) {
    const uint8_t* record;
    uint32_t size;
    bool bad;
    const Next r = next(g_live, k, &record, &size, &bad, &why);
    if (r == Next::kFrame) {
      done(g_live, k++);
      continue;
    }
    if (r == Next::kStopped) {
      if (bad) printf("FAIL frame %u: %s\n", k, why);
      break;
    }
    if (waitpid(child, &status, WNOHANG) == child) {   // ended without a word
      reaped = true;
      break;
    }
  }
  if (!reaped)
    while (waitpid(child, &status, 0) < 0) {
    }
  __atomic_store_n(&g_live_end, true, __ATOMIC_RELEASE);
  pthread_join(t, nullptr);
  fclose(g_raw);
  const Control& c = *g_live.control;
  printf("t_audio: %u frames, %u audio frames, timeouts guest %u audio %u, dropped %u%s\n", k,
         g_audio_frames, c.guest_timeouts, c.audio_timeouts, c.audio_dropped,
         g_audio_bad ? ", FAIL audio ring" : "");
  printf("t_audio: audio_written %u\n", c.audio_written);
  printf("t_audio: command exit %d\n", WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
  return g_audio_bad ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc >= 2 && strcmp(argv[1], "live") == 0) return live(argc, argv, true);
  if (argc >= 2 && strcmp(argv[1], "live-noconsumer") == 0) return live(argc, argv, false);
  if (argc != 2) {
    printf("usage: t_audio <dir> | t_audio live|live-noconsumer <file> <out.raw> -- <cmd...>\n");
    return 1;
  }
  return tests(argv[1]);
}
