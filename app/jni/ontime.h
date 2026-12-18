// Round 151 (ROADMAP item 106, D31 part 1): whether a new picture reached its screen's display on
// time. D31: "A new picture is on time when its interval to the picture before it, in refreshes,
// equals their distance in guest VBlanks. A picture 4 or more guest VBlanks after the one before
// it is a load pause (the game itself drew nothing): left out, counted apart." The interval is
// the one app.cpp's DisplayClock already measures on the display's own clock (the present times
// of two new pictures in a row on one screen, in refreshes rounded); the distance is the
// difference of the two pictures' frame numbers, since the guest publishes one frame record per
// VBlank pair (runtime/hle/threads.cpp idle_vblank: capture_frame(g_frames) at each pair, and
// the boundary's frame k is in slot k, runtime/shared/boundary.h publish()).
//
// "The one before it" is read twice, as the two halves of the rule name two things:
//   the distance  to the picture before it on the display (the last one shown on that screen),
//                 so that a picture the app did not present (skip_present) leaves the next one
//                 late, not on time;
//   the pause     to the game's own new picture before it (the frame before it whose screens
//                 changed, shown or not), so that only a stretch where the game drew nothing is
//                 a load pause, never one where the app fell behind.
// A late picture (more refreshes than VBlanks) is counted, and once more when it is 2 or more
// refreshes late (D31: "none 2 or more refreshes late"); an early one (fewer refreshes, the same
// refresh included) is neither on time nor late. The on-time share is on time / (on time + late +
// early): the pauses are left out.
#ifndef APP_JNI_ONTIME_H
#define APP_JNI_ONTIME_H

#include <stdint.h>

