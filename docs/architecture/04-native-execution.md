# Native execution

This chapter explains how the guest process starts the game code and keeps it running on the
CPU of the device. It covers the address space, the rewritten instructions and the path of a
kernel call into our C++ code. It also covers the safety net, the title patches and the CPU
differences. Read it before you change anything in `runtime/guest/`.

## Why the game code runs natively

The game code is 32-bit ARM code for the ARM11 (ARMv6K) of the 3DS. The CPU of the RG DS is a
Cortex-A55. It executes 32-bit ARM user code (AArch32 at EL0), and the device kernel has
`CONFIG_COMPAT=y`. So the guest process maps the game image at the 3DS addresses, and the CPU
executes the game code directly. No program reads or translates the instructions.

We first planned a recompiler: ARM11 code translated to C, then compiled for ARM64. A spike on
2026-11-25 ran a 32-bit test program at the 3DS text address on the device. Its results were
identical to `qemu-arm -cpu arm11mpcore` on every word tested. A second spike showed that an
installed app can start such a process. We then chose native execution and froze the recompiler
work (`recomp/`, in the git history up to commit `ceead00`).

Native execution removes instruction decoding, block recovery and the indirect-jump problem. In
their place we need a loader and three kinds of rewritten instruction. The price is two
processes: the GPU driver of the device is 64-bit only, so a 32-bit process cannot draw. The guest
process runs the game code and the HLE. The app process draws, plays the sound and reads the input.
[Boundary and app](08-boundary-and-app.md) explains how the two processes work together.

The guest process is a static 32-bit ARM Linux executable, built with the Android NDK. It uses no
Android library. Its program is `runtime/guest`, and its main files are:

| File | What it does |
| --- | --- |
| `runtime/guest/guest.h` | Address constants, the `GuestCpu` layout, the interfaces between loader, patcher, assembly and HLE |
| `runtime/guest/loader.cpp` | Reserves the address space, maps the game image, the stack and the system pages; keeps the table of guest ranges |
| `runtime/guest/patch.cpp` | Finds and rewrites the three instruction kinds; writes the stubs |
| `runtime/guest/entry.s` | Starts a game thread, saves and restores the registers around a kernel call |
| `runtime/guest/trap.cpp` | The safety net (seccomp filter and `SIGSYS` handler) |
| `runtime/guest/main.cpp` | Command-line arguments, the start sequence, the title patches |

## Start sequence

`main()` in `runtime/guest/main.cpp` does these steps in this order. Each step that fails prints
a `guest: FAIL …` line and ends the process with exit code 2.

