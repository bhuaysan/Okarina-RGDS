# Recompiler notes — FROZEN

**This work is frozen as of 2026-11-25.** The game's code is executed natively instead of
being recompiled (`ROADMAP.md` decision D8, `docs/guest-process.md`). `recomp/` and
`romtool cfg` stay in the tree as the fallback named in D8's reversal trigger and because
block recovery is useful for analysis. Do not extend them, and do not take tasks from this
file. Everything below is the state at the freeze.

## CFG recovery — `romtool cfg`

`romtool cfg <rom.cci> --out DIR` writes `DIR/code.cfg.json`: the blocks `recomp/` will
emit one C function per. It walks the executable segment only (`.text` from the exheader's
Code Set Info), never `.rodata`, which is read-only for this reason.

Node: `{vaddr, size, instructions, terminator}` (`fallthrough | cond-branch | branch |
return | unresolved`). Edge: `{from, to, kind}` (`fallthrough | branch | call`).

`seeds.source` states the seed set used: `prologues+image-base` when the ARM prologues
from `romtool elf` exist in `.text`, else `image-base` — the exheader carries extents, not
an entry point. Thumb seeds are counted and skipped (`thumb_seeds_skipped`).

## Which encodings end a block

Every word below is a decoded fact, not a heuristic: the terminator is what the encoding
says, and a target is written only when the instruction contains it.

| Encoding | ARM ARM | Terminator | Edge |
| --- | --- | --- | --- |
| `B`, `B<cond>`, `BL` | A8.8.18, A8.8.25 | `branch` / `cond-branch` | `branch`; `call` for `BL` |
| `BX lr` | A8.8.26 | `return` | none ‡ |
| `BX Rm`, `Rm != lr` | A8.8.26 | `unresolved` `bx-rm` | none ‡ |
| `BLX Rm` | A8.8.28 | `unresolved` `blx-rm` | `fallthrough` — a call comes back |
| `BLX <immediate>`, H (bit 24) == 0 | A8.8.27 | `branch` | `call` to the decoded target, `fallthrough` |
| `BLX <immediate>`, H == 1 | A8.8.27 | `unresolved` `blx-thumb` | `fallthrough` — a call comes back |
| `LDR pc, [...]` | A8.8.66, A8.8.67 | `unresolved` `ldr-pc` | none ‡ |
| `LDM Rn, {..., pc}`, `Rn == sp` | A5.5 | `return` | none ‡ |
| `LDM Rn, {..., pc}`, `Rn != sp` | A5.5 | `unresolved` `ldm-pc` | none ‡ |
| `MOV pc, lr` | A8.8.105 | `return` | none ‡ |
| other data-processing writing `pc` | A5.2.1 | `unresolved` `dp-pc` | none ‡ |
| `PLD` / `PLI` | A8.8.89, A8.8.90 | none — the block continues | none |

‡ **Unless the instruction is conditional.** With `cond != 1110` the instruction is skipped
when its condition fails (A8.3), so the block keeps its terminator and gains a `fallthrough`
edge to the next word. This is how the compiler writes an early return (`BXEQ lr`,
`POPNE {…, pc}`) and a switch (`LDRLS pc, [pc, Rm, LSL #2]` or `ADDLS pc, pc, Rm, LSL #2`,
followed by the branch to the default case). A terminator of `return` or `unresolved`
therefore does **not** mean "no successor": the edge list is the authority. Before this
rule the walk dropped that edge — and the one after every indirect call — and the code
behind it was reachable only by luck.

A word with `cond == 1111` that happens to carry the `BX`/`BLX Rm` bit pattern is not one
of them: it belongs to the unconditional space below.

The `cond == 1111` space is classified before the load/store and data-processing tests,
because it reuses their encoding columns: `BLX <immediate>` is an unconditional encoding, and
`PLD`/`PLI` are a prefetch hint that writes no register, so reporting either of them as a
conditional load, or as a jump, is a guess in one direction or the other. H (bit 24) of
`BLX <immediate>` is bit 1 of the target and the interworking state; Thumb blocks are not
decoded here, so an H == 1 call gets no edge rather than an ARM block start that is not one.

Absent, and therefore *not* a block end: `SRS`, `RFE`, `CPS`, `SETEND`, NEON, the unallocated
words of the unconditional space, and every Thumb terminator (this walk is ARM-only, and
Thumb prologue seeds are skipped rather than misread). A block runs through those, so a graph
is complete only where it says `unresolved` — the absent forms are a gap in coverage, not a
claim of straight-line code. `recomp::decode` still refuses `BLX <immediate>` and `PLD` by
name (the `absent` row of the table below), so the CFG names a call the ISA slice cannot yet
emit: coverage here is deliberately ahead of the emitter, not behind it.

