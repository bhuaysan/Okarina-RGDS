# The 3DS

This chapter describes the parts of the Nintendo 3DS that the game uses and that the port must
rebuild or reproduce. It does not describe the whole console. Each section says what the 3DS does,
what the game asks for, and which chapter shows how the port answers. The values come from saved
documentation pages in `docs/reference/` and from measurements on the game image.

## The CPU

The 3DS application processor is an ARM11 MPCore. The original 3DS has two cores at about
268 MHz, each with a VFPv2 floating-point unit. The instruction set is ARMv6K. The console also
has an ARM9 at about 134 MHz. The game code runs only on the ARM11, so the port has no ARM9 part.

| Item | Value | Source |
| --- | --- | --- |
| Cores (original 3DS) | 2x ARM11 MPCore, 2x VFPv2 | `Hardware - 3dbrew` |
| Clock | 268 111 856 Hz, exactly twice the ARM9 clock | `Hardware - 3dbrew` |
| Instruction set | ARMv6K, ARM and Thumb | `docs/spikes/S7-native-aarch32.md` |
| Byte order | little-endian | `PLAN.md` §2 |
| Main memory (FCRAM) | 2x 64 MB on the original 3DS | `Hardware - 3dbrew` |

### Application core and system core

Core 0 is the application core. Core 1 is the system core: the operating system uses it, and an
application gets only a share of its time. A thread is placed on a core by the `processorid`
argument of `CreateThread`. The value -2 means "the default core of the process", which is core 0
for an application.

The game creates most threads with -2. It also creates one thread on core 1 (its sound thread) and
one on core 0 (a helper). On a 3DS, the core-1 thread runs in parallel with the others. The port
runs all game threads under one guest lock, so it has exactly one guest core.
[Kernel and services](05-hle-kernel-and-services.md) explains this choice and its limit.

### What the game code needs from the CPU

We counted the instructions that need special care over the whole `.text` of the game image
(USA, Rev 1, measured 2026-11-25):

| Instruction kind | Sites | Why it matters |
| --- | --- | --- |
| `svc N`, the kernel call | 326 (322 unconditional with 23 distinct numbers, 4 conditional) | The kernel of the RG DS reads `svc` differently. |
| `mrc p15, 0, Rt, c13, c0, 3`, the thread-register read | 221 (53 conditional) | The game finds its thread-local block through it. |
| CP15 barriers `mcr p15, 0, Rt, c7, c10, 4` or `5` | 61 (1 conditional) | ARMv6 barriers. Later CPUs trap them. |
| Writes to the floating-point control register `FPSCR` | 1 | It sets flush-to-zero and default-NaN, with vector length zero. |
| `SWP`, Thumb kernel calls | none | |

The single `FPSCR` write is important. VFPv2 has a short-vector mode (`FPSCR.LEN`). ARMv8 CPUs do
not support it. The game never asks for it, so native execution can give the same results.
[Native execution](04-native-execution.md) explains what the port does with each kind.

## The user address space

A 3DS application sees a fixed virtual address space. The port reproduces it one to one in the
guest process. The table shows the regions that the game uses.

| Range | What | Notes |
| --- | --- | --- |
| `0x00100000`–`0x005C8000` | The game image: `.text` (read, execute), `.rodata` (read), `.data` and bss (read, write) | `.text` is 0x3C99A8 bytes, bss is 0x6C3E8 bytes. |
| `0x08000000`–`0x10000000` | Heap, committed by the game with `ControlMemory` | Read-only or read-write, as the game asks. |
| `0x0FFFC000`–`0x10000000` | Main-thread stack, 0x4000 bytes | It ends at `0x10000000`. The size comes from the exheader. |
| `0x10000000`–`0x14000000` | Shared memory blocks | GSP's block (0x1000 bytes) and HID's block (0x1000 bytes, read-only for the game). |
| `0x14000000`–`0x1C000000` | Linear heap | Committed with `ControlMemory` and the linear flag. The GPU reads it. |
| `0x1F000000`–`0x1F600000` | VRAM, 0x600000 bytes (6 MB) | Read-only for the game. Only GSP writes it. |
| `0x1FF00000`–`0x1FF80000` | DSP memory, 0x80000 bytes | Shared between the game and the DSP. |
| `0x1FF80000` | Configuration memory, one page, read-only | Kernel and system values. |
| `0x1FF81000` | Shared page, one page, read-only | The date and time (`DATETIME_0` at `+0x20`), and more. |
| `0x1FF82000` | Thread-local blocks, 0x200 bytes per thread | Eight blocks per page. The service-request buffer is at `+0x80`. |

