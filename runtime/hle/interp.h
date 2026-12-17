// The picture in between (--lever 1024, kLeverInterp): the game's logic steps at 30 Hz and the top
// screen gets a picture at every VBlank, the first of each step half way between the last step and
// this one. interp.cpp says how; runtime/guest/main.cpp interp_patch places the calls.
#ifndef RUNTIME_HLE_INTERP_H
#define RUNTIME_HLE_INTERP_H
#include "../guest/guest.h"

// Called by main() when the lever is on; vblank_count is the title's word (runtime/guest/title.h).
void interp_set(uint32_t vblank_count);

// The stubs' calls, in the order the draw reaches them (svc_handlers.h kSvcInterp*). r4 is the
// renderer inside the draw, r0 before and after it; the answer goes to r2.
void interp_begin(GuestCpu* cpu);     // before the draw. r2 = 1: draw a picture in between first
void interp_sort(GuestCpu* cpu);      // at the queue's sort. r2 = 1: done already, leave it out
void interp_camera(GuestCpu* cpu);    // after the sort, before the draw reads the camera
void interp_updates(GuestCpu* cpu);   // before the draw's per-step updates. r2 = 1: done already
void interp_scene(GuestCpu* cpu);     // after them, before the first model is drawn
void interp_bottom(GuestCpu* cpu);    // before the bottom screen. r2 = 1: leave it out
void interp_end(GuestCpu* cpu);       // after the picture in between

// Why no savestate may be made now, or nullptr: guest memory holds blended values, or the draw
// that follows relies on what the picture in between has done.
const char* interp_state_refusal();
// With the lever: one line on what was blended, at the end of a --frames run.
void interp_report();

#endif  // RUNTIME_HLE_INTERP_H
