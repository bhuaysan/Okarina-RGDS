// The app's audio sink (round 104, audio.h). The AAudio facts are the public NDK pages saved as
// `docs/reference/AAudio - Android Developers (NDK guide).html` (the guide) and
// `docs/reference/AAudio.h - Android Developers (NDK reference).html` (the reference).
//
// Callback, not a thread of our own (a design decision of this round): the guide's "Using a high
// priority callback" runs it "in a higher-priority thread", and the device's mixer pulls each
// burst when it needs it, so the callback is the real-time clock D24 wants the guest paced by.
// The reference's AAudioStream_dataCallback lists what it must not do (allocate, file I/O,
// "use any mutexes or other synchronization primitives", sleep): read_audio never waits — an
// acquire load, memcpy of 640 bytes, a release store and one FUTEX_WAKE of the guest
// (boundary.h, "Audio"), a system call that does not block. A thread of our own writing with
// AAudioStream_write would add a second buffer and a blocking write, for nothing the callback
// lacks. Nothing in the callback logs (liblog takes locks); the counters are atomics the render
// thread logs.
//
// The stream (S15 Q3: the RG DS mixer runs 48000 Hz, PCM 16-bit, stereo, no fast mixer):
// output, shared mode, AAUDIO_FORMAT_PCM_I16, 2 channels, 48000 Hz requested so the framework
// does not resample, performance mode LOW_LATENCY (the guide: needed "along with a high-priority
// callback" for the lowest latency; on a device without a fast path the stream still opens),
// usage GAME. The rate the stream reports after opening is the one resampled to. A disconnect
// (the guide's "Disconnected audio stream": a route change, headphones) gives no return code to
// a data callback; the error callback is told, and since "the stopping and closing" must not be
// done on that thread, it starts a thread that closes the stream and opens a new one.
#include "audio.h"

#include <aaudio/AAudio.h>
#include <android/log.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <atomic>
#include <initializer_list>
#include <mutex>

#include "resample.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "OOT3D", __VA_ARGS__)