The game image must load at `0x00100000`. The documentation says that this is the rule for a
program whose exheader does not set the "special memory" flag. The entry point is also
`0x00100000`, the start of `.text`.

The thread-local block has a fixed layout:

| Offset | Size | Content |
| --- | --- | --- |
| `0x00` | `0x40` | Free for the application |
| `0x40` | `0x0C` | Exception handler fields |
| `0x80` | `0x100` | The service request and its reply |
| `0x180` | `0x80` | 16 static buffer descriptors and pointers |

## The kernel

The 3DS kernel is a small real-time kernel. An application talks to it only through the `svc`
instruction. The number `N` in `svc N` selects the kernel call. The arguments are in `r0` to `r5`.
After the call, `r0` holds the result code: 0 means success, and bit 31 set means failure.

### Handles

The game names each kernel object with a 32-bit handle. The objects are threads, events, mutexes,
semaphores, address arbiters, sessions, memory blocks and resource limits. Two values are aliases that the
kernel understands. `0xFFFF8001` is the current process, and `0xFFFF8000` is the current thread.
The game passes exactly these two values to `GetResourceLimit` and `DuplicateHandle`. The result
code for a closed handle, or a handle of the wrong kind, is `0xD8E007F7`.

### The kernel calls that the game makes

The game uses 23 distinct kernel call numbers. A number that is not in this table does not occur
in the game code.

| Number | Name | Sites | What it does |
| --- | --- | --- | --- |
| `0x01` | ControlMemory | 1 | Commits heap or linear-heap pages. |
| `0x03` | ExitProcess | 2 | Ends the process. |
| `0x08` | CreateThread | 1 | Makes a thread with a priority, an entry point, a stack top and a core. |
| `0x09` | ExitThread | 1 | Ends the calling thread. |
| `0x0A` | SleepThread | 14 | Sleeps for a time in nanoseconds. |
| `0x14` | ReleaseMutex | 21 | Releases a mutex. |
| `0x17` | CreateEvent | 1 | Makes an event with a reset type. |
| `0x18` | SignalEvent | 11 | Signals an event. |
| `0x19` | ClearEvent | 8 | Clears an event. |
| `0x1F` | MapMemoryBlock | 1 | Maps a shared memory block. |
| `0x20` | UnmapMemoryBlock | 1 | Unmaps it. |
| `0x21` | CreateAddressArbiter | 1 | Makes an address arbiter. This is the game's first kernel call. |
| `0x22` | ArbitrateAddress | 48 | Waits on, or wakes threads at, an address. |
| `0x23` | CloseHandle | 64 | Closes a handle. |
| `0x25` | WaitSynchronizationN | 1 | Waits for one or all of several handles, with a timeout. |
| `0x27` | DuplicateHandle | 1 | Makes a second handle for an object. |
| `0x28` | GetSystemTick | 36 | Reads the system clock. |
| `0x2D` | ConnectToPort | 1 | Opens a session to a named port. |
| `0x32` | SendSyncRequest | 104 | Sends a service request and waits for the reply. |
| `0x35` | GetProcessId | 1 | Reads a process number. |
| `0x38` | GetResourceLimit | 1 | Gets the resource-limit object of a process. |
| `0x3A` | GetResourceLimitCurrentValues | 1 | Reads current values from it. |
| `0x3C` | Break | 1 | Reports a fatal condition. |

Two absences are worth knowing. The game never calls `CreateMutex`, but it releases mutexes 21
times: the mutex handles come from service replies. The game never calls `WaitSynchronization1`
either: every wait goes through the single `WaitSynchronizationN` site, inside a shared wrapper.

