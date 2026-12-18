// A synthetic image for --boots (runtime/guest/main.cpp boots_patch, runtime/hle/boots.cpp), nothing
// ROM-derived: the words boots_patch checks at the USA row's item call, a player, its buttons and a
// save block, and a use of an item that only notes what it was given. It presses the d-pad and looks:
//   - left uses the Iron Boots (69) and right the Hover Boots (70), with the play state and the player,
//     and the game then gets "no item" for the press
//   - an item button newly pressed, or no d-pad press, goes the game's own way
//   - none while a bit of the player's state bars it, for a child, or without the boots
// tests/guest/run.sh runs it as the USA row without --boots, with 33 (iron left, hover right) and with
// 2 (hover left, right off); it says which it sees, then PASS.
#include "guest_test.h"

typedef uint32_t u32;

u32 button(u32 index);   // the routine from its item call on; the answer is the item the game goes on with
__asm__(
    ".section .pollsite, \"awx\"\n"   // poll_patch's word, or the USA row is refused
    "  .word 0x8AFFFEBB\n"
    ".section .itemcall, \"awx\"\n"   // 0x0034D1EC: the call at +8, the use's at +0xE8
    "itemcall:\n"
    "  mov r1, r4\n"
    "  mov r0, r11\n"
    "  bl item_of\n"
    "  cmp r0, #254\n"
    "  pop {r4, r5, r6, r7, r8, r9, r10, r11, pc}\n"
    "  .org 0xe0\n"
    "  mov r1, r6\n"
    "  mov r0, r11\n"
    "  bl use_item\n"
    "  bkpt #0\n"
    ".text\n"
    ".globl button\n"
    "button:\n"
    "  push {r4, r5, r6, r7, r8, r9, r10, r11, lr}\n"
    "  mov r4, r0\n"
    "  ldr r6, =player\n"
    "  ldr r11, =play\n"
    "  ldr r12, =itemcall\n"
    "  bx r12\n"
    ".ltorg\n");

unsigned char save[0x100] __attribute__((section(".saveblock"), used, aligned(4)));
u32 player[0x3000 / 4], play[4], keys[2];   // keys: held, newly pressed
u32 asked, used, use_play, use_player;

u32 item_of(u32 p, u32 index) {
  asked = p == (u32)play ? index : 99;
  return index == 6 ? 255 : 10 + index;
}
void use_item(u32 p, u32 who, u32 item) { use_play = p, use_player = who, used = item; }

// The item used for `pressed`, 0 none, with the game's own answer checked.
static u32 press(u32 pressed, u32 index) {
  keys[1] = pressed;
  asked = 77, used = 0, use_play = 0, use_player = 0;
  const u32 item = button(index);
  CHECK(item == (index == 6 ? 255 : 10 + index));
  CHECK(used == 0 ? asked == index : asked == 77 && use_play == (u32)play && use_player == (u32)player);
  return used;
}

enum { RIGHT = 1 << 4, LEFT = 1 << 5, UP = 1 << 6, A = 1 };

void test_main(void) {
  player[0x29C8 / 4] = (u32)keys;
  save[0x8C + 24] = 69, save[0x8C + 25] = 70;
  const u32 left = press(LEFT, 6), right = press(RIGHT, 6);
  t_print(left == 69 && right == 70 ? "boots: iron left, hover right"
          : left == 70 && right == 0 ? "boots: hover left, right off"
          : left == 0 && right == 0  ? "boots: none" : "boots: WRONG");
  CHECK(press(0, 6) == 0 && press(UP | A, 6) == 0);
  CHECK(press(LEFT | A, 6) == left);
  for (u32 i = 0; i < 6; ++i) CHECK(press(LEFT, i) == 0);
  static const u32 bar1[] = {1u << 13, 1u << 21, 1u << 23};
  for (u32 i = 0; i < 3; ++i) {
    player[0x1710 / 4] = bar1[i];
    CHECK(press(LEFT, 6) == 0);
  }
  player[0x1710 / 4] = ~0x00A02000u;
  CHECK(press(LEFT, 6) == left);
  player[0x1710 / 4] = 0;
  player[0x1714 / 4] = 1u << 18;
  CHECK(press(LEFT, 6) == 0);
  player[0x1714 / 4] = 0;
  save[4] = 1;                                     // a child
  CHECK(press(LEFT, 6) == 0 && press(RIGHT, 6) == 0);
  save[4] = 0;
  save[0x8C + 24] = save[0x8C + 25] = 0xFF;        // not found yet
  CHECK(press(LEFT, 6) == 0 && press(RIGHT, 6) == 0);
  PASS("boots");
}
