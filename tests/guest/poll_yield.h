// A copy of the game's movie-thread poll loop's back-edge (runtime/guest/main.cpp poll_patch):
// poll_loop(word) counts its passes in word[1], reads word[0] and branches back from 0x00494BE4 to
// 0x004946D8 with `bhi` while it is above 1. Linked by tests/guest/build.sh with the section .pollsite at 0x004946D8 (for the
// programs whose name has "poll_yield"); the loader then finds its branch word and patches it.
// Our own code: the count, an ldr, a branch, zero fill, a cmp and the bhi (0x8AFFFEBB) at the
// same address.
#ifndef TESTS_GUEST_POLL_YIELD_H
#define TESTS_GUEST_POLL_YIELD_H
#include <stdint.h>

void poll_loop(volatile uint32_t* word);
static volatile uint32_t poll_word[2];   // the word polled, the passes

__asm__(
    ".section .pollsite, \"ax\"\n"
    ".global poll_loop\n"
    ".type poll_loop, %function\n"
    "poll_loop:\n"                       // 0x004946D8
    "  ldr r1, [r0, #4]\n"
    "  add r1, r1, #1\n"
    "  str r1, [r0, #4]\n"
    "  ldr r1, [r0]\n"
    "  b 1f\n"
    "  .space 0x494BE0 - 0x4946D8 - 20\n"
    "1:\n"
    "  cmp r1, #1\n"                     // 0x00494BE0
    "  bhi poll_loop\n"                  // 0x00494BE4
    "  bx lr\n"
    ".text\n");
#endif  // TESTS_GUEST_POLL_YIELD_H