The first eleven kernel calls of a run are always the same, on the host and on the device:
`0x21`, `0x38`, `0x3A`, `0x23`, `0x01`, `0x01`, `0x27`, `0x2D`, `0x32`, `0x32`, `0x08`.

### Threads and the scheduler

The scheduler of the application core follows one rule. The thread that runs is always the
highest-priority thread that can run. A thread stops running only when it waits, or when a
higher-priority thread wakes up. There is no time slicing: a thread in an endless loop blocks
every thread of equal or lower priority on the same core.

| Item | Value |
| --- | --- |
| Priority range for applications | `0x18` to `0x3F`. A lower number is a higher priority. |
| Main thread priority | `0x30` (the documentation says "seems to be") |
| The game's first `CreateThread` | priority `0x18`, `processorid` -2 |
| Ways to yield | wait on an event, mutex or arbiter, sleep, or wait for a service reply |

Game code is written against this rule. It may assume that no other thread of its core runs
between two of its own kernel calls. That is why the port lets only one game thread run at a time.
[Kernel and services](05-hle-kernel-and-services.md) describes the thread model.

### The address arbiter

`ArbitrateAddress` is the base of the game's own locks. It works on a word in the game's memory.
The type argument selects what it does:

| Type | Action |
| --- | --- |
| 0 | Signal: wake up to `value` threads that wait on the address, highest priority first. A negative value wakes all. |
| 1 | Wait while the word is less than `value`. |
| 2 | Decrement the word, then wait while it is less than `value`. |
| 3, 4 | As 1 and 2, with a timeout. |

## Services

Most of the 3DS operating system is not in the kernel. It is in system programs called services.
The game reaches a service in three steps:

1. Call `ConnectToPort("srv:")` to get a session to the service manager.
2. Send the service manager a `GetServiceHandle` request with the service name. The reply holds a
   session handle for that service.
3. Write each request into the thread-local block at `+0x80`, then call `SendSyncRequest` with the
   session handle.

The reply overwrites the request in the same buffer before `SendSyncRequest` returns. By
convention, the second word of the reply is the result code.

Each request starts with a header word:

| Bits | Content |
| --- | --- |
| 16–31 | Command number |
| 6–11 | Number of normal parameters (whole words) |
| 0–5 | Size in words of the translate parameters (handles and buffers the kernel moves) |

For example, `0x00010040` to `APT:U` is command 1 with one normal parameter.

### The services that the game uses

| Service | What the game uses it for |
| --- | --- |
| `srv:` | The service manager: register the client, get service handles, enable notifications. |
| `APT:U` | The application's life: start-up, a lock handle, HOME button, sleep, parameters between applets. |
| `fs:USER` | Files: read the RomFS, open the save data archive, read, write, delete and commit save files. |
| `gsp::Gpu` | The GPU: rights, the interrupt relay queue, the GX command queue, cache flushes, VRAM saves for HOME. |
| `dsp::DSP` | Sound: load the DSP component, pipes, semaphores, the event that the DSP signals. |
| `cfg:u` | Console settings: three configuration blocks and the region. |
| `hid:USER` | Input: buttons, circle pad, touch, accelerometer and gyroscope, through a shared memory block. |
| `ndm:u` | The game sends one request, `SuspendScheduler`, and nothing else. |
| `y2r:u` | YUV to RGB conversion: used for the movie at a Sheikah stone and on the wake-up from HOME. |
| `err:f` | A port, not a service: the game connects to it only to report a fatal error. |

In our runs the game asked for no other service. `ptm`, `mic`, `ir`, `cam`, `soc`, `ssl`, `cecd`,
`boss`, `news`, `ac` and `am` were never seen.

Some services use shared memory as a second channel. `gsp::Gpu` and `hid:USER` each give the game
a memory block of 0x1000 bytes. The game maps it with `MapMemoryBlock` into the range
`0x10000000`–`0x14000000`. A service request then only says "look at the block".

## The PICA200 GPU

The PICA200 is the GPU of the 3DS. It runs at 268 MHz and has 6 MB of VRAM inside the system chip.
It can also read main memory, for example the linear heap.
This section is an overview. [Graphics](06-graphics.md) has the detail.