namespace ontime {

constexpr int64_t kPauseVBlanks = 4;  // D31: 4 or more guest VBlanks with no new picture

enum Kind : int { kOnTime = 0, kLate, kEarly, kPause };

// `refreshes`: the interval to the picture before it on the display, in refreshes rounded (0: in
// the same refresh); `vblanks`: the guest VBlanks between the two pictures' frames; `gap`: the
// guest VBlanks since the game's own new picture before this one.
inline Kind classify(int64_t refreshes, int64_t vblanks, int64_t gap) {
  if (gap >= kPauseVBlanks) return kPause;
  if (refreshes == vblanks) return kOnTime;
  return refreshes > vblanks ? kLate : kEarly;
}

struct Counts {
  uint64_t on_time = 0, late = 0, late2 = 0, early = 0, pauses = 0;  // late2: of late, by 2+
  void add(int64_t refreshes, int64_t vblanks, int64_t gap) {
    switch (classify(refreshes, vblanks, gap)) {
      case kOnTime: ++on_time; break;
      case kLate:
        ++late;
        if (refreshes - vblanks >= 2) ++late2;
        break;
      case kEarly: ++early; break;
      case kPause: ++pauses; break;
    }
  }
  uint64_t counted() const { return on_time + late + early; }
  // The share on time, in percent of the pictures counted (100 when none is).
  double share() const { return counted() == 0 ? 100.0 : 100.0 * double(on_time) / double(counted()); }
  Counts since(const Counts& before) const {
    Counts d;
    d.on_time = on_time - before.on_time, d.late = late - before.late;
    d.late2 = late2 - before.late2, d.early = early - before.early;
    d.pauses = pauses - before.pauses;
    return d;
  }
};

// Why a late picture missed the refresh it was due at (ROADMAP item 147: on Linux the LATE lines'
// classes left 88 % of the late pictures unknown). Times CLOCK_MONOTONIC ns: `pub` the guest's
// publish of its frame, `recv` the app's receive of it, `queued` the moment the app chose its
// refresh (queue_picture, just before the swap), `target` that refresh (0: not queued), `due` the
// refresh it was due at (the picture before it on the display plus its distance in guest VBlanks),
// `latency` the display's composite-to-present latency (on Linux the vblank's length: a refresh is
// reached by a flip submitted before its vblank starts, due - latency), `margin` the queue margin
// picture_refresh keeps before that start, `period` a refresh. The first that fits:
//   unqueued  no refresh was chosen for it (no display timing)
//   flip      queued for its due refresh or before, shown later: the flip missed its vblank
//   queue     queued in time for its due refresh (margin included) and still given a later one:
//             the queue's own cadence (picture_refresh counts from the last picture's target,
//             `due` from its present)
//   margin    queued after due - latency - margin but not after due - latency: without the margin
//             it would have been queued for the refresh it was due at
//   guest     published after due - latency: the guest's frame came too late for any present
//   backlog   published in time, received after due - latency: the app was still busy before it
//   render    received in time, queued after due - latency: the app's own work on this picture
enum Why : int {
  kWhyUnqueued = 0, kWhyFlip, kWhyQueue, kWhyMargin, kWhyGuest, kWhyBacklog, kWhyRender
};
inline const char* why_name(Why w) {
  static const char* const kNames[] = {"unqueued", "flip",    "queue", "margin",
                                       "guest",    "backlog", "render"};
  return kNames[w];
}
inline Why why_late(int64_t pub, int64_t recv, int64_t queued, int64_t target, int64_t due,
                    int64_t latency, int64_t margin, int64_t period) {
  if (target == 0) return kWhyUnqueued;
  if (target <= due + period / 2) return kWhyFlip;
  const int64_t start = due - latency;  // the due refresh's vblank starts
  if (queued <= start - margin) return kWhyQueue;
  if (queued <= start) return kWhyMargin;
  if (pub > start) return kWhyGuest;
  if (recv > start) return kWhyBacklog;
  return kWhyRender;
}

// A queued picture shown one refresh after its own: its GPU work outlasted the queue margin, or its
// flip was not taken. The cadence then goes on from where it was shown (take(): what to add to the
// last queued refresh), so the pictures after it have that refresh more for their work. Left where
// it was, it kept every picture at the margin: with the fragment programs held (fshader.h
// hold_open), the boss replay on the RG DS Plus had 11 to 34 pictures flipped a refresh late in six
// runs, and 2 to 7 in five with the move (2026-12-16). picture_refresh() (app.cpp) still bounds how
// far ahead a picture waits.
// A picture later than that is a hitch, not the margin: moving for it only adds a second uneven
// interval (tests/app measure-ontime: 77.9 % on time with such moves, 88.5 % without). And at most
// one move in kSlipRest VBlanks: GPU work longer than the bound allows for would else move the
// cadence and have it pulled back at every picture.
constexpr int32_t kSlipRest = 120;  // 2 s
struct Slip {
  int64_t by = 0;
  uint32_t moved = 0;  // the last frame queued before the move
  bool any = false;
  void shown(uint32_t frame, int64_t target, int64_t at, int64_t period) {
    if (any && int32_t(frame - moved) <= kSlipRest) return;
    if (at > target + period / 2 && at <= target + period + period / 2) by = period;
  }
  int64_t take(uint32_t last_frame) {
    const int64_t d = by;
    if (d != 0) moved = last_frame, any = true, by = 0;
    return d;
  }
};

// With the pictures one refresh apart (the pictures in between): how long a picture takes from the
// guest's publish to its refresh. Every late picture moves the cadence back a refresh, and one
// refresh apart nothing moved it forward again: on the RG DS Plus (2026-12-18, boss and hyrule,
// --lever 1080) it grew to 92-106 ms (p95). The guest then waited for a free frame slot, which cost
// sound and pictures in between. Past 4.5 refreshes for kLagPictures pictures in a row the cadence
// goes one refresh forward: at a picture 2 or more VBlanks after the last (forward()), or, where
// every VBlank has a picture, by leaving one out first (over(), DisplayClock::in_time).
// A scene may need the time: there the next picture misses its refresh, Slip moves the cadence back
// and this forward again, 80 times on the bottom screen of one boss replay. So for kLagRest VBlanks
// after a move the limit is 5.5 refreshes.
// ASSUMPTION: 4.5 refreshes (75 ms) leave the guest a free slot: a frame is done about 25 ms before
// its refresh (the same replays), so about 50 ms, 3 slots, after its publish; flips if interp_report
// counts many steps at backlog 3 while the lag stays under it.
constexpr int64_t kLagHalves = 9, kLagRestHalves = 11;  // the limits, in half refreshes
constexpr int kLagPictures = 8;
constexpr int32_t kLagRest = 600;  // 10 s
struct Lag {
  int in_row = 0;
  uint32_t moved = 0;  // the frame of the last move
  bool any = false;
  bool over() const { return in_row >= kLagPictures; }
  // Frame `frame`'s picture, about to be queued for `due`, `distance` refreshes after the last: the
  // refreshes to take off (0 or 1).
  int64_t forward(uint32_t frame, int64_t due, int64_t pub, int64_t period, int64_t distance) {
    const bool rest = any && int32_t(frame - moved) <= kLagRest;
    if (due - pub <= (rest ? kLagRestHalves : kLagHalves) * period / 2) return in_row = 0;
    if (in_row < kLagPictures) ++in_row;
    if (!over() || distance < 2) return 0;
    in_row = 0, moved = frame, any = true;
    return 1;
  }
};

}  // namespace ontime

#endif  // APP_JNI_ONTIME_H
