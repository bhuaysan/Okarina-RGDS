# The `--capture` recording — format, version 1

What the guest writes with `--capture DIR` (card `docs/overnight/058-a-capture.md`, `ROADMAP.md`
D13): per frame, everything the game hands to the GPU, so that `pica-replay` can render the
frames headless on the host. A frame record is also the unit that one frame slot of the
boundary carries (D17, `docs/spikes/S11-frame-handover.md`): it holds its own size and the
number of its records; from the frames before it, a reader needs only the memory their `MEMORY`
records built (below).

The recording is written by `runtime/hle/capture.cpp` and read by `tests/capture-check.py`
(card `058-b`), which checks the rules below.

A recording holds the game's own command lists and memory, so one of the real program is
ROM-derived: it stays under `build/` and is never committed (`AGENTS.md` §1).

## Conventions

- Every number is little-endian (guest and host are both little-endian, `AGENTS.md` §1).
- Sizes are in bytes. Every record starts on a 4-byte boundary and its size is a multiple of 4.
- Addresses are guest virtual addresses as the game uses them: VRAM at `0x1F000000`
  (`0x600000` bytes), the linear heap from `0x14000000` (`docs/reference/Memory layout -
  3dbrew.html`). The GPU's own registers hold physical addresses; turning one into a virtual
  address is the reader's job (same page: VRAM is physical `0x18000000`, the linear heap is
  FCRAM from physical `0x20000000`).