### Command lists and GX commands

The game does not write GPU registers directly. It builds a command list: a list of PICA200
register writes in memory. It then asks the `gsp::Gpu` service to run it.

The request goes through the GX command queue in GSP's shared block. The queue is at
`+0x800 + clientID * 0x200`, with a header and up to 15 commands of 8 words each. After the game
adds a command, it sends the request `TriggerCmdReqQueue`. The commands are:

| GX command | Name | What it does |
| --- | --- | --- |
| 0 | RequestDMA | Copies memory, for example from the linear heap into VRAM. |
| 1 | ProcessCommandList | Runs a command list. |
| 2 | MemoryFill | Fills one or two buffers with a value. |
| 3 | DisplayTransfer | Copies a rendered buffer, with format change and scaling, for example to a screen buffer. |
| 4 | TextureCopy | Copies memory with gaps, for textures. |
| 5 | FlushCacheRegions | Flushes CPU cache lines so the GPU sees the data. |

When the GPU finishes work, GSP writes an interrupt number into the interrupt queue in its shared
block. GSP then signals the event that the game registered with `RegisterInterruptRelayQueue`.

| Interrupt | Name | Cause |
| --- | --- | --- |
| 0, 1 | PSC0, PSC1 | The two memory-fill units finished. |
| 2, 3 | PDC0, PDC1 | VBlank of the top screen and of the bottom screen. |
| 4 | PPF | The memory-copy unit (DisplayTransfer, TextureCopy) finished. |
| 5 | P3D | The end of a command list. |
| 6 | DMA | A DMA copy finished. |

### What the GPU does

| Stage | Short description |
| --- | --- |
| Vertex fetch | Reads vertex attributes from memory in fixed-point and float formats. |
| Vertex shader | A programmable unit. Its programs are PICA200 shader binaries (`.shbin`, `DVLB` header). |
| Geometry shader | A second programmable unit. The game sends none up to the title screen. |
| Texture units | Three units for images, in many formats, ETC1 and ETC1A4 among them. A fourth unit makes procedural textures. |
| Fragment lighting | Per-pixel lighting with lookup tables. |
| Combiner | Six stages that mix colours from textures, lighting and vertex colour. |
| Per-fragment tests | Fog, alpha test, stencil, depth and blending. |

The game uploads its vertex shader programs at run time. The renderer translates the uploaded
program, not the files in the RomFS.

### The screens

| Screen | Size used by the game | Notes |
| --- | --- | --- |
| Top screen | 400x240 | The panel is 800x240: 400 pixels per eye for the stereoscopic view. |
| Bottom screen | 320x240 | It has a resistive touch layer. |

A refresh starts with a VBlank, 60 times a second.

## The DSP

The DSP is a CEVA TeakLite at 134 MHz. It mixes 24 channels at 32 728 samples per second. The DSP
runs its own firmware, which the game loads through `dsp::DSP` with `LoadComponent`.

The game talks to the DSP through DSP memory at `0x1FF00000` and through pipes. The game's own
sound library writes voice settings and sample buffer addresses into structures there. The DSP
reads them, mixes one audio frame of 160 samples, and writes its status back. It then signals the
event that the game registered.

| Item | Value |
| --- | --- |
| Sample rate | 32 728 Hz |
| Audio frame | 160 samples, so 204.55 audio frames per second |
| Audio frame in ticks | 1 310 740 ticks of the system clock |
| Channels | 24 |
| DSP memory | `0x1FF00000`, 0x80000 bytes |

The port never runs the DSP firmware. [Sound](07-audio.md) explains how our code does its work.

## Time

The system clock counts ticks at the CPU clock rate: 268 111 856 ticks in one second.
`GetSystemTick` returns the tick count as a 64-bit value in `r0` and `r1`, with no result code.
The game calls it from 36 sites.

`SleepThread` and the timeouts of the wait calls take nanoseconds. The port converts nanoseconds
to ticks with the same rate (`runtime/hle/threads.cpp`, `kTicksPerSecond`).

The shared page at `0x1FF81000` holds the date and time. `DATETIME_0` contains milliseconds since
1 January 1900 and the tick count at its last update.

