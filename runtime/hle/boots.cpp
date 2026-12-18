// The boots on the d-pad. The game gives the d-pad no work while Link walks about (the maintainer,
// 2026-12-18). It takes the item buttons in one routine of the player (USA Rev 1, code.elf read with
// llvm-objdump on 2026-12-18; addresses, never bytes):
//   0x0034CC78  the routine. It returns early wherever the game takes no item: a cutscene, a text,
//               a scene change, an action that cannot be left
//   0x0034D158  its loop over the buttons B, Y, X, I, II and the ocarina; r4 the index, 6 when none
//               is newly pressed
//   0x0034D1F4  `bl 0x002C3970`, the item of button r4: the hook. r6 is the player, r11 the play
//               state, and [[r6 + 0x29C8] + 4] the buttons newly pressed, the d-pad's among them
//               with the bits of HID's PAD word
//   0x0034D688  the use of an item: r0 the play state, r1 the player, r2 the item. 69 puts the Iron
//               Boots on and 70 the Hover Boots, or takes them off when they are worn: what a press
//               of slot I does when the boots are in it
// So when no item button is pressed, the hook hands one of the two items to that same function, and
// then goes on as without a press. Sound, the boots' look and the rules are the game's.
//
// The game greys a slot out where its item cannot be used (0x00475D5C). Its last rule, at 0x00476C24,
// frees a slot with boots again whatever the rules before it said, unless a bit of the player's two
// state words is set: the same four bits are asked here, so that the d-pad works where a slot would.
//
// The save block: +4 Link's age (0 adult; tools/scene-sweep.py), and the items owned from +0x8C,
// the boots at places 24 and 25, seen in the maintainer's 100 % save.
// ASSUMPTION: a game without the boots has another value (the 0xFF of an empty place) there; wrong
// if the d-pad puts boots on that the gear screen does not show.
#include "boots.h"

#include <stdio.h>
#include <stdlib.h>

#include "../shared/boundary.h"
#include "ipc.h"

namespace {
constexpr uint32_t kRight = 1u << 4, kLeft = 1u << 5;   // "PAD State" (HID Shared Memory - 3dbrew)
constexpr uint32_t kAge = 0x4, kOwned = 0x8C;           // in the save block
constexpr uint32_t kPlace[2] = {24, 25};                // in the owned items: iron, hover
constexpr uint8_t kItem[2] = {69, 70};
constexpr uint32_t kState1 = 0x1710, kState2 = 0x1714;  // in the player
constexpr uint32_t kBars1 = 0x00A02000, kBars2 = 0x00040000;

uint32_t g_word = 0;    // --boots
uint32_t g_save = 0;

uint32_t word_at(uint32_t at) { return *reinterpret_cast<const uint32_t*>(uintptr_t(at)); }
uint8_t byte_at(uint32_t at) { return *reinterpret_cast<const uint8_t*>(uintptr_t(at)); }
}  // namespace

bool boots_set(const char* text, const char** why) {
  char* end = nullptr;
  const unsigned long v = text[0] >= '0' && text[0] <= '9' ? strtoul(text, &end, 10) : ~0ul;
  if (end == nullptr || *end != '\0' || v > 0xFFFFFFFFul || !boundary::boots_ok(uint32_t(v))) {
    *why = "not a word of the d-pad's boots (runtime/shared/boundary.h boots_word)";
    return false;
  }
  g_word = uint32_t(v);
  return true;
}

void boots_title(uint32_t save_block) { g_save = save_block; }

void boots_press(GuestCpu* cpu) {
  const uint32_t pressed = cpu->r[2], player = cpu->r[6];
  cpu->r[2] = 0;
  const uint32_t word = capture_boots(g_word);
  const uint32_t boots = (pressed & kLeft) != 0 ? word & 3u : 0u;
  const uint32_t which = boots != 0 ? boots : (pressed & kRight) != 0 ? word >> 4 & 3u : 0u;
  if (which == 0 || which > 2) return;
  const uint8_t item = kItem[which - 1];
  if (word_at(g_save + kAge) != 0 || byte_at(g_save + kOwned + kPlace[which - 1]) != item) return;
  if ((word_at(player + kState1) & kBars1) != 0 || (word_at(player + kState2) & kBars2) != 0) return;
  cpu->r[2] = item;
}
