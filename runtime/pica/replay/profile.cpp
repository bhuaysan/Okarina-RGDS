// The replay's stage times (profile.h). One thread: the replay runs on the thread that owns the
// GL context.
#include "profile.h"

#include <GLES3/gl32.h>
#include <stdio.h>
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
DrawChanges changes;

uint64_t now_ns() {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
}

void reset() {
  memset(ns, 0, sizeof ns);
  memset(count, 0, sizeof count);
  query_ns = query_count = 0;
  memset(&changes, 0, sizeof changes);
}

void format_changes(char* buf, unsigned long size) {
  static const char* const kName[kChanges] = {"pass",    "target",  "program", "texture",
                                              "format",  "uniform", "state"};
  const DrawChanges& c = changes;
  auto us = [](uint64_t ns, uint64_t n) { return n != 0 ? double(ns) / 1e3 / double(n) : 0.0; };
  int at = snprintf(buf, size, "%llu draws, changed:", (unsigned long long)c.draws);
  for (int i = 0; i < kChanges && at > 0 && size_t(at) < size; ++i)
    at += snprintf(buf + at, size - size_t(at), " %s %llu (%.1f us)", kName[i],
                   (unsigned long long)c.changed[i], us(c.call_ns[i], c.changed[i]));
  if (at > 0 && size_t(at) < size)
    at += snprintf(buf + at, size - size_t(at),
                   "; none %llu (%.1f us), mergeable %llu, same arrays %llu; call us %.1f; masks",
                   (unsigned long long)c.none, us(c.none_ns, c.none),
                   (unsigned long long)c.mergeable, (unsigned long long)c.same_arrays,
                   us(c.all_ns, c.draws));
  // The six most frequent sets of items changed (bit i = Change i).
  bool shown[1u << kChanges] = {};
  for (int top = 0; top < 6 && at > 0 && size_t(at) < size; ++top) {
    uint32_t best = 0;
    bool any = false;
    for (uint32_t m = 0; m < (1u << kChanges); ++m)
      if (!shown[m] && c.masks[m] != 0 && (!any || c.masks[m] > c.masks[best])) best = m, any = true;
    if (!any) break;
    shown[best] = true;
    at += snprintf(buf + at, size - size_t(at), " %02X:%llu/%.1f", best,
                   (unsigned long long)c.masks[best], us(c.mask_ns[best], c.masks[best]));
  }
  // Pipeline::Uniform's order (pipeline.h).
  static const char* const kUniform[DrawChanges::kUniformSlots] = {
      "c",    "b",     "depth", "const",     "sampler0", "sampler1",  "sampler2",
      "bias", "fog-colour", "fog-lut", "alpha-ref", "tag-value", "tag-map", "buffer",
      "squash", "lit", "light", "spec", "lut-d0"};
  if (at > 0 && size_t(at) < size)
    at += snprintf(buf + at, size - size_t(at), "; sends c %llu (vec4 %llu span %llu)",
                   (unsigned long long)c.sends[0], (unsigned long long)c.c_vec4,
                   (unsigned long long)c.c_span);
  for (int u = 1; u < DrawChanges::kUniformSlots && at > 0 && size_t(at) < size; ++u)
    at += snprintf(buf + at, size - size_t(at), " %s %llu", kUniform[u],
                   (unsigned long long)c.sends[u]);
  if (at > 0 && size_t(at) < size)
    snprintf(buf + at, size - size_t(at), "; instances %llu in %llu calls",
             (unsigned long long)c.joined, (unsigned long long)c.instanced);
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