## The ROM container

The game comes as a card image (`.cci`, an NCSD container). A dump must be decrypted already: the
port never handles keys. Inside the card image are nested containers:

```
NCSD  card image, 512 MiB (media size 0x100000 units of 0x200 bytes)
 +-- partition 0: NCCH  the game, at file offset 0x4000, 454.6 MiB
 |    +-- NCCH header        0x4000
 |    +-- exheader (0x400)   0x4200     code segments, stack size, flags, access rights
 |    +-- ExeFS              0x4C00     .code (compressed program), banner, icon, logo
 |    +-- RomFS              0x2FC800   451.6 MiB, the file tree of the game
 +-- partition 1: NCCH  the electronic manual, 0.5 MiB
 +-- partition 7: NCCH  a system update, 30.1 MiB
```

All offsets in this section are for the USA Rev 1 dump.

### NCSD

The NCSD header starts with a 0x100-byte signature. The magic `NCSD` is therefore at `0x100`, not at
0. The header holds a table of 8 partitions, each an offset and a size in media units of 0x200
bytes. The game is partition 0.

### NCCH

| NCCH offset | Field | Value |
| --- | --- | --- |
| `0x100` | magic | `NCCH` |
| `0x118` | program id | `0004000000033500` |
| `0x150` | product code | `CTR-P-AQEE` |
| `0x160` | sha256 of the exheader | |
| `0x180` | exheader size | `0x400` |
| `0x1A0` | ExeFS offset and size | 6 units, `0x17BE` units |
| `0x1B0` | RomFS offset and size | `0x17C4` units, `0x0E1CB8` units |

The exheader hash is also the import gate. `sha256` of the bytes `0x4200`–`0x45FF` must equal the
32 bytes at header `+0x160`. A dump that is still encrypted fails this test.

### ExeFS

The ExeFS has a 0x200-byte header with 10 entries. Each entry is a name of 8 bytes, then an offset
and a size. The name comes first. A parser that expects the offset first reads every name one slot
off. The file hashes in the header are in reverse order: the hash at `+0x1E0` belongs to the first
file.

| File | Size |
| --- | --- |
| `.code` | 2 784 928 bytes, compressed |
| `banner` | 303 392 bytes |
| `icon` | 14 016 bytes |
| `logo` | 8 192 bytes |

### The compressed `.code`

The `.code` file is compressed with LZrev, a reverse LZSS scheme. The decoder reads it from the end
towards the start. The parameters are in a footer, not a header. Bit 0 of the exheader byte at
`+0x0D` is the documented "compressed `.code`" flag, and it is set in this dump.

`romtool` decodes it in these steps:

1. `romtool decode` reads the flag, undoes the LZrev compression and writes the program image,
   4 567 040 bytes.
2. It checks that this size equals the page-aligned span of the three code segments in the
   exheader. It does, exactly.
3. `romtool payload` checks that the result looks like ARM code. 72.98 % of the words have the
   condition "always", and there are 8881 function prologues. The gate is at least 60 % and at
   least 1000 prologues per MiB.
4. `romtool elf` wraps the image in an ELF32 ARM file, `code.elf`. It has one `PT_LOAD` per
   exheader segment at its real address, and a `PT_GNU_STACK` that carries the stack size,
   0x4000 bytes.

`code.elf` is the game image. The guest process reads nothing else for code.

**The lesson.** For one day we measured the stored `.code` and concluded that it was not ARM code.
Every test ran on the compressed bytes, so every result was true about the wrong object. We read
the field at `+0x008` as a block of bytes and took the compressed flag as clear. The documented
field is the single byte at `+0x0D`, and it said the opposite. Now `romtool payload` refuses to
measure a `.code` that the exheader marks as compressed without decoding it first.

### RomFS

The RomFS holds the game's files: models, textures, sound and text. Its header (`IVFC`) is at
`0x2FC800`. The file tree starts at RomFS `+0x1000`, the level-3 area. The level-3 offset in the
IVFC header does not point there; it describes hash data.

The level-3 area has a header and four tables, then the file data:

