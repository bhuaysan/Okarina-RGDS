// The stand-ins for liblog and AAudio (round 105, tests/app/fake.h). Streams are never freed, so
// a pointer a test holds stays valid; one recursive lock covers the registry and every callback
// the fake makes, so a callback never runs while the stream is being closed (AAudio's own rule:
// no callback after AAudioStream_close returns) - the error callback may start a thread that
// closes the stream, which then waits for the callback to return.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <mutex>

#include "fake.h"

struct AAudioStreamStruct {
  AAudioStream_dataCallback data = nullptr;
  AAudioStream_errorCallback error = nullptr;
  bool started = false, closed = false;
};
struct AAudioStreamBuilderStruct {
  AAudioStream_dataCallback data = nullptr;
  AAudioStream_errorCallback error = nullptr;
};

namespace {

std::recursive_mutex g_lock;
constexpr int kMaxLines = 4096, kMaxStreams = 64;
char* g_lines[kMaxLines];
int g_nlines = 0;
AAudioStream g_streams[kMaxStreams];
int g_nstreams = 0, g_fail_opens = 0, g_after_close = 0;
void (*g_start_hook)(AAudioStream*) = nullptr;

void sleep_ms(int ms) {
  struct timespec t = {ms / 1000, long(ms % 1000) * 1000000L};
  nanosleep(&t, nullptr);
}

}  // namespace

int __android_log_print(int, const char*, const char* fmt, ...) {
  char buf[2048];
  va_list a;
  va_start(a, fmt);
  vsnprintf(buf, sizeof buf, fmt, a);
  va_end(a);
  std::lock_guard<std::recursive_mutex> l(g_lock);
  printf("log: %s\n", buf);
  fflush(stdout);
  if (g_nlines < kMaxLines) g_lines[g_nlines++] = strdup(buf);
  return 1;
}

namespace fake {

int log_count() {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  return g_nlines;
}
const char* log_line(int i) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  return i >= 0 && i < g_nlines ? g_lines[i] : nullptr;
}
const char* log_wait(const char* prefix, int ms, int from, int* at) {
  for (int waited = 0;; waited += 5) {
    {
      std::lock_guard<std::recursive_mutex> l(g_lock);
      for (int i = from; i < g_nlines; ++i)
        if (strncmp(g_lines[i], prefix, strlen(prefix)) == 0) {
          if (at != nullptr) *at = i;
          return g_lines[i];
        }
    }
    if (waited >= ms) return nullptr;
    sleep_ms(5);
  }
}
int log_lines(const char* prefix) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  int n = 0;
  for (int i = 0; i < g_nlines; ++i) n += strncmp(g_lines[i], prefix, strlen(prefix)) == 0;
  return n;
}

int streams_open() {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  int n = 0;
  for (int i = 0; i < g_nstreams; ++i) n += !g_streams[i].closed;
  return n;
}
int streams_running() {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  int n = 0;
  for (int i = 0; i < g_nstreams; ++i) n += !g_streams[i].closed && g_streams[i].started;
  return n;
}
int streams_opened() {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  return g_nstreams;
}
AAudioStream* stream_last() {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  return g_nstreams > 0 ? &g_streams[g_nstreams - 1] : nullptr;
}
AAudioStream* stream_at(int n) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  return n >= 0 && n < g_nstreams ? &g_streams[n] : nullptr;
}
bool stream_closed(AAudioStream* s) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  return s->closed;
}
void fail_opens(int n) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  g_fail_opens = n;
}
bool fire_error(AAudioStream* s) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  if (s->closed) {
    ++g_after_close;
    return false;
  }
  if (s->error != nullptr) s->error(s, nullptr, AAUDIO_ERROR_DISCONNECTED);
  return true;
}
void on_start(void (*hook)(AAudioStream*)) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  g_start_hook = hook;
}
bool pull(AAudioStream* s, int16_t* out, int32_t frames) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  if (s->closed) ++g_after_close;
  if (s->closed || !s->started || s->data == nullptr) return false;
  s->data(s, nullptr, out, frames);
  return true;
}
int calls_after_close() {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  return g_after_close;
}

}  // namespace fake

