@ A guest that never ends and asks for nothing (round 133): tests/tools/pty-intr.py runs it
@ under tools/run-guest.sh to see that a tty's ^C or hangup ends the guest, and that the time
@ limit still does. Hand-written, nothing ROM-derived.
    .syntax unified
    .arch armv6k
    .arm
    .text
    .globl _start
_start:
    b     _start