| Table | Offset from RomFS `+0x1000` | Size |
| --- | --- | --- |
| Header | `0x0` | `0x28` |
| Directory hash table | `0x28` | `0xD4` |
| Directory metadata | `0xFC` | `0x794` |
| File hash table | `0x890` | `0x1E74` |
| File metadata | `0x2704` | `0x20DE4` |
| File data | `0x234F0` | 469 667 584 bytes |

Names are UTF-16LE with a 32-bit length in bytes. A file entry holds its directory, its next
sibling, a 64-bit data offset at `+0x08` and a 64-bit size at `+0x10`. `romtool tree` walks the tree
from the root: 50 directories, 1944 files, all reachable, no cycles.

An IVFC hash tree with three levels covers the data. `romtool verif` checks all
114 701 + 897 + 8 block hashes. The last block of each level is hashed padded to 4096 bytes, not
cut to its real length.

The top of the tree:

| Path | Content |
| --- | --- |
| `/` | 8 directories and 2 files: `CmbVShader.shbin`, `profile.shbin` |
| `/actor` | 348 files, and `/actor/keep` |
| `/scene` | 830 files, for example `bdan.zar` and `bdan_0_info.zsi` |
| `/menu` | 5 files, 10 language directories, and a map directory per dungeon |
| `/message` | 7 files and `/message/us` |
| `/misc` | 32 files, `/misc/hint` with the hint movies, and per-language text |
| `/sound` | 2 files and `/sound/stream` (`.bcstm` streams) |
| `/kankyo`, `/ending` | 6 files and 1 file |

By file type: 724 `.zsi`, 576 `.ctxb` (one texture each), 461 `.zar` (archives), 136 `.moflex`
(Mobiclip video), and 2 `.shbin`. `romtool romfs-range` prints the byte range of the level-3 area,
`0x2fd800:0x1c00c3f0`. The guest process takes this range with `--romfs` and reads the files in
place.

## Sources

- `docs/reference/Hardware - 3dbrew.html`: ARM11 cores, clock 268 111 856 Hz, VFPv2, VRAM 6 MB, screen sizes, DSP clock and 32728 Hz
- `docs/reference/Memory layout - 3dbrew.html`: the user regions, the load address `0x00100000`, the stack at `0x10000000`
- `docs/reference/Thread Local Storage - 3dbrew.html`: the thread-local block layout, the request buffer at `+0x80`
- `docs/reference/Multi-threading - 3dbrew.html`: scheduler rule, priorities, `processorid`, arbiter types, core use
- `docs/reference/SVC - 3dbrew.html`: kernel call names, handle aliases, `GetSystemTick`
- `docs/reference/IPC - 3dbrew.html`, `Services - 3dbrew.html`: ports, `srv:`, `GetServiceHandle`, header word bits
- `docs/reference/GSP Shared Memory - 3dbrew.html`: interrupt queue, GX command queue, GX commands
- `docs/reference/3DS GPU - gbatek.html`: PICA200 memory map, combiner stages, shader units
- `docs/reference/DSP Services - 3dbrew.html`: `dsp::DSP` commands
- `docs/reference/Configuration Memory - 3dbrew.html`: `DATETIME_0` in the shared page
- `docs/guest-process.md` §2, §4, §5: the address space as the port maps it, `.text` size, site counts
- `docs/hle-services.md` §1, §2: the 23 kernel calls with sites, the first eleven calls, the services and their requests
- `PLAN.md` §2, §2.1, §4.3: CPU facts of the image, the `FPSCR` write, the LZrev answer, the services in order of first use
- `ROADMAP.md` D23: the audio frame every 160/32728 s, 1 310 740 ticks
- `runtime/hle/threads.cpp`: `kTicksPerSecond = 268111856`
- `docs/rom-layout.md`: NCSD, NCCH, ExeFS, `.code`, RomFS tables, tree, file counts, `romfs-range`
- `docs/retros/P0.5-compressed-payload-misread.md`: the compressed-payload lesson
- `docs/spikes/S7-native-aarch32.md`: ARMv6K, short-vector mode absent on ARMv8
- `docs/spikes/S12-p3-lookahead.md`: no geometry shader up to the title screen
