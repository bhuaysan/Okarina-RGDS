// The replay's stage times (profile.h). One thread: the replay runs on the thread that owns the
// GL context.
#include "profile.h"

#include <GLES3/gl32.h>
#include <string.h>
#include <time.h>

namespace profile {
namespace {
int g_current = -1;   // the stage whose time runs now, -1 none
uint64_t g_since = 0;  // when it last started running
}  // namespace

bool on = false, finish = false;
uint64_t ns[kStages];
uint64_t count[kStages];
uint64_t query_ns = 0, query_count = 0;

uint64_t now_ns() {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
}

void reset() {
  memset(ns, 0, sizeof ns);
  memset(count, 0, sizeof count);
  query_ns = query_count = 0;
}

void gpu_wait() {
  if (!on || !finish) return;
  Scope s(kGpuWait);
  glFinish();
}

void gpu_done() {
  if (on && finish) glFinish();
}

Scope::Scope(Stage s) {
  if (!on) return;
  const uint64_t t = now_ns();
  if (g_current >= 0) ns[g_current] += t - g_since;
  previous_ = g_current;
  g_current = s;
  ++count[s];
  g_since = t;
  active_ = true;
}

Scope::~Scope() {
  if (!active_) return;
  const uint64_t t = now_ns();
  ns[g_current] += t - g_since;
  g_current = previous_;
  g_since = t;
}

}  // namespace profile