## What `unresolved` obliges

Each entry is a block end whose target the decoder cannot resolve, so it gets no edge *to
that target* and `{vaddr, reason}` is appended (it may still fall through, per ‡ above); a
decoded target outside `.text` gets no edge either. Every
entry is what `PLAN.md` section 4.2 calls "the human-curated part of every recompiler":
resolve it into the checked-in fixups list, or leave the block unemitted — never pick a
target by heuristic.

## ISA coverage: `recomp/isa.{h,cpp}`, `thumb.{h,cpp}`, `vfp.{h,cpp}`

`recomp::decode(uint32_t word, Decoded* out)` returns `ok | unsupported | unallocated`
plus, when not `ok`, a reason: the form when the encoding is real, the table that leaves
it undefined when it is not. A caller must handle the status — a word this build cannot
decode is refused, never guessed, because a plausible misdecode propagates. Sections are
DDI 0406C; a row changes when a form *and* its fixtures (`recomp/decode_test.cpp`) land.

| Form | Status | ARM ARM |
| --- | --- | --- |
| Data-processing (register), immediate shift | done | A5.2.1 Table A5-3, A8.8.7 / A8.8.105 / A8.8.224 |
| Data-processing (immediate), modified constant | done | A5.2.3 Table A5-5, A5.2.4, A8.8.37 |
| `B` / `BL` | done | A5.5 Table A5-21, A8.8.18, A8.8.25 A1 |
| `BX` | done | A5.2.12 Table A5-14, A8.8.27 |
| `LDR` / `STR` / `LDRB` / `STRB`, immediate offset (incl. `LDR` literal) | done | A5.3 Table A5-15, A8.8.64 / A8.8.205 |
| Data-processing (register-shifted register) | absent | A5.2.2 |
| `LDR`/`STR` (register); `LDRT`/`STRT`: unprivileged | absent | A5.3, Table A5-15, A8.8.67 |
| Extra load/store: `LDRH`/`STRH`/`LDRSB`/`LDRSH`/`LDRD`/`STRD` | absent | A5.2.8, A5.2.9 |
| Multiply, swap, exclusive access, halfword multiply | absent | A5.2.5, A5.2.10, Table A5-2 |
| `MRS`/`MSR`/`CLZ`/`BKPT`/`BXJ`; `MSR` (immediate) and hints; `MOVW`/`MOVT` (v6T2) | absent | A5.2.11, A5.2.12, Table A5-2 |
| Block data transfer: `LDM`/`STM`/`PUSH`/`POP` | absent | A5.5 |
| Media instructions (parallel add/sub, extend) | absent | A5.4 |
| Coprocessor instructions and `SVC` (incl. VFP access) | absent | A5.6 |
| Unconditional space: `BLX` (immediate), `PLD`, `SRS`/`RFE`, NEON | absent | A5.7 Table A5-23 |
| Thumb-1 shifts, `ADD`/`SUB`, `MOV`/`CMP`/`ADD`/`SUB` immediate, `TST`/`CMP`/`CMN` | done | A6.2.1–A6.2.4 |
| Thumb-1 high-register `ADD`/`CMP`/`MOV`, `BX`/`BLX`; `LDR`/`STR`/`LDRB`/`STRB`, `LDR` literal | done | A6.2.5–A6.2.7, A6.2.9 |
| Thumb-1 `PUSH`/`POP`, `B`, `B<cond>` (`UDF` refused as undefined, `SVC` named) | done | A6.2.14–A6.2.16 |
| Thumb-1 other A6.2.4 ALU rows; `LDRH`/`STRH`/`LDRSB`/`LDRSH`; SP-relative; load address; add-SP; `LDMIA`/`STMIA`; `SVC`; ARMv7 hints/`IT`/`CBZ` | absent | A6.2.4–A6.2.13 |
| Thumb-2: every 32-bit encoding, incl. `BL`/`BLX` suffix, `B.W` | refused by name | A6.1 |
| VFPv2 single `VADD`/`VSUB`/`VMUL`/`VDIV`, `VMOV` (register), `VCMP`/`VCMPE` in both encodings and both `E` values | done | A7.5 Table A7-16, A8.8.304 |
| `VMOV` (immediate): VFPv3/ARMv7 only, decoded anyway | done | A7.5, A8.8.340, A2.7.5 |
| VFPv2 `VLDR`/`VSTR`, single register, `sz` = 0 (`bit 24 = 1`, `W` = 0); `VMRS`/`VMSR` with `bits[7:5] = 000` and `bits[3:0] = 0000` | done | A7.6 Table A7-19, A8.8.349, B9.3.21 |
| VFPv2 `VMLA`/`VNMLS`/`VFMA`/`VFNSM`, `VNMUL`, unary, `VMOV` core ↔ single, 64-bit `VMOV` core ↔ doubleword | refused by name | A7.5, A8.8.344, A7.9 |
| VFPv2 `VLDM`/`VSTM`/`VPUSH`/`VPOP` (`bit 24 = 0, bit 23 = 1`, or `bit 24 = 1` with `W = 1`); `SVC`; the rows A7.6 Table A7-19 leaves UNDEFINED; the words whose fixed `(0)` bits are set | refused by name | A7.6 Table A7-19, A5.6, A5.1.2 |
| VFPv2 double precision (`sz` = 1); NEON | refused by name | A7.5, cp11, A5.7 |

