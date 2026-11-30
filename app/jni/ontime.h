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

}  // namespace ontime

#endif  // APP_JNI_ONTIME_H