namespace audio {
namespace {

constexpr int32_t kWantRate = 48000;
constexpr uint32_t kFrame = boundary::kAudioFrameSamples;

uint64_t now_ns() {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
}

// The stream and the callback's state. Only the callback touches the resampler and `pending`;
// open/reopen set them while no callback runs (before requestStart, after close).
std::atomic<boundary::Map*> g_map{nullptr};
resample::Linear g_rs;
int16_t g_pending[kFrame * 2];   // the ring frame being resampled
uint32_t g_pos = 0, g_count = 0; // its frames consumed, its frames
// Round 107 (review 197 N1): the stream's life - open, start, pause, close - is decided under
// g_mu, by the render thread (open, start, pause, resume, stop) and by the reopen threads, never
// by an AAudio callback (on_error only starts a thread; the data callback takes no lock, the
// reference's rule). Every stream opened gets a serial number of its own, never reused (its
// error callback's userData), and g_serial is the current stream's (0: none), so a reopen thread
// acts only when the stream that reported the error is still the current one - whenever it gets
// the lock, in this run or a later one, and whatever address a later stream has. The old flag
// (g_reopening) let a pass that was late across stop() and the next open() close the next run's
// stream (N1); a check by address alone (round 107's first form, review 199) let a late error of
// a replaced stream replace a new one at the same address.
std::mutex g_mu;
AAudioStream* g_stream = nullptr;  // under g_mu
uint32_t g_serial = 0;             // under g_mu: g_stream's serial, 0 when there is none
uint32_t g_serials = 0;            // under g_mu: serials given so far
bool g_paused = false;             // under g_mu
std::atomic<uint32_t> g_serial_seen{0};  // g_serial, for on_error's early refusal (a hint only)
std::atomic<int> g_live{0};  // reopen threads started and not yet ended (stop() waits for 0)

// Counters: written by the callback (relaxed: each has one writer), read by the render thread.
std::atomic<uint32_t> c_read{0}, c_underruns{0}, c_callbacks{0}, c_reopened{0};
std::atomic<uint64_t> c_silent{0}, c_first{0}, c_last{0};
std::atomic<int32_t> c_rate{0};  // round 111: the open stream's rate
std::atomic<int32_t> c_min{0}, c_max{0};
// The stream's own underruns: those of closed streams, and the open one's as its callback last
// read them (AAudioStream_get*() is allowed in the callback; no other thread touches a stream
// that a reopen may be closing).
std::atomic<int32_t> c_xruns_closed{0}, c_xruns_open{0};
std::atomic<bool> c_bad{false};

aaudio_data_callback_result_t on_data(AAudioStream* stream, void*, void* data, int32_t frames) {
  c_xruns_open.store(AAudioStream_getXRunCount(stream), std::memory_order_relaxed);
  int16_t* out = static_cast<int16_t*>(data);
  const size_t want = frames > 0 ? size_t(frames) : 0;
  size_t done = 0;
  boundary::Map* m = g_map.load(std::memory_order_acquire);
  const uint32_t calls = c_callbacks.fetch_add(1, std::memory_order_relaxed);
  if (calls == 0 || frames < c_min.load(std::memory_order_relaxed))
    c_min.store(frames, std::memory_order_relaxed);
  if (frames > c_max.load(std::memory_order_relaxed)) c_max.store(frames, std::memory_order_relaxed);
  while (done < want && m != nullptr && !c_bad.load(std::memory_order_relaxed)) {
    if (g_pos == g_count) {  // the resampler took every frame it was given: the next ring frame
      bool bad = false;
      if (boundary::read_audio(*m, g_pending, 1, &bad) != 1) {
        if (bad) c_bad.store(true, std::memory_order_relaxed);
        break;
      }
      const uint64_t t = now_ns();
      if (c_read.fetch_add(1, std::memory_order_relaxed) == 0) c_first.store(t, std::memory_order_relaxed);
      c_last.store(t, std::memory_order_relaxed);
      g_pos = 0, g_count = kFrame;
    }
    size_t used = 0;
    done += resample::run(&g_rs, g_pending + g_pos * 2, g_count - g_pos, out + done * 2,
                          want - done, &used);
    g_pos += uint32_t(used);
  }
  if (done < want) {
    memset(out + done * 2, 0, (want - done) * 2 * sizeof(int16_t));
    // An underrun counts while the guest makes audio: from the first frame read until the
    // guest stops or the app has asked it to (the end of a run is not an underrun).
    if (m != nullptr && c_read.load(std::memory_order_relaxed) > 0 &&
        boundary::load(m->control->run_state) == boundary::kRunning &&
        boundary::load(m->control->app_request) == boundary::kRun) {
      c_underruns.fetch_add(1, std::memory_order_relaxed);
      c_silent.fetch_add(want - done, std::memory_order_relaxed);
    }
  }
  return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void on_error(AAudioStream*, void*, aaudio_result_t error);

// Opens g_stream with the settings above and sets the resampler for its rate. False, logged.
// Under g_mu.
bool open_stream() {
  AAudioStreamBuilder* b = nullptr;
  aaudio_result_t r = AAudio_createStreamBuilder(&b);
  if (r != AAUDIO_OK) {
    LOG("AUDIO FAIL AAudio_createStreamBuilder: %s", AAudio_convertResultToText(r));
    return false;
  }
  AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_OUTPUT);
  AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
  AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
  AAudioStreamBuilder_setChannelCount(b, resample::kChannels);
  AAudioStreamBuilder_setSampleRate(b, kWantRate);
  AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
  AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME);
  AAudioStreamBuilder_setDataCallback(b, on_data, nullptr);
  const uint32_t serial = ++g_serials;
  AAudioStreamBuilder_setErrorCallback(
      b, on_error, reinterpret_cast<void*>(uintptr_t(serial)));  // the stream's, for on_error
  AAudioStream* s = nullptr;
  r = AAudioStreamBuilder_openStream(b, &s);
  AAudioStreamBuilder_delete(b);
  if (r != AAUDIO_OK) {
    LOG("AUDIO FAIL AAudioStreamBuilder_openStream: %s", AAudio_convertResultToText(r));
    return false;
  }
  const int32_t rate = AAudioStream_getSampleRate(s);
  if (AAudioStream_getFormat(s) != AAUDIO_FORMAT_PCM_I16 ||
      AAudioStream_getChannelCount(s) != resample::kChannels ||
      !resample::init(&g_rs, boundary::kAudioRate, uint32_t(rate > 0 ? rate : 0))) {
    LOG("AUDIO FAIL the stream opened as format %d, %d channels, %d Hz; the sink writes PCM_I16 "
        "stereo", AAudioStream_getFormat(s), AAudioStream_getChannelCount(s), rate);
    AAudioStream_close(s);
    return false;
  }
  g_pos = g_count = 0;
  c_rate.store(rate, std::memory_order_relaxed);
  g_stream = s;
  g_serial = serial;
  g_serial_seen.store(serial);
  LOG("AUDIO stream: %d Hz, PCM_I16, 2 channels, sharing %s, performance %s, burst %d frames, "
      "buffer %d of %d frames; resampling %u -> %d Hz, linear",
      rate, AAudioStream_getSharingMode(s) == AAUDIO_SHARING_MODE_SHARED ? "shared" : "exclusive",
      AAudioStream_getPerformanceMode(s) == AAUDIO_PERFORMANCE_MODE_LOW_LATENCY ? "low latency"
                                                                             : "other",
      AAudioStream_getFramesPerBurst(s), AAudioStream_getBufferSizeInFrames(s),
      AAudioStream_getBufferCapacityInFrames(s), boundary::kAudioRate, rate);
  return true;
}

// Under g_mu: closes the stream with the error and opens a new one, started unless the run is
// paused - but only when that stream is still the current one (its serial is g_serial). An error
// of a stream already replaced, or closed by stop(), does nothing. So
// every error of the current stream is followed by its replacement (review 196: also an error of
// the reopened stream that comes while its reopen still runs - its own thread waits for g_mu and
// then finds that stream current), and nothing a run started acts on the next run's stream.
void* reopen(void* arg) {
  const uint32_t serial = uint32_t(reinterpret_cast<uintptr_t>(arg));
  {
    std::lock_guard<std::mutex> l(g_mu);
    if (serial != g_serial || g_stream == nullptr) {
      LOG("AUDIO an error of stream %u, which is no longer the current one (%u): nothing to "
          "reopen", serial, g_serial);
    } else {
      AAudioStream* old = g_stream;
      g_stream = nullptr;
      g_serial = 0;
      // The reference (AAudioStreamBuilder_setDataCallback): the data callback "will stop being
      // called after AAudioStream_requestPause() or AAudioStream_requestStop() is called".
      AAudioStream_requestStop(old);
      AAudioStream_close(old);
      c_xruns_closed.fetch_add(c_xruns_open.exchange(0));
      if (open_stream()) {
        c_reopened.fetch_add(1);
        if (g_paused) {
          LOG("AUDIO reopened after an error, paused: it starts on resume");
        } else {
          const aaudio_result_t r = AAudioStream_requestStart(g_stream);
          LOG("AUDIO reopened after an error: requestStart %s", AAudio_convertResultToText(r));
        }
      } else {
        LOG("AUDIO the stream could not be reopened: no sound from here on");
      }
    }
  }
  g_live.fetch_sub(1);
  return nullptr;
}

// The error callback (AAudio's thread): the guide says to launch a new thread for the disconnect,
// since "the stopping and closing" must not be done here; it takes no lock (the reopen thread
// waits for g_mu, not this callback). Each error starts its own thread: they are rare (a route
// change), and each one acts only on its own stream (reopen()).
void on_error(AAudioStream*, void* user, aaudio_result_t) {
  if (uint32_t(reinterpret_cast<uintptr_t>(user)) != g_serial_seen.load()) return;  // replaced
  g_live.fetch_add(1);
  pthread_t t;
  if (pthread_create(&t, nullptr, reopen, user) == 0) pthread_detach(t);
  else g_live.fetch_sub(1);
}

}  // namespace