The `absent` rows are known gaps, and the decoder says so per word. Over the decoded
image's CFG-reachable `.text` words, refusals follow the code — VFP first, then halfword
and signed loads, then block transfers — and **no** word lands in `unallocated`, so no
garbage bucket is absorbing real code.

Thumb-1 decoding is `recomp/thumb.{h,cpp}`: the ARM slice's `decode()` shape and `Status`,
its own `TForm` because `Form` is the ARM table, and no second halfword is ever consumed — a
first halfword in `0xE800`–`0xFFFF` starts a Thumb-2 encoding (A6.1) and is refused by name.
Interworking is decided by bit 0 of a `BX`/`BLX` target: this decodes `BX`/`BLX`, not the
interworking *policy* — which state a block continues in is the CFG's.

VFPv2 decoding is `recomp/vfp.{h,cpp}`: decode only, with no evaluation, no rounding mode and no
FPSCR state — AGENTS.md §2 owns that. `recomp::decode` still refuses every coprocessor word, so
nothing is wired yet: a `done` row says a form is decodable, not that a block uses it. A2.7.5's
`VFPExpandImm` turns `VMOV`'s imm8 into the constant, and the register split (`s = field << 1 |
high`, not `s = field`) was settled on two decoders — review 018 lists what that missed.

Three bits decide whether a word is the instruction the decoder would name it, and each has a
fixture in both directions (review 023). A7.6's Table A7-19 keys this whole space on
bits[24:20], so **bit 24 = 1 and `W` = 0 is the single register form**: bit 24 = 0 with
bit 23 = 1 is `VLDM`/`VSTM`, a register list with its own count and base-update rule, refused by
name rather than decoded as `VLDR` with a pre-decrement this slice does not model; bit 24 = 0
with bit 23 = 0 is the 64-bit core transfer (A7.9) at `0010x` and UNDEFINED otherwise. `sz`
(bit 8) separates single from double, and double stays refused. On a compare, A8.8.304 makes
**`E` (bit 7) a free field** — 0 is `VCMP`, 1 is `VCMPE` — so it is decoded, not required; the
fixed bit in the `#0.0` row is bit 5, and `bits[3:0]` must be zero. On a transfer, A8.8.349 and
A8.8.350 fix `bits[7:5] = 000` and `bits[3:0] = 0000`; Table A7-22 has no bit-7 column, and bit 7
is `N`, the last bit of the single register number, on the core ↔ single row next to it
(A8.8.344, `n = UInt(Vn:N)`) — so the same bit is a register there and a fault here, and a
decoder that fixes it globally is wrong in one of the two. `bits[19:16]` names the system
register that B9.3.21 encodes (0 = `FPSID`, 1 = `FPSCR`, 6/7 = `MVFR1`/`MVFR0`, 8 = `FPEXC`;
001x/010x UNPREDICTABLE), which is recorded rather than pinned to 1.

The name of a refusal carries a category. A bit the encoding diagram marks `(0)` is
**UNPREDICTABLE** when it is set (A5.1.2), not UNDEFINED, and only a word no row of the table
matches is UNDEFINED (A7.8). The messages say which, and the fixtures annotate which, because
"refused" without the category is what let three of these be described as the other one.

`set_flags` is `SetFlags::unset | yes | no`, and `unset` is a decode failure, not a synonym for
`no`: A6.2.1–A6.2.4 have no S bit, so every opcode in those four forms writes NZCV (`MOVS`
included); A6.2.5's `CMP` does and its `ADD`/`MOV` do not; loads, stores, push/pop and branches
never do. The test holds the decoder to that rule on its own output, and `--self-check` proves the
"every form has a row" check fails when a form is added without one.
