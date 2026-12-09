@ A synthetic image for --lever 8 (kLeverPanel, runtime/guest/main.cpp panel_patch): hand-written
@ ARMv6K, nothing ROM-derived. It carries the instruction panel_patch looks for,
@ `vstr s0, [r5, #20]` (ARM ARM A8.8.414 VSTR), at the three addresses the lever changes, each
@ followed by a branch back, and reaches each with a plain branch (lr dead, as at the game's sites).
@ Around each site it keeps a snapshot of r0-r12, sp, s0-s31, the CPSR and the FPSCR and checks
@ that all of them come back intact (entry.s's rule, applied to the stub the lever adds: every
@ register but lr). It then reports what the site stored at r5 + 20 for s0 = 5.0:
@ "panel: site <k> y" (5.0, no lever) or "panel: site <k> 0.8y" (4.0 = 5.0 * 0.8f rounded,
@ the lever), and that the words at r5 + 16 and r5 + 24 are untouched. tests/guest/run.sh runs it
@ without and with --lever 8.
@ The FPSCR starts with N and C, FZ and DN (what the real game sets) and IXC already set: the
@ stub's multiply is inexact, as is the game's own divide just before each site.
    .syntax unified
    .arch armv6k
    .fpu vfpv2
    .arm
    .text
    .globl _start
_start:
    sub   sp, sp, #512                 @ [sp, #0] the matrix (r5), #64 before, #256 after
    mov   r10, #0                      @ r10: the site's number (0, 1, 2)
next_site:
    @ the matrix: 16 marked words
    ldr   r0, =0x5A5A0000
    mov   r1, #0
fill:
    orr   r2, r0, r1
    str   r2, [sp, r1, lsl #2]
    add   r1, r1, #1
    cmp   r1, #16
    blt   fill
    @ every VFP register a different value, s0 = 5.0
    ldr   r0, =vtab
    vldmia r0, {s0-s31}
    ldr   r0, =0xA3000010              @ N, C, DN, FZ, IXC
    vmsr  fpscr, r0
    mov   r5, sp
    ldr   r0, =0x10101010
    ldr   r1, =0x11111111
    ldr   r2, =0x22222222
    ldr   r3, =0x33333333
    ldr   r4, =0x44444444
    ldr   r6, =0x66666666
    ldr   r7, =0x77777777
    ldr   r8, =0x88888888
    ldr   r9, =0x99999999
    ldr   r11, =0xBBBBBBBB
    ldr   r12, =0xCCCCCCCC
    cmn   r2, r2                       @ N=0 Z=0 C=0 V=1
    add   lr, sp, #64                  @ the snapshot before (lr is free: the site's bl clobbers it)
    stmia lr!, {r0-r12}
    vstmia lr!, {s0-s31}
    mrs   r12, apsr
    str   r12, [lr], #4
    vmrs  r12, fpscr
    str   r12, [lr], #4
    str   sp, [lr], #4
    ldr   r12, [sp, #64 + 48]          @ r12 back (a load leaves the flags)
    cmp   r10, #1                      @ the flags are set again below, after the choice
    beq   go1
    bgt   go2
    cmn   r2, r2
    b     site0
go1:
    cmn   r2, r2
    b     site1
go2:
    cmn   r2, r2
    b     site2
back:
    add   lr, sp, #256                 @ the snapshot after
    stmia lr!, {r0-r12}
    vstmia lr!, {s0-s31}
    mrs   r12, apsr
    str   r12, [lr], #4
    vmrs  r12, fpscr
    str   r12, [lr], #4
    str   sp, [lr], #4
    @ before and after: 13 + 32 + 3 words, all the same
    add   r0, sp, #64
    add   r1, sp, #256
    mov   r2, #48
same:
    ldr   r3, [r0], #4
    ldr   r4, [r1], #4
    cmp   r3, r4
    bne   fail_regs
    subs  r2, r2, #1
    bne   same
    @ the words beside the store are untouched
    ldr   r0, [sp, #16]
    ldr   r1, =0x5A5A0004
    cmp   r0, r1
    bne   fail_matrix
    ldr   r0, [sp, #24]
    ldr   r1, =0x5A5A0006
    cmp   r0, r1
    bne   fail_matrix
    @ what the site stored: r0 = the message's address, r1 = its length
    ldr   r0, [sp, #20]
    ldr   r1, =0x40A00000              @ 5.0f
    cmp   r0, r1
    ldreq r0, =msgs_y
    moveq r1, #15                      @ "panel: site k y"
    beq   say
    ldr   r1, =0x40800000              @ 4.0f
    cmp   r0, r1
    bne   fail_matrix
    ldr   r0, =msgs_08y
    mov   r1, #18                      @ "panel: site k 0.8y"
say:
    mla   r0, r10, r1, r0              @ the site's message of the three
    bl    report
    add   r10, r10, #1
    cmp   r10, #3
    blt   next_site
    svc   0x03
fail_regs:
    ldr   r0, =msg_regs
    mov   r1, #30                      @ length of msg_regs
    bl    report
    svc   0x03
fail_matrix:
    ldr   r0, =msg_matrix
    mov   r1, #22                      @ length of msg_matrix
    bl    report
    svc   0x03
report:                                @ a wrapper shaped like the SDK's: svc N; bx lr
    svc   0x3D
    bx    lr
    .balign 4
vtab:
    .float 5.0, 1.5, 2.5, 3.5, 4.5, 6.5, 7.5, 8.5
    .float 9.5, 10.5, 11.5, 12.5, 13.5, 14.5, 15.5, 16.5
    .float 17.5, 18.5, 19.5, 20.5, 21.5, 22.5, 23.5, 24.5
    .float 25.5, 26.5, 27.5, 28.5, 29.5, 30.5, 31.5, 32.5
msgs_y:     .ascii "panel: site 0 ypanel: site 1 ypanel: site 2 y"
msgs_08y:   .ascii "panel: site 0 0.8ypanel: site 1 0.8ypanel: site 2 0.8y"
msg_regs:   .ascii "panel: FAIL a register changed"
msg_matrix: .ascii "panel: FAIL the matrix"
    .balign 4
    .ltorg
@ The three sites at USA Rev 1's panel_patch addresses plus PANEL_SHIFT (the image's .text starts at
@ 0x00100000): tests/guest/build.sh assembles it with 0 (panel.elf) and with the EUR and JPN rows'
@ shifts, +32 and -40 (panel-eur.elf, panel-jpn.elf; runtime/guest/title.cpp).
    .ifndef PANEL_SHIFT
    .set PANEL_SHIFT, 0
    .endif
    .org 0x00478F30 + PANEL_SHIFT - 0x00100000
site0:
    vstr  s0, [r5, #20]
    b     back
    .org 0x00478FD8 + PANEL_SHIFT - 0x00100000
site1:
    vstr  s0, [r5, #20]
    b     back
    .org 0x0047905C + PANEL_SHIFT - 0x00100000
site2:
    vstr  s0, [r5, #20]
    b     back