1. `load_image()` reserves `0x00100000`–`0x40000000` with `PROT_NONE`.
2. `load_image()` maps each loadable segment of the game image at its address, writable for now.
3. `load_image()` maps the main-thread stack, the thread-local blocks and the two system pages.
4. `apply_patches()` scans the executable segment and rewrites the three instruction kinds.
5. `hle_init()` writes the system pages, maps VRAM and starts the thread table.
6. `protect_image()` gives each segment its final protection and makes the system pages read-only.
7. `install_svc_net()` installs the safety net.
8. `poll_patch()` changes the polling loop of the movie thread into a yield (see [Title patches](#title-patches)).
9. The levers that the command line asks for change their words of the game code.
10. The save directory is locked, and a commit that a killed run left open is undone.
11. `fault_stop_install()` installs the fault handler.
12. `guest_enter()` starts the main thread at the entry point, `0x00100000`, with `sp` = `0x10000000`.

The title patches and levers come after the savestate code has hashed the game image. So a
savestate has the same image hash with and without a lever.

## Address space

The guest process copies the 3DS user address space one to one. The game code uses absolute
addresses, so every region must be at its 3DS address. The loader itself is linked at
`0x60000000`, so nothing of ours is below `0x40000000`.

The first action of the loader is one `mmap` of the whole range `0x00100000`–`0x40000000` with
`PROT_NONE`, `MAP_NORESERVE` and `MAP_FIXED_NOREPLACE`. After that, the C library and the kernel
cannot put an allocation into the guest range. If something is there already, the `mmap` fails and
the loader stops with "the guest address range 0x00100000-0x40000000 is not free".

| Range | Contents | Mapped by | Game access |
| --- | --- | --- | --- |
| `0x00100000`–`0x005C8000` | Game image: code R+X, read-only data R, data and bss RW | `loader.cpp`, from the ELF's `PT_LOAD` segments | as the segment says |
| `0x01000000`–`0x01100000` | Our stubs, 1 MiB | `patch.cpp` | R+X, not a guest range |
| `0x08000000`–`0x10000000` | Heap, committed by `ControlMemory` | `svc_memory.cpp` | as the game asks |
| `0x0FFFC000`–`0x10000000` | Main-thread stack, 0x4000 bytes | `loader.cpp` | RW |
| `0x10000000`–`0x14000000` | Shared memory blocks of `gsp::Gpu` and `hid:USER` | `svc_memory.cpp` (MapMemoryBlock) | GSP RW, HID R |
| `0x14000000`–`0x1C000000` | Linear heap, committed by `ControlMemory`, given out upwards | `svc_memory.cpp` | as the game asks |
| `0x1F000000`–`0x1F600000` | VRAM, 0x600000 bytes, zero-filled | `ipc_gsp.cpp` | R |
| `0x1FF00000`–`0x1FF80000` | DSP memory, 0x80000 bytes, mapped when the game loads the DSP component | `ipc_dsp.cpp` | RW |
| `0x1FF80000` | Configuration memory, one page | `loader.cpp`, filled by `hle_init()` | R |
| `0x1FF81000` | Shared page, one page | `loader.cpp`, filled by `hle_init()` | R |
| `0x1FF82000` | Thread-local blocks, 0x200 bytes each, 16 blocks | `loader.cpp` | RW |
| from `0x60000000` | The loader and its C library | the Linux kernel | none |

The constants are in `runtime/guest/guest.h` (`kGuestBase`, `kStubBase`, `kStackTop`,
`kConfigPage`, `kSharedPage`, `kTlsBase`). Code uses these names and never an address literal.

Notes on the table:

- The stub area is inside the 3DS code region on purpose. An ARM branch reaches ±32 MiB, so a
  branch in the game code at `0x00100000`–`0x005C8000` reaches `0x01000000` directly.
- The stub area is not in the table of guest ranges. So a handler never accepts a game pointer
  into it (see [Kernel and services](05-hle-kernel-and-services.md)).
- `hle_init()` writes two fields while the system pages are still writable: the application
  memory size at configuration memory `+0x40`, and the date and time at shared page `+0x20`.
  The date is a fixed start date, measured against the virtual clock.
- Each game thread has one thread-local block. The request buffer of service requests is at
  `+0x80` in the block, 0x100 bytes.

All these regions map at their exact addresses on the device. The spike measured this on
2026-11-25.

## Loading the game image

The input is `code.elf`, which `romtool elf` makes from the user's own dump. It has one `PT_LOAD`
entry per segment of the 3DS program header, and one `PT_GNU_STACK` entry that carries the
main-thread stack size.

The loader refuses an image when:

- it is not a 32-bit ARM `ET_EXEC` ELF with 1 to 16 program headers;
- a segment is not page-aligned or is outside `0x00100000`–`0x01000000`;
- there is not exactly one executable segment;
- the entry point is not a word-aligned address in the executable segment;
- the stack size is missing, not a page multiple, or larger than 1 MiB.

The loader never uses a default stack size. A default that fits one game is a hidden
assumption, so a missing `PT_GNU_STACK` is an error. For this game the stack is 0x4000 bytes
(16 KiB).

All segments are mapped read-write first, because the patcher writes into the code. After the
patcher and `hle_init()`, `protect_image()` sets each segment to the protection that its ELF
flags give. The code segment is then R+X, and a write by the game to its own code faults.

## Rewritten instructions

Three kinds of instruction cannot run unchanged in a Linux process. `apply_patches()` in
`runtime/guest/patch.cpp` scans the executable segment word by word, once, at load time. A word
scan is necessary because no complete list of the code exists.

| Kind | Bit test on the word `w` | Sites in the game | Replacement |
| --- | --- | --- | --- |
| `svc N`: unconditional with `N < 0x80`, or conditional with `0 < N < 0x80` | `(w & 0x0FFFFF80) == 0x0F000000`, `w >> 28 != 15`, and (`w >> 28 == 14` or `(w & 0x7F) != 0`) | 326 (322 unconditional, 4 conditional) | `b<cond>` to a stub that enters `svc_common` |
| Thread-register read `mrc p15, 0, Rt, c13, c0, 3`, any condition | `(w & 0x0FFF0FFF) == 0x0E1D0F70` and `w >> 28 != 15` | 221 (53 conditional) | `b<cond>` to a stub that loads the game's thread-local address into `Rt` |
| CP15 barrier `mcr p15, 0, Rt, c7, c10, 4` or `…, 5`, any condition | `(w & 0x0FFF0FDF) == 0x0E070F9A` and `w >> 28 != 15` | 61 (1 conditional) | in place: `DSB SY` (`0xF57FF04F`) or `DMB SY` (`0xF57FF05F`) |

The counts were measured on the whole code segment of the game image on 2026-11-25. The guest
prints them at each start:

```
guest: patch svc=326 tls=221 barrier=61 cond_svc_like=1261 stub_bytes=10484
```

### Why each kind is rewritten

- **`svc N`.** On the device kernel, a 32-bit `svc` ignores `N`. It runs the Linux system call
  whose number is in `r7`. It does not fault: it does something arbitrary. So every `svc` must
  become a branch into our code before the game code runs.
- **Thread-register read.** The game expects the CP15 thread register to hold the address of its
  thread-local block. In the guest process, the C library owns this register for its own
  thread-local storage. We cannot give it to the game.
- **CP15 barriers.** ARMv8 still accepts the ARMv6 barrier encodings, but the kernel traps and
  emulates each one (`abi.cp15_barrier=1`). The spike measured about 0.4 µs per barrier (359 ns).
  The ARMv7 `DSB` and `DMB` do the same work and run natively.

A conditional barrier becomes an unconditional `DSB` or `DMB`. A barrier only orders memory
accesses, so one extra barrier has no effect on the results.

A conditional `svc` or thread-register read becomes a branch with the same condition. So the
branch is skipped exactly when the original instruction was skipped.

### What is left alone on purpose

- **Conditional `svc 0` words.** The word `0x3F000000` is `svclo #0`, and it is also the float
  `0.5`. The word `0xBF000000` is `svclt #0` and also `-0.5`. The literal pools of the game hold
  1261 such words and no other word of that shape. The 3DS has no kernel call 0. So the patcher
  counts these words as `cond_svc_like` and does not change them.
- **Thumb code.** The game image has no Thumb `svc`. The patcher scans ARM words only.

The patcher trusts a pattern only when enough bits are fixed that a data word cannot match by
chance. An unconditional `svc` has 25 fixed bits, a conditional one 21, a thread-register read
20 and a barrier 23. On the game image, each of the four conditional `svc` words with `N != 0` is
an instruction in a recovered code block.

Three rewritten words are outside every block that our block recovery finds: two `svc` and one
barrier. An independent review judged them to be code in functions that the block recovery does
not reach. No run has executed them so far.

## Stubs

The stubs are our own code. The patcher writes them into the stub area at `0x01000000` while the
area is read-write, then makes the area R+X and clears the instruction cache.

The first stub, at `0x01000000`, is the return trap (see [Thread start](#thread-start)):

```
0x01000000  ldr  pc, [pc, #-4]   0xE51FF004    jumps to the next word
0x01000004  .word &guest_return_trap
```

One stub for each `svc N` site, six words:

```
stub+0x00  push {lr}                 0xE52DE004
stub+0x04  ldr  lr, [pc, #0]         0xE59FE000    loads the word at stub+0x0C
stub+0x08  blx  lr                   0xE12FFF3E    lr becomes stub+0x0C
stub+0x0C  .word &svc_common
stub+0x10  .word site + 4            where the game continues
stub+0x14  .word N                   the kernel call number
```

The stub keeps every game register except `lr`, which it pushes on the game stack. After the
`blx`, `lr` points at the three data words, so `svc_common` finds the continuation address and
the call number there.

One stub for each thread-register read into `Rt`, three words:

```
stub+0x00  mrc  p15, 0, Rt, c13, c0, 3     reads the C library's thread pointer
stub+0x04  ldr  Rt, [Rt, #offset]          loads g_cpu.guest_tls
stub+0x08  b    site + 4
```

`g_cpu` is a thread-local variable with the `local-exec` model. So its distance from the thread
pointer is a constant that the linker fixes. The patcher measures it once, and the loader stops if
it does not fit into a 12-bit load offset. Each game thread reads its own `g_cpu.guest_tls`, which
holds the address of its own thread-local block.

The synthetic test program `tests/guest/smoke.s` has one instruction of each kind and checks the
results itself. `tests/guest/run.sh` checks the counts `svc=7 tls=3 barrier=2 cond_svc_like=1`.

## How a kernel call travels

`GuestCpu` (in `runtime/guest/guest.h`) holds the registers of one game thread while our code
answers its call. Each Linux thread has its own copy, `g_cpu`.

| Offset | Field | Contents |
| --- | --- | --- |
| `0x00` | `r[13]` | `r0`–`r12` |
| `0x34` | `sp` | the game stack pointer |
| `0x38` | `lr` | the game link register |
| `0x3C` | `pc` | where the game continues: the word after the `svc` |
| `0x40` | `cpsr` | the flags; only N, Z, C, V, Q and GE are restored |
| `0x44` | `fpscr` | the VFP status and control register |
| `0x48` | `d[16]` | `d0`–`d15` |
| `0xC8` | `host_sp` | the stack on which the handlers of this thread run |
| `0xCC` | `guest_tls` | the address that a thread-register read gives the game |
| `0xD0` | `svc` | the number of the call |
| `0xD4` | `svc_site` | the address of the `svc` instruction, for log lines |

The assembly in `entry.s` reads these fields by fixed offsets. `guest.h` pins each offset with a
`static_assert`, and `entry.s` repeats them as `.equ` lines. Change both files or neither.

The path of one call:

```
 game code            stub                svc_common (entry.s)          svc_dispatch (svc.cpp)
 ---------            ----                --------------------          ----------------------
 b stub    ------->   push {lr}
                      blx svc_common ---> save r0-r12, sp, lr,
                                          flags, FPSCR, d0-d15
                                          into g_cpu
                                          sp := g_cpu.host_sp
                                          bl svc_dispatch ----------->  log line, clock step,
                                                                        handler, hand-over check
                                          restore all from g_cpu <----
 site + 4  <-------------------------------- pop {pc}
```

1. The game reaches a rewritten site and branches to its stub.
2. The stub pushes `lr` and calls `svc_common`. Now `lr` points at the three data words of the stub.
3. `svc_common` saves `r0`–`r12`, `sp`, `lr`, the flags, `FPSCR` and `d0`–`d15` into `g_cpu`.
4. It writes `site + 4` into `g_cpu.pc`, and the call number into `g_cpu.svc`.
5. It changes `sp` to `g_cpu.host_sp` and calls `svc_dispatch(&g_cpu)`.
6. The handler reads its arguments from `g_cpu` and writes its results there.
7. On return, `svc_common` loads every register from `g_cpu` and jumps to `g_cpu.pc`.

The handlers never run on the game stack. The main-thread stack is only 16 KiB, and our C++ code
with its log output needs more. During the call, at most 12 bytes of the game stack are in use,
for a short time.

A handler changes only the result registers of its call, usually `r0` and `r1`. All other
registers, the flags, `FPSCR` and `d0`–`d15` come back as the game left them. A 3DS kernel call
behaves the same way, and the game code depends on it. Tests prove this for the core registers
and the flags: a build that skips either restore fails. For `d0`–`d15` the restore exists, but no
test proves it, because no current handler changes these registers.

After a savestate load, the same restore tail continues a thread that waited in a kernel call
(`guest_resume` in `entry.s`). [Kernel and services](05-hle-kernel-and-services.md)
explains what `svc_dispatch` does between steps 5 and 7.

## Thread start

`guest_enter(entry, sp, arg)` in `entry.s` starts every game thread, the main thread included. It
does these steps:

1. It saves the current Linux thread stack as `g_cpu.host_sp`. This stack becomes the handler stack.
2. It writes the entry address into the word just below the game stack top.
3. It sets `sp`, sets `r0` to `arg`, and sets all other core registers, the flags and `FPSCR` to 0.
4. It sets `lr` to `0x01000000` and jumps to the entry address.

The 3DS documentation gives a new thread only `sp` and `r0`. So it is unknown where a return from
the entry function goes on a 3DS. In the port, `lr` points at the return trap. A thread that
returns instead of calling `ExitThread` reaches it, and the process stops with
`guest: STOP guest thread returned from its entry 0x…`.

The return address is fixed at `0x01000000`, not the address of `guest_return_trap` in the
loader. The game pushes `lr` onto its stacks, and some thread stacks are in the linear heap. A
frame recording contains the linear heap. With the loader's own address, every new guest build
would change the heap contents in every recording. With the fixed address, the heap contents are
identical across guest builds.

The main thread also gets the first thread-local block: `g_cpu.guest_tls = 0x1FF82000`.

## The safety net

The patcher can miss a `svc`, for example in code that a data-like word hides. An unrewritten
`svc` would run a random Linux system call. So `trap.cpp` installs a seccomp filter as a second
line of defence.

The filter reads the instruction address of each Linux system call. If the address is in
`0x00100000`–`0x40000000`, the kernel sends `SIGSYS` instead of running the call. Calls from the
loader and its C library, which are above `0x60000000`, pass. The `SIGSYS` handler:

1. reads `N` from the `svc` instruction at the faulting address (ARM or Thumb encoding);
2. prints `guest: slow path: unpatched ARM svc 0xNN at 0x…`, once per site;
3. copies the registers from the signal frame into `g_cpu`;
4. calls the same `svc_dispatch()` as the fast path;
5. copies `r0`–`r12` back into the signal frame.

The kernel restores `sp`, `lr`, `pc`, the flags and the VFP registers from the signal frame. So
the result is the same as on the fast path: only the result registers change.

The handler runs on its own 64 KiB signal stack, never on the game stack.

| Path | Cost per call on the device | Source |
| --- | --- | --- |
| Rewritten site (branch to stub) | about 6 ns (5.84 ns) | spike, 2026-11-25 |
| Safety net (`SIGSYS`) | about 6 µs (6055 ns) | spike, 2026-11-25 |

The safety net is a thousand times slower. It is a net for correctness, not a path that the game
should use. Each `slow path` line names a site that the patcher should rewrite.

`qemu-arm` does not implement seccomp. On the host the guest prints `guest: net seccomp=off`, and
the device prints `seccomp=on`. So a host test must never execute an unrewritten `svc`. A run that
prints a `slow path` line on the device is a run that the host cannot repeat.

## The fault handler

A wrong pointer in the game code or in our code causes `SIGSEGV` or `SIGBUS`. Without help, the
process ends with exit code 139 and no information. `fault_stop_install()` in
`runtime/hle/svc.cpp` installs a handler for both signals. It writes one line, with `write(2)`
only, because a signal handler must not call `printf`:

```
guest: STOP data abort at pc 0x… (guest code|host code), address 0x…, lr 0x…, thread slot <n> (SIGSEGV|SIGBUS)
```

| Field | Meaning |
| --- | --- |
| `pc`, `lr` | the program counter and link register of the faulting instruction |
| `guest code` / `host code` | `guest code` when `pc` is in `0x00100000`–`0x40000000`, else our own code |
| `address` | the faulting address that the kernel gives (`si_addr`) |
| `thread slot` | the slot of the game thread that held the guest lock; 0 is the main thread |

After the line, the handler puts the default action back and returns. The instruction faults
again, and the process ends by the signal as before (exit 139 or 135). The exit code stays the
same, so tests that expect a crash still work.

With `--capture` or `--boundary` there is a second `SIGSEGV` handler. It write-protects pages of
the linear heap and catches the first write to each one. It gives every fault that is not its own
to the fault handler. [Boundary and app](08-boundary-and-app.md) explains why.

## The 64-bit guest: translated code

The CPU of the RG DDS (Snapdragon SG6275P) has no 32-bit state, so it cannot execute the game code.
For it there is a second guest process, `tools/build-guest64.sh`: the same loader, HLE and title
patches, with `runtime/guest64/jit.cpp` in the place of `entry.s`, `patch.cpp` and `trap.cpp`. It
translates ARMv6K and VFPv2 code to AArch64 when the game first reaches it, one block at a time,
and keeps the result. The head of `jit.cpp` lists which host register holds what.

- **Nothing is patched for calls.** A `svc`, the thread register and the barriers are translated.
  The title patches still write into the image and the stub area, before anything is translated.
- **The addresses are the same.** The process is linked above 4 GB, so the game's whole address
  space is free and a guest address is a host address.
- **Unknown code ends the run by name** when the game reaches it, not when a block is translated up
  to it: `guest: STOP jit: <what> at 0x<address> word 0x<word>`. Data can follow a block's exits.
  Thumb, `SWP`, `MSR` with a constant, the `QADD` family, and FPSCR vectors and traps are not
  built. The .text of the USA image has none of them (searched on 2026-12-16); the other titles'
  images were not searched.
- **The CPU needs FlagM** (ARMv8.4); the guest refuses to start without it.
- **A data abort names the game's address**, as on the 32-bit guest. There is no safety net for
  calls (`seccomp=off` in the log): no untranslated `svc` can run.
- **Savestates** work, but not across the two guests: the image's bytes differ, and the load is
  refused by name.

The 32-bit guest of the RG DS and the RG DS Plus is not touched by this. The shared sources have
`#if defined(__aarch64__)` in three files, and its stripped binary was byte for byte the same
before and after (2026-12-16).

`tests/guest64` runs every synthetic program, random code and the savestate scripts under both
guests and compares them. Measured on the RG DDS on 2026-12-16 with 6000 frames of the boss
recording: 0.69 to 0.94 ms a frame, the mean of each 600.

## Title patches

The table gives USA Rev 1 addresses. Each title has a row in `runtime/guest/title.cpp`. Each patch first
checks the original word at its address. A game image with another word there is refused by name:
`guest: FAIL patch: …` or `guest: FAIL lever: …`. An image with no code at that address, such as a
synthetic test program, is left alone.

| Title patch | Address | When | What it does |
| --- | --- | --- | --- |
| Poll yield | `0x00494BE4` | always | A polling loop calls into the scheduler on each pass |
| Frame divider (lever 4) | `0x0041AF74`, `0x003FD3C4` | `--lever 4` | The game draws at each VBlank instead of each second one |
| Full panel (lever 8) | `0x00478F30`, `0x00478FD8`, `0x0047905C` | `--lever 8` | The camera shows more of the scene above and below |
| Picture in between (lever 1024) | `0x00416398` and four places in the draw `0x00418B88` | `--lever 1024` | An optional extra picture per step in all three regions |
| Boots on the d-pad | `0x0034D1F4` | `--boots <n>` (the app's game run) | A d-pad press uses the Iron or Hover Boots; USA Rev 1 only |

### The boots on the d-pad

The guest's `--boots` places one hook, in the player's button routine (`0x0034CC78`). The routine
returns early wherever the game takes no item. Its loop looks for a newly pressed item button; with
none, and the d-pad's left or right newly down, the stub at `0x010FF400` gives item 69 (Iron Boots)
or 70 (Hover Boots) to the game's own use of an item, `0x0034D688`. That function puts the boots on,
or takes them off when they are worn, with their sound. The d-pad's boots keep the rules of a slot:
not for a child, only boots that are owned, and not while one of the four state bits is set that
keep a slot with boots greyed out (`0x00476C24`). `runtime/hle/boots.cpp` has the addresses.

Checked on the host with the 100 % save (2026-12-18), on both guests: left puts the Iron Boots on,
right changes to the Hover Boots, the same key takes them off. The game ignores a second press that
comes too soon: 51 frames after the first it did nothing, 55 frames after it did, the same for the
d-pad and for a touch on slot I.

Which boots is the app's word (`app_boots`), read at each press. EUR and JPN have no address for the
hook yet; the guest says `guest: boots not offered: <why>` and plays on. A recording holds the d-pad
but not the choice, so a replay needs the settings it was played with.

### Poll yield

When the player watches a vision at a Sheikah stone, the game starts a movie thread at priority
0x34. Its state loop (`sub_004946B4`) reads a state byte under a lock. While the byte is above 1,
it branches back with `bhi` at `0x00494BE4`. It makes no kernel call in that wait.

The thread that changes the byte is the main thread at priority 0x30. It sleeps on the virtual
clock, and the virtual clock moves only when no thread can run. The poller can always run, so the
clock never moves and the run hangs.

`poll_patch()` changes the `bhi` into a `bhi` to a stub with the layout of a kernel-call stub. The
stub carries the number `0x100` (`kSvcPollYield`), which no `svc` instruction can have. Its
"site + 4" word is the original branch target `0x004946D8`. The handler `threads_poll_yield()`
gives the CPU to the best ready thread. If no other thread is ready, the clock moves to the next
idle event, and the poller is ready again after that. The loop end (state 0 or 1) is unchanged.
[Kernel and services](05-hle-kernel-and-services.md#threads) explains the parked poller.

The stub is at `0x010FF100`, in the last page of the stub area. The poll yield prints no line, so
the log is the same with it.

### Frame divider lever

The game shows a new picture at most at every second top-screen VBlank. Two instructions hold the
constant 2. The frame start at `0x0041AF74` sets the earliest VBlank for the present to "count +
2". The present at `0x003FD3C4` adds 2 to a frame counter. The lever changes both constants
to 1.

A spike showed that the game logic steps once per picture. So with this lever the game draws 60
pictures a second and also runs twice as fast. The lever is a measuring tool, not a way to play.
It prints `guest: lever divider 1`.

### Full-panel lever

The top screen is 400×240 (5:3). The upper panel of the RG DS is 640×480 (4:3). Without this
lever, the app shows the top screen with black bars above and below.

The camera update of the game (`0x00478DEC`) computes three perspective matrices from a vertical
angle and the aspect 400/240. It stores the vertical scale with one store instruction at three
addresses. The lever changes each store into a `bl` to one stub. The stub stores 0.8 times the
value instead. The view then covers 1.25 times more vertically and the same horizontally: 4:3
instead of 5:3. The game draws this wider view squashed into the same 400×240, and the app
stretches the top screen by 1.25 vertically. Everything that the game computes from these
matrices, the stereo pair included, sees the wider view.

The stub is in the last page of the stub area, at `0x010FF000`. It keeps every register except
`lr`, and saves `s15` on the stack.

The maintainer accepted the full panel on the device on 2026-12-03, and it is part of the app's
default since then. Since 2026-12-04 the default lever mask is 24: the full panel (8) plus a
renderer lever (16). The renderer lever keeps the 2D layer of the top screen at 1:1. [Graphics](06-graphics.md)
explains the renderer side. The guest prints `guest: lever panel` when the full panel is on.

### Picture-in-between lever

Lever bit 10 (`--ei lever 1024` in the app, which then queues the pictures one refresh apart)
asks for it, and a title without the hooks ends the run. The player's game has it offered
instead: the app gives the guest `--interp-offer 1`, the guest places the hooks when the title has
them (`guest: interp offered`, else `guest: interp not offered: <why>` and the game plays on at 30),
and the in-game menu's "Pictures a second" switches the pictures in between on and off while the
game runs (boundary.h `app_interp`, read at each step). The default is on on the RG DDS and off on
the RG DS and the RG DS Plus. The logic still steps at 30 Hz. Each step
is drawn twice: first with the camera and the model matrices half way between the last step and
this one, then as the game draws it. The top screen gets a picture at every VBlank.

In all three decoded images, the main loop calls the draw at `0x00418B88` with a
`bl` at `0x00416398` (checked on 2026-12-24). The sort call at draw offset
`0x28` targets `0x0041AC64` (USA), `0x0041AC88` (EUR) or `0x0041AC3C` (JPN).
`interp_patch()` follows the branch in each image. The other draw offsets and
checked instructions match.

To locate the top VBlank counter, start at each row's `divider_frame`.
The load 12 bytes before it reads the pointer at `divider_frame + 0x10`.
The game reads the word at that pointer plus 8, adds two and stores the
earliest presentation time at renderer offset `0x8C`. This gives the same
counter address, `0x0054CC3C`, in all three images.

The lever sends the main loop's call to a stub, and four
places inside the draw to four more (`interp_patch()`; the stubs are at `0x010FF200`). They carry
numbers from `0x101` on, like the poll yield's. The work is in `runtime/hle/interp.cpp`:

- **Blend.** The draw queue names the models. Their world matrices (one per bone) and the camera
  (eye, projections, view) are kept from step to step in the loader's own memory. A rotation is
  blended as a quaternion, so a fast turn keeps its size. After the picture in between, the true
  values go back.
- **Once a step.** The draw also sorts the queue and runs seven updates (the HUD's, texture
  animations). These run in the picture in between and are left out of the true one. Run twice,
  the game crashed at a scene change. The bottom screen is drawn with the true picture only.
- **No blend.** At a camera cut, without a camera, or when a VBlank has passed already, the step has
  one picture. A model that was put somewhere else is drawn where it is now.
- **Load.** An app that falls behind slows the guest's VBlanks, which the VBlank check misses.
  Three occupied frame slots (`capture_backlog`) or a render thread using at least 90 % of a
  CPU over four steps (`app_busy_us`) start a recovery period. On the Plus the guest also
  checks the audio reserve. With the usual target of 16 blocks, ten or fewer unread blocks
  start recovery even with frame slots free. Eight consecutive clear steps restore the full rate.
  During recovery the Plus can draw an extra picture on alternate game steps if 11–16 blocks
  remain and the CPU check is clear. A busy CPU or low reserve always rules that picture out.
  Without active playback at the tested target, recovery uses one picture per step throughout.
  For comparison, bit 14 of `--lever` disables the alternate pictures during recovery. Bit 13
  disables both uses of the reserve. The audio target, DSP and game clock stay the same.
- **Savestates.** None is made while blended values are in memory. A request waits for the next
  VBlank pair.

The 3D scene of a step reaches the screen one present after the bottom screen's picture. With a
second present in each step the true pictures come one VBlank earlier than without the lever, and
the pictures in between take their old place. Over the boss recording (13184 frames, 2026-12-17, on
the host) all 6402 true top pictures are the same to the pixel: 6375 one VBlank earlier, and 27,
after a step with one picture, at the old place. The bottom screen's picture is the same at each
frame, and so are the save files.

What is drawn from vertices that the game computes itself (particles, some effects), texture
animations and the HUD are not blended: they change every second picture. [Performance](09-performance.md)
has the cost. The guest prints `guest: lever interp`, and `guest: interp …` at the end of a
`--frames` run.

## Differences between the ARM11 and the device CPU

The game was written for an ARM11 MPCore (ARMv6K with VFPv2). The Cortex-A55 runs ARMv6K user
code in AArch32 state with the same results, with one exception.

| Item | ARM11 (3DS) | Cortex-A55 (device) | Effect on the game |
| --- | --- | --- | --- |
| VFPv2 short-vector mode (`FPSCR.LEN`, `FPSCR.STRIDE`) | supported | not supported; the field reads back 0 | none: the game writes `FPSCR` once, with vector length 0 |
| CP15 barriers | native | trapped and emulated by the kernel | rewritten to `DSB`/`DMB` |
| `SWP` | native | trapped and emulated by the kernel (`abi.swp=1`) | none: the game has no `SWP` |
| Thread register (`c13, c0, 3`) | the kernel sets it for the game | owned by the C library | rewritten to a stub |
| `svc` | 3DS kernel call | Linux system call in `r7` | rewritten to a stub |

The spike compared 32 CPU result words between the device and `qemu-arm -cpu arm11mpcore`. The
words covered VFPv2 arithmetic, flush-to-zero and default-NaN mode, conversions and compare flags.
They also covered `SWP`, `LDREX`/`STREX`, the ARMv6 media instructions, long multiply, unaligned
loads, the carry chain and ARM-Thumb interworking. All 32 words were identical in three runs.

The single `FPSCR` write of the game sets flush-to-zero and default-NaN with a vector length of 0.
If a future game version requested short-vector mode, the results would be wrong without any
error. We have no check that would catch that.

The handlers must keep `FPSCR` and `d0`–`d15` unchanged, and `runtime/` is never compiled with
`-ffast-math`. The game's floating-point state is the game's.

## Running on the host

On the development PC, the guest process runs under `qemu-arm`. Always start it through
`tools/run-guest.sh`:

```
sh tools/run-guest.sh <image.elf> <seconds> <guest-binary> [guest arguments]
```

The script does three things:

- It starts `qemu-arm` in a private pid namespace (`unshare -Urpf --mount-proc`). The 32-bit C
  library refuses process ids above 65535, and a desktop Linux gives out larger ones. In the
  namespace, the ids start at 1.
- It ends a guest that runs longer than the time limit. The exit code is then 137, with no named line.
- It prevents core files. A core file of the guest would hold the game memory.

On the device the process id limit is 32768, so the guest runs there without a namespace.

The host and the device give the same log lines for the same run. The first measured runs on
2026-11-25 were identical on both. The only difference is `seccomp=off` on the host. The virtual
clock makes this possible: see [Kernel and services](05-hle-kernel-and-services.md#the-virtual-clock).

## Output contract

The tests read these lines, so their wording is fixed. `docs/guest-process.md` §3 has the full
contract. The most important lines:

| Line | Meaning |
| --- | --- |
| `guest: image exec 0x…+0x… end 0x… entry 0x… stack 0x…` | The game image is mapped |
| `guest: patch svc=N tls=N barrier=N cond_svc_like=N stub_bytes=N` | The counts of rewritten instructions |
| `guest: net seccomp=on\|off` | Whether the safety net is active |
| `guest: enter pc=0x… sp=0x…` | The first game instruction is next |
| `svc 0xNN Name r0=… r1=… r2=… r3=… r4=… lr=… site=…` | One kernel call, with the registers that the game set |
| `guest: STOP unimplemented svc 0xNN Name at site 0x…` | A kernel call with no handler |
| `guest: STOP <reason>` | A handler met a request that we did not make |
| `guest: STOP data abort at pc …` | A fault, see [The fault handler](#the-fault-handler) |
| `guest: END after <n> frames` | `--frames <n>` ended the run |
| `guest: EXIT ExitProcess` | The game ended itself |
| `guest: FAIL <what>: …` | The image or a command-line argument was refused |

The first STOP line of a run names the next work. Implement that request, run again, and read the
next STOP line.

| Exit code | Meaning |
| --- | --- |
| 0 | The game called `ExitProcess` |
| 2 | Load or patch failure, a refused argument, or a frame recording that could not be written |
| 3 | `STOP`: a request with no handler |
| 4 | `END`: `--frames` ended the run |
| 5 | `END`: the app asked the guest to stop |
| 6 | `END`: the app is gone |
| 7 | `END`: the app asked for a savestate load; it starts a new guest |
| 137 | The time limit of `tools/run-guest.sh` killed the guest |
| 139, 135 | `SIGSEGV`, `SIGBUS` after a `data abort` line |

A run of the real game must always pass `--frames`. Without it, only the time limit ends the run,
with exit code 137 and no named line.

## Sources

- `docs/guest-process.md` §1–§9: address space, rewritten instructions, stubs, safety net, call path, output contract
- `runtime/guest/guest.h`: address constants, `GuestCpu` layout and offsets
- `runtime/guest/loader.cpp`: reservation, image checks, mapping order, guest range table
- `runtime/guest/patch.cpp`: bit tests, fixed-bit counts, stub encodings, return trap
- `runtime/guest/entry.s`: `guest_enter`, `svc_common`, `guest_return_trap`, `guest_resume`
- `runtime/guest/trap.cpp`: seccomp filter, `SIGSYS` handler, signal stack size
- `runtime/guest/main.cpp`: start sequence, poll yield, the divider, panel and picture-in-between levers
- `runtime/hle/svc.cpp`: fault handler and its line, `hle_init()` system page fields
- `runtime/hle/interp.cpp`: the picture in between
- `runtime/hle/ipc.h`: lever bits 4, 8 and 1024
- `tools/run-guest.sh`: pid namespace, time limit, no core files