- **Frame `n`** is the work done after the `n`th VBlank pair and before the next one (the
  guest's frame, ledger A69); frame 0 is everything before the first pair. The game submits on
  every second frame (A87), so every other frame record of the real program holds only its
  framebuffer info.

## The directory

| File | Content |
| --- | --- |
| `capture.bin` | a 16-byte header, then one frame record per frame, frames 0, 1, 2, … in order |
| `index.bin` | a 16-byte header, then one 16-byte entry per frame record, in the same order |

Both are created (or truncated) when the game starts; the directory is made if it is missing
(one level). A frame record and then its index entry are written, and both files flushed, when
the frame ends: at the next VBlank pair, or when the process exits (`ExitProcess`, a `STOP`,
`END`). A run that is killed (the runner's time limit) leaves whole frames only in the index;
bytes in `capture.bin` after the last indexed frame are an incomplete frame and are ignored.

### `capture.bin` header

| Offset | Type | Value |
| --- | --- | --- |
| `0x0` | 8 bytes | `"PICACAP\0"` |
| `0x8` | u32 | format version: `1` |
| `0xC` | u32 | offset of the first frame record: `16` |

### `index.bin` header and entries

| Offset | Type | Value |
| --- | --- | --- |
| `0x0` | 8 bytes | `"PICAIDX\0"` |
| `0x8` | u32 | format version: `1` |
| `0xC` | u32 | bytes per entry: `16` |

Entry `k` (at `16 + 16 * k`): u32 frame number (`k`), u32 size of the frame record, u64 offset
of the frame record in `capture.bin`. A reader seeks to frame `k` through entry `k`; the frames
are contiguous, so the offset of entry `k + 1` is entry `k`'s offset plus its size.

A recording made by a guest loaded from a savestate (round 185, `docs/savestate.md`) starts at
the state's frame `N`: entry `k` names frame `N + k`, and its frame records are those of the run
that was never stopped from frame `N` on, byte for byte. Nothing before frame `N` is in it, so a
replay must start from the renderer's part of that state (`pica-replay digest <dir> --load
<renderer.bin>`); `pica-replay replay` and `tests/capture-check.py` read recordings from frame 0
only and refuse one that starts later (entry 0 names another frame).

## Frame record

| Offset | Type | Value |
| --- | --- | --- |
| `0x0` | u32 | `0x4D415246` (`"FRAM"`) |
| `0x4` | u32 | frame number |
| `0x8` | u32 | size of the whole frame record, this header included |
| `0xC` | u32 | number of records that follow |

Then the records, in the order the events happened. The **last record is always an `FBINFO`**:
the framebuffer info as it was when the frame ended.

## Records

Every record starts with u32 type and u32 size (the whole record, this 8-byte header
included). A reader must refuse a type it does not know.

| Type | Name | Payload after the 8-byte header | Written when |
| --- | --- | --- | --- |
| 1 | `GX` | the 8 u32 words of the GX command queue entry, exactly as the game wrote them (32 bytes) | gsp::Gpu `TriggerCmdReqQueue` is about to run the command: every accepted GX command, in the order they run |
| 2 | `LIST` | u32 address, u32 size, then `size` bytes: the command list | `ProcessCommandList` (GX 1), directly after its `GX` record |
| 3 | `MEMORY` | u32 address, u32 size, then `size` bytes, then zero bytes up to a multiple of 4 | memory the GPU sees from now on (below) |
| 4 | `FBINFO` | `0x80` bytes: client 0's framebuffer info at GSP shared memory `+0x200` (top screen, `0x40` bytes) and `+0x240` (bottom screen, `0x40` bytes), as raw bytes | after each `DisplayTransfer` (GX 3) and `TextureCopy` (GX 4), and as the last record of every frame; all zero while the game has not mapped GSP's shared memory |

A `GX` record is followed by the records it causes, before any other:

| GX command (`word 0 & 0xFF`, `docs/reference/GSP Shared Memory - 3dbrew.html`) | Followed by |
| --- | --- |
| 0 RequestDMA | one `MEMORY`: the destination address and the bytes that were copied there |
| 1 ProcessCommandList | one `LIST`: word 1 the address, word 2 the size, and the words of the list at that moment |
| 3 DisplayTransfer | one `FBINFO`: what GSP loads "once the GPU finishes processing GX commands 3 or 4" (GSP Shared Memory, Framebuffer Info) |
| 4 TextureCopy | one `FBINFO`, as for 3 |
| 5 FlushCacheRegions | one `MEMORY` per buffer, in order, up to the first size of 0 |

Before the `GX` record of every command except FlushCacheRegions (5) — the commands that read
memory — come the `MEMORY` records of the linear-heap bytes that changed since they were last
recorded (below), so the `GX` record of a RequestDMA, ProcessCommandList or DisplayTransfer may
be preceded by `MEMORY` records that no command causes. A reader that applies every `MEMORY`
record in order needs nothing else from this; the record and its layout are those of the table.

`MemoryFill` (2) ends the run with a guest `STOP` today (`runtime/hle/ipc_gsp.cpp`); a `GX`
record of it will be followed by whatever its card defines, with a version bump if a reader of
version 1 could misread it. (`TextureCopy`'s `FBINFO` needed none: a reader that did not know
GX 4 stopped at its `GX` record.) Outside the GX queue, gsp::Gpu `FlushDataCache` writes one
`MEMORY` record for its buffer.

What the GX words mean is not repeated here: the reader takes them from the saved GSP Shared
Memory page, as the guest does. The `LIST` words are the PICA200 command stream
(`docs/reference/GPU_Internal Registers - 3dbrew.html`); the guest does not parse them.

## The memory a replay starts from, and why it is complete

A replay keeps its own image of VRAM and the linear heap, **all zeros at the start** (VRAM is
mapped zero-filled, ledger A76; the linear heap is fresh anonymous memory, `svc_memory.cpp`),
and applies every `MEMORY` record, in order, as it reaches it. At a `LIST` record that image is
what the list's draws read. (No `MEMORY` record of the real program in frames 0–1000 lies
outside VRAM and the linear heap.) The guest needs no knowledge of the PICA200 for this:

- **VRAM** is written only by RequestDMA (A76, A77; the game maps it read-only and nothing is
  rendered into it, D10), and every RequestDMA is recorded with the bytes it wrote.
- **The linear heap**: the game flushes some ranges from the CPU's data cache — FlushDataCache
  and FlushCacheRegions both call `svcFlushProcessDataCache`
  (`docs/reference/GSPGPU_FlushDataCache - 3dbrew.html`, GSP Shared Memory) — and every flushed
  range is recorded with its bytes at the moment of the flush. But it also rewrites buffers its
  draws read **without** flushing them (review 119: two vertex buffers, flushed once at frame
  214 and rewritten for every use after it), so flushes alone are not complete (ledger A91,
  invalidated). Therefore the recorder keeps a copy of the linear heap as a replay has it (every
  `MEMORY` record inside the heap is copied there too) and, before every GX command that reads
  memory (all but FlushCacheRegions, so before every `ProcessCommandList` too), compares the heap
  with that copy and writes one `MEMORY` record per run of changed 32-byte blocks, in address
  order. After them a replay's linear heap equals the guest's, byte for byte, whatever the game
  flushed. The heap is compared page by page (4 KiB) and a changed page block by block; a block
  of 32 bytes keeps a lone changed block's record header (16 bytes) at a third of the record,
  where whole pages would record 4 KiB for each of the game's 60-byte vertex buffers. Pages the
  game freed are skipped. The guest decodes no PICA200 register for this. This is ledger
  **A111**. Since round 089 (review 186) only the pages written since their last compare are
  compared: a compared page is made read-only, its first write faults once and marks it (write
  tracking, `runtime/hle/capture.cpp`; ledgers A216, A217). The records are the same bytes as
  the full compare's; the cost before each command is the written pages, not the whole heap.

**Completeness check (round 058 fix, review 119), frames 0–1000 of the real program:** a
scratch decoder of the recording (review 119's, written from `GPU_Internal Registers` and
gbatek) lists every range each list's draws read — every enabled texture with its mip levels
and cube faces, every index list, every vertex array from the lowest to the highest index the
draw uses: 187,234 distinct list/range pairs over 2505 lists and 35,026 draws (textures 5161 in
the linear heap and 22,723 in VRAM; index lists 4,523 and 30,441; vertex arrays 9,265 and
115,121) — and a scratch guest compares each range, by CRC-32 at the moment of its list, with
the image rebuilt from the recording, and all of VRAM at every 10th list (251). **All 187,234
and all 251 are equal.** The same check on the recording without the change records (round 058
as merged) finds 1,179 vertex-array ranges at 393 lists different, as review 119 found. Each
list's bytes appear twice (once as the `FlushCacheRegions` buffer, once as `LIST`); that is kept,
because the format must not depend on what one game flushes.

The rebuilt image is the guest's memory at the moment a command is submitted. What the 3DS's
GPU reads from a line the game wrote and did not flush depends on when the CPU's data cache
writes it back, which nothing here models: a replay sees the newest bytes.

## Size (frames 0–1000 of the real program, measured)

156 MB for 1001 frames (124,000 records): `LIST` 62.2 MB, `MEMORY` 93.6 MB (62.1 MB of it the
lists' own flushes, 26.4 MB in 107,622 records the bytes changed without a flush, the rest
RequestDMA and FlushDataCache, mostly in frames 10–22), `GX` 0.26 MB, `FBINFO` 0.27 MB. A frame
record is 42 KB at the median (every other frame has no list), 373 KB at the 95th percentile and
7.2 MB at most (frame 2: the first comparison records everything the game put in the heap
before it). The boundary's slot size (D17) must take the largest frame or the frame must be
split; that is the boundary card's decision. A 1000-frame run on the host takes 1.8–2.0 s
without `--capture` and 49–50 s with it: the heap (0x1B00000 bytes in this window) is compared
before each of 4070 GX commands, under qemu.
