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

- Every number is little-endian (guest and host are both little-endian, `AGENTS.md` §2).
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
| 4 | `FBINFO` | `0x80` bytes: client 0's framebuffer info at GSP shared memory `+0x200` (top screen, `0x40` bytes) and `+0x240` (bottom screen, `0x40` bytes), as raw bytes | after each `DisplayTransfer` (GX 3), and as the last record of every frame; all zero while the game has not mapped GSP's shared memory |

A `GX` record is followed by the records it causes, before any other:

| GX command (`word 0 & 0xFF`, `docs/reference/GSP Shared Memory - 3dbrew.html`) | Followed by |
| --- | --- |
| 0 RequestDMA | one `MEMORY`: the destination address and the bytes that were copied there |
| 1 ProcessCommandList | one `LIST`: word 1 the address, word 2 the size, and the words of the list at that moment |
| 3 DisplayTransfer | one `FBINFO`: what GSP loads "once the GPU finishes processing GX commands 3 or 4" (GSP Shared Memory, Framebuffer Info) |
| 5 FlushCacheRegions | one `MEMORY` per buffer, in order, up to the first size of 0 |

`MemoryFill` (2) and `TextureCopy` (4) end the run with a guest `STOP` today
(`runtime/hle/ipc_gsp.cpp`); a `GX` record of them will be followed by whatever their card defines, with a version bump if a
reader of version 1 could misread it. Outside the GX queue, gsp::Gpu `FlushDataCache` writes one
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
- **The linear heap**: a CPU write there is seen by the GPU once the game flushes it from the
  CPU's data cache; FlushDataCache and FlushCacheRegions both call `svcFlushProcessDataCache`
  (`docs/reference/GSPGPU_FlushDataCache - 3dbrew.html`, GSP Shared Memory). Every flushed range
  is recorded with its bytes at the moment of the flush.
  This is ledger **A91**, the choice made instead of scanning the texture registers in the
  guest: it needs no register decoding, and it records exactly what the game declares visible.

**Completeness check (review 118), frames 0–1000 of the real program:** the image
rebuilt from the `MEMORY` records equals the guest's own memory, by FNV-1a 64 hash at the moment
of the list, for every texture enabled at every draw (2505 lists, 35,026 draws, 36,337
bindings: 27,884 distinct list/texture pairs, 5161 in the linear heap and 22,723 in VRAM, sizes
including the mip levels) and for the whole of VRAM at lists 0, 300, 1200 and 2504; the vertex
arrays' base address of every draw lies in VRAM. Dropping the `FlushDataCache` records makes
all 5161 linear-heap textures differ, so the check can fail. The game's `FlushCacheRegions`
buffers in that window are exactly the buffers of the `ProcessCommandList` that follows, so
each list's bytes appear twice (once as `MEMORY`, once as `LIST`); that is half the recording's
size and is kept, because the format must not depend on what one game flushes.

## Size (frames 0–1000 of the real program, measured)

130 MB for 1001 frames: `LIST` 62.2 MB, `MEMORY` 67.2 MB (62.1 MB of it the lists' own
flushes, the rest RequestDMA and FlushDataCache, mostly in frames 10–22), `GX` 0.26 MB,
`FBINFO` 0.27 MB. A frame record is 41 KB at the median (every other frame has no list),
309 KB at the 95th percentile and 2.3 MB at most (frame 10, the game loading). The boundary's
slot size (D17) must take the largest frame or the frame must be split; that is the boundary
card's decision. A 1000-frame run on the host takes 1.6–1.7 s with `--capture` and without.
