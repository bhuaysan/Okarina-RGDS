// The Vulkan guest. Keep the per-step trace for benchmark runs only.
#pragma once
#include <sched.h>
#include "fight.h"

uint32_t boss_unread();
void boss_span_step();

namespace boss_steps {
struct Sample {
  uint64_t wall, cpu, frame_wait, audio_wait, process;
  uint32_t frame, backlog, unread;
  int busy;
  bool ready, extra;
};
static Sample samples[(FightRecords + 1) / 2];
static unsigned count;
static bool playing;
static bool ready_only, short_reserve, headroom, rolling;
static bool ceiling, initialized_only;
static unsigned guarded_floor;
static const char *pattern;

static uint64_t ns(clockid_t clock) {
  timespec t;
  if (clock_gettime(clock, &t)) {
    fprintf(stderr, "guest: STOP boss step clock %d\n", clock);
    exit(1);
  }
  return uint64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
}

static void begin(uint32_t frame, uint32_t backlog, int busy,
                  boundary::InterpAudio audio) {
  if (count == 0) {
    if (getenv("PIN_PAIR")) {
      cpu_set_t set;
      CPU_ZERO(&set);
      CPU_SET(2, &set);
      if (sched_setaffinity(0, sizeof set, &set)) {
        fprintf(stderr, "guest: STOP cannot pin game thread\n");
        exit(1);
      }
      fprintf(stderr, "guest: cpu 2\n");
    }
    playing = getenv("OKARINA_VULKAN_PLAY") != nullptr;
    initialized_only = getenv("INITIALIZED_BUSY") != nullptr;
    ceiling = getenv("PROBE_CEILING") != nullptr;
    rolling = getenv("ROLLING_BUDGET") != nullptr;
    ready_only = getenv("READY_ONLY") != nullptr;
    headroom = getenv("CPU_HEADROOM") != nullptr;
    short_reserve = getenv("SHORT_RESERVE") != nullptr;
    const char *floor = getenv("GUARDED_FLOOR");
    if (floor) {
      if (!ready_only || short_reserve ||
          (strcmp(floor, "9") && strcmp(floor, "10"))) {
        fprintf(stderr, "guest: STOP invalid guarded audio floor %s\n", floor);
        exit(1);
      }
      guarded_floor = !strcmp(floor, "9") ? 9 : 10;
    }
    pattern = getenv("BOSS_PATTERN");
    if (pattern && (getenv("FULL_FIGHT") || strlen(pattern) != 90 || strspn(pattern, "01") != 90)) {
      fprintf(stderr, "guest: STOP invalid boss comparison pattern\n");
      exit(1);
    }
  }
  // Free play only needs the preceding two steps for pacing.
  if (playing && count == 3) {
    samples[0] = samples[1];
    samples[1] = samples[2];
    count = 2;
  }
  if (count >= sizeof samples / sizeof *samples) {
    fprintf(stderr, "guest: STOP boss step trace full at %u\n", frame);
    exit(1);
  }
  boss_span_step();
  samples[count++] = {ns(CLOCK_MONOTONIC),
                      ns(CLOCK_THREAD_CPUTIME_ID),
                      boundary::frame_wait_ns,
                      boundary::audio_wait_ns,
                      ns(CLOCK_PROCESS_CPUTIME_ID),
                      frame,
                      backlog,
                      boss_unread(),
                      busy,
                      audio == boundary::InterpAudio::kReady,
                      false};
}

// ASSUMPTION: the two most recent steps together distinguish a
// single delayed ALSA wake-up from sustained overload. Never relax
// the reserve for a stall like the 45-51 ms steps in 09-performance.md.
static bool within_budget() {
  // Diagnostic upper bound for the short state. Back off on a long
  // step or below six blocks. Judge silence and the minimum separately.
  if (ceiling && count > 1) {
    const Sample &s = samples[count - 1], &last = samples[count - 2];
    return s.unread >= 6 && s.wall - last.wall < 44000000 &&
           s.cpu - last.cpu < 29000000;
  }
  if (!rolling || count < 3)
    return false;
  const Sample &s = samples[count - 1], &last = samples[count - 2],
               &prev = samples[count - 3];
  return s.unread >= 8 && s.busy >= 0 && s.busy < 96 &&
         s.wall - last.wall < 43000000 && s.wall - prev.wall < 72500000 &&
         s.cpu - last.cpu < 27000000 && s.cpu - prev.cpu < 49000000;
}

// ASSUMPTION: with three queued records and some render CPU spare,
// nine audio blocks (44 ms) can cover a second draw. Reject on silence
// or longer panel gaps in the paired flash measurements.
static bool eligible(bool even, bool full, boundary::InterpAudio audio) {
  const Sample &s = samples[count - 1];
  if (ready_only && audio == boundary::InterpAudio::kLow && within_budget())
    return true;
  const bool reserve = short_reserve && full &&
                       audio == boundary::InterpAudio::kLow && s.unread >= 9 &&
                       s.unread <= 10;
  // ASSUMPTION: two queued records and a cheap preceding step leave
  // room for one more pose. Keep the eleven-block rule during CPU
  // overload or a stall like the one in 09-performance.md (frame 11405).
  if (guarded_floor && count > 1 && audio == boundary::InterpAudio::kLow &&
      s.unread >= guarded_floor && s.unread <= 10 && s.backlog >= 2) {
    const Sample &prev = samples[count - 2];
    return s.cpu - prev.cpu < 26000000 && s.wall - prev.wall < 38000000;
  }
  return (ready_only || even) && (s.ready || reserve);
}
// ASSUMPTION: overlapping command recording can sustain more than
// 90% render CPU for four steps while the guest still has CPU to spare.
// Reject on sound loss, rising queue delay or more long intervals.
static bool busy_limit(bool busy) {
  if (within_budget())
    return false;
  if (!headroom || count < 2 || !busy)
    return busy;
  const Sample &s = samples[count - 1], &prev = samples[count - 2];
  return s.busy >= 96 || s.cpu - prev.cpu >= 26000000 ||
         s.wall - prev.wall >= 38000000;
}
// For image checks only. Readback changes timing and would otherwise
// make the two runs choose different poses. Camera and late checks stand.
static bool skip(bool normal) {
  return pattern ? pattern[count - 1] == '0' : normal;
}
static void draw() { samples[count - 1].extra = true; }

static void report() {
  if (playing) return;
  fprintf(stderr, "guest: initialized busy %d\n", initialized_only);
  fprintf(stderr, "guest: queue slots %u\n", boundary::kFrameSlots);
  fprintf(stderr, "guest: ceiling %d\n", ceiling);
  fprintf(stderr, "guest: rolling %d\n", rolling);
  fprintf(stderr, "guest: headroom %d\n", headroom);
  fprintf(stderr, "guest: guarded floor %u\n", guarded_floor);
  fprintf(stderr, "guest: recovery %s\n",
          short_reserve ? "short"
          : ready_only  ? "ready"
                        : "alternate");
  for (unsigned i = 0; i < count; ++i) {
    const Sample &s = samples[i];
    fprintf(stderr, "GAMECPU %u %llu\n", s.frame, (unsigned long long)s.process);
    fprintf(stderr, "BLOCKED %u %llu %llu\n", s.frame, (unsigned long long)s.frame_wait,
            (unsigned long long)s.audio_wait);
    fprintf(stderr, "STEP %u %u %u %d %d %d %llu %llu\n", s.frame, s.backlog,
            s.unread, s.busy, s.ready, s.extra, (unsigned long long)s.wall,
            (unsigned long long)s.cpu);
  }
}
} // namespace boss_steps