aaudio_result_t AAudio_createStreamBuilder(AAudioStreamBuilder** builder) {
  *builder = new AAudioStreamBuilder;
  return AAUDIO_OK;
}
const char* AAudio_convertResultToText(aaudio_result_t r) {
  return r == AAUDIO_OK ? "AAUDIO_OK" : "AAUDIO_ERROR (fake)";
}
void AAudioStreamBuilder_setDirection(AAudioStreamBuilder*, aaudio_direction_t) {}
void AAudioStreamBuilder_setSharingMode(AAudioStreamBuilder*, aaudio_sharing_mode_t) {}
void AAudioStreamBuilder_setFormat(AAudioStreamBuilder*, aaudio_format_t) {}
void AAudioStreamBuilder_setChannelCount(AAudioStreamBuilder*, int32_t) {}
void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder*, int32_t) {}
void AAudioStreamBuilder_setPerformanceMode(AAudioStreamBuilder*, aaudio_performance_mode_t) {}
void AAudioStreamBuilder_setUsage(AAudioStreamBuilder*, aaudio_usage_t) {}
void AAudioStreamBuilder_setDataCallback(AAudioStreamBuilder* b, AAudioStream_dataCallback c, void*) {
  b->data = c;
}
void AAudioStreamBuilder_setErrorCallback(AAudioStreamBuilder* b, AAudioStream_errorCallback c,
                                          void*) {
  b->error = c;
}
aaudio_result_t AAudioStreamBuilder_openStream(AAudioStreamBuilder* b, AAudioStream** stream) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  *stream = nullptr;
  if (g_fail_opens > 0) {
    --g_fail_opens;
    return AAUDIO_ERROR_INTERNAL;
  }
  if (g_nstreams == kMaxStreams) return AAUDIO_ERROR_INTERNAL;
  AAudioStream* s = &g_streams[g_nstreams++];
  s->data = b->data;
  s->error = b->error;
  *stream = s;
  return AAUDIO_OK;
}
aaudio_result_t AAudioStreamBuilder_delete(AAudioStreamBuilder* b) {
  delete b;
  return AAUDIO_OK;
}
aaudio_result_t AAudioStream_requestStart(AAudioStream* s) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  if (s->closed) return AAUDIO_ERROR_INTERNAL;
  s->started = true;
  if (g_start_hook != nullptr) g_start_hook(s);
  return AAUDIO_OK;
}
aaudio_result_t AAudioStream_requestStop(AAudioStream* s) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  s->started = false;
  return AAUDIO_OK;
}
aaudio_result_t AAudioStream_close(AAudioStream* s) {
  std::lock_guard<std::recursive_mutex> l(g_lock);
  s->closed = true;
  s->started = false;
  return AAUDIO_OK;
}
int32_t AAudioStream_getSampleRate(AAudioStream*) { return 48000; }
aaudio_format_t AAudioStream_getFormat(AAudioStream*) { return AAUDIO_FORMAT_PCM_I16; }
int32_t AAudioStream_getChannelCount(AAudioStream*) { return 2; }
aaudio_sharing_mode_t AAudioStream_getSharingMode(AAudioStream*) { return AAUDIO_SHARING_MODE_SHARED; }
aaudio_performance_mode_t AAudioStream_getPerformanceMode(AAudioStream*) {
  return AAUDIO_PERFORMANCE_MODE_LOW_LATENCY;
}
int32_t AAudioStream_getFramesPerBurst(AAudioStream*) { return 960; }
int32_t AAudioStream_getBufferSizeInFrames(AAudioStream*) { return 1920; }
int32_t AAudioStream_getBufferCapacityInFrames(AAudioStream*) { return 3840; }
int32_t AAudioStream_getXRunCount(AAudioStream*) { return 0; }