bool open() {
  // Each open() starts a run (round 105: a second run in the same process, am start after the
  // first, starts from nothing of the first). Round 107: a reopen thread of an earlier run that
  // gets g_mu after this finds another serial current and does nothing (reopen()).
  std::lock_guard<std::mutex> l(g_mu);
  g_paused = false;
  for (std::atomic<uint32_t>* c : {&c_read, &c_underruns, &c_callbacks, &c_reopened}) c->store(0);
  for (std::atomic<uint64_t>* c : {&c_silent, &c_first, &c_last}) c->store(0);
  for (std::atomic<int32_t>* c : {&c_min, &c_max, &c_xruns_closed, &c_xruns_open}) c->store(0);
  c_bad.store(false);
  return open_stream();
}

bool start(boundary::Map* m) {
  std::lock_guard<std::mutex> l(g_mu);
  if (g_stream == nullptr) return false;
  g_map.store(m, std::memory_order_release);
  const aaudio_result_t r = AAudioStream_requestStart(g_stream);
  LOG("AUDIO requestStart: %s", AAudio_convertResultToText(r));
  return r == AAUDIO_OK;
}

// Round 107: the app has left the screen. The reference: requestPause "will freeze the data flow
// but not flush any buffers. Use AAudioStream_requestStart() to resume playback after a pause."
// No callback reads the ring while paused, so the guest fills it and then waits (D24's
// back-pressure). A stream reopened during the pause stays unstarted until resume().
void pause() {
  std::lock_guard<std::mutex> l(g_mu);
  g_paused = true;
  if (g_stream != nullptr) {
    const aaudio_result_t r = AAudioStream_requestPause(g_stream);
    LOG("AUDIO requestPause: %s", AAudio_convertResultToText(r));
  }
}

