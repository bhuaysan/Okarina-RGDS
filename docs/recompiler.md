# Recompiler notes

## CFG recovery — `romtool cfg`

`romtool cfg <rom.cci> --out DIR` writes `DIR/code.cfg.json`: the blocks `recomp/` will
emit one C function per. It walks the executable segment only (`.text` from the exheader's
Code Set Info), never `.rodata`, which is read-only for this reason.

Node: `{vaddr, size, instructions, terminator}` (`fallthrough | cond-branch | branch |
return | unresolved`). Edge: `{from, to, kind}` (`fallthrough | branch | call`).

`seeds.source` states the seed set used: `prologues+image-base` when the ARM prologues
from `romtool elf` exist in `.text`, else `image-base` — the exheader carries extents, not
an entry point. Thumb seeds are counted and skipped (`thumb_seeds_skipped`).

## What `unresolved` obliges

`BX Rm`, `BLX Rm`, `LDR pc,[…]`, `LDM Rn,{…,pc}` with `Rn != sp`, and any other `pc` write
the decoder cannot resolve get no edge: the block ends `unresolved` and `{vaddr, reason}`
is appended; a target outside `.text` gets no edge either. `BX lr`, `MOV pc, lr` and
`POP {…, pc}` are decodes, not guesses, so they are `return`. Each entry in that array is
what `PLAN.md` §4.2 calls "the human-curated part of every recompiler": resolve it into the
checked-in fixups list, or leave the block unemitted — never pick a target by heuristic.

## ISA coverage: `recomp/isa.{h,cpp}`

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
| VFPv2 data-processing | absent | A7 |

The `absent` rows are known gaps, and the decoder says so per word. Over the decoded
image's CFG-reachable `.text` words, refusals follow the code — VFP first, then halfword
and signed loads, then block transfers — and **no** word lands in `unallocated`, so no
garbage bucket is absorbing real code.

Thumb-1 decoding is `recomp/thumb.{h,cpp}`: the ARM slice's `decode()` shape and `Status`,
its own `TForm` because `Form` is the ARM table, and no second halfword is ever consumed — a
first halfword in `0xE800`–`0xFFFF` starts a Thumb-2 encoding (A6.1) and is refused by name.
Interworking is decided by bit 0 of a `BX`/`BLX` target: this decodes `BX`/`BLX`, not the
interworking *policy* — which state a block continues in is the CFG's.
