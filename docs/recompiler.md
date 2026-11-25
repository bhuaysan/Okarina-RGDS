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
