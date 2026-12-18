// The boots on the d-pad (--boots, the app's menu): left and right put the Iron or Hover Boots on,
// and the same key takes them off again. boots.cpp says how; runtime/guest/main.cpp boots_patch
// places the call.
#ifndef RUNTIME_HLE_BOOTS_H
#define RUNTIME_HLE_BOOTS_H
#include "../guest/guest.h"

// The guest's --boots argument: the keys' word (boundary.h app_boots) for a run without the app;
// with the app its own word counts, read at each press. False, with *why the reason, unless it is a
// decimal number boundary::boots_ok takes.
bool boots_set(const char* text, const char** why);
// Called by main() once the hook is placed; save_block is the title's (runtime/guest/title.h).
void boots_title(uint32_t save_block);

// The stub's call (svc_handlers.h kSvcBoots), in the player's button routine: r6 the player, r2 the
// buttons newly pressed. The answer goes to r2: the item to use, 0 for none.
void boots_press(GuestCpu* cpu);

#endif  // RUNTIME_HLE_BOOTS_H