void resume() {
  std::lock_guard<std::mutex> l(g_mu);
  g_paused = false;
  if (g_stream != nullptr) {
    const aaudio_result_t r = AAudioStream_requestStart(g_stream);
    LOG("AUDIO requestStart after the pause: %s", AAudio_convertResultToText(r));
  }
}

void stop() {
  {
    std::lock_guard<std::mutex> l(g_mu);
    if (g_stream != nullptr) {
      AAudioStream_requestStop(g_stream);  // its data callback stops (reopen()'s page)
      AAudioStream_close(g_stream);
      g_stream = nullptr;
      g_serial = 0;
      c_xruns_closed.fetch_add(c_xruns_open.exchange(0));
    }
  }
  // The reopen threads started so far end without touching a stream (each finds its serial no
  // longer current under g_mu); one an error callback of a closed stream would start after this
  // (no saved page says AAudio calls none) does the same.
  while (g_live.load() != 0) {
    struct timespec t = {0, 1000000};
    nanosleep(&t, nullptr);
  }
  g_map.store(nullptr, std::memory_order_release);
}

Counts counts() {
  Counts c;
  c.read = c_read.load(std::memory_order_relaxed);
  c.underruns = c_underruns.load(std::memory_order_relaxed);
  c.silent = c_silent.load(std::memory_order_relaxed);
  c.first_ns = c_first.load(std::memory_order_relaxed);
  c.last_ns = c_last.load(std::memory_order_relaxed);
  c.callbacks = c_callbacks.load(std::memory_order_relaxed);
  c.min_frames = c_min.load(std::memory_order_relaxed);
  c.max_frames = c_max.load(std::memory_order_relaxed);
  c.reopened = c_reopened.load(std::memory_order_relaxed);
  c.bad = c_bad.load(std::memory_order_relaxed);
  c.xruns = c_xruns_closed.load() + c_xruns_open.load();
  c.rate = c_rate.load(std::memory_order_relaxed);
  return c;
}

}  // namespace audio
