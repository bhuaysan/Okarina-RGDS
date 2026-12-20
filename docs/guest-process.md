# The guest process — how the game's code runs

This is the working reference for anyone changing `runtime/guest/` or `runtime/hle/`.
Design intent is in `PLAN.md` §4; this file is the facts, the commands and the contracts.
Every statement marked **[measured]** was produced by a command in this repository on
2026-11-25. **[reference]** means the saved documentation page in `docs/reference/` says
so (the page is named). **[from memory]** means it was written down without its source
open and must be confirmed before code relies on it (section 10).

## 1. What it is

The Anbernic RG DS has a 64-bit Android, but its CPU and kernel can execute 32-bit ARM
programs (`docs/spikes/S7-native-aarch32.md`, `S8-app-launch.md`). The game is 32-bit ARM
code. So the game is not translated: its decoded program image is mapped at the same
addresses the 3DS uses and the CPU executes it directly.

```
  64-bit app process (Kotlin + C++)            32-bit guest process  (this document)
  ---------------------------------            ----------------------------------------
  two displays, GLES, audio out, input         build/guest/guest  (static, built by NDK)
  PICA200 command lists -> GLES                  loader    map the image at 0x00100000
        ^                                        patcher   rewrite 3 instruction kinds
        |  shared memory, one hand-over          HLE       answer the game's service calls
        +---- per frame ------------------------ the game's own code, executing natively
```

Both processes exist. On the device the 64-bit app (`app/jni/app.cpp`, `play()`) creates the
boundary file (`runtime/shared/boundary.h`) and starts the guest with `posix_spawn`. On the host
`tools/run-guest.sh` runs the guest alone, and `pica-live` (`runtime/pica/replay/live.cpp`) plays
the app's part: it creates the boundary file and starts the guest as its child.

## 2. Build it, run it

Needs the NDK (`docs/toolchain.md`). All commands from the repository root.

```
sh tools/build-guest.sh                       # -> GUEST BUILD: PASS build/guest/guest
sh tests/guest/build.sh build/guest           # -> GUEST FIXTURES: PASS build/guest
```

Run on the host, always through the runner script. It starts `qemu-arm` inside a private
pid namespace (the 32-bit C library refuses process ids above 65535, and a desktop hands
those out) and kills a guest that runs longer than the limit (exit code 137):

```
sh tools/run-guest.sh build/guest/smoke.elf              # 30 seconds by default
sh tools/run-guest.sh <image.elf> <seconds> <guest-binary>
```

Expected output, exactly **[measured]**:

```
guest: image exec 0x00100000+0x278 end 0x00101000 entry 0x00100000 stack 0x4000
guest: patch svc=7 tls=3 barrier=2 cond_svc_like=1 stub_bytes=212
guest: net seccomp=off
guest: enter pc=0x00100000 sp=0x10000000
svc 0x3d OutputDebugString r0=00100210 r1=0000000a r2=22222222 r3=33333333 r4=44444444 lr=eeeeeee0 site=001000dc
debug: smoke: mid
svc 0x3d OutputDebugString r0=0010021a r1=0000000b r2=9fbe76c9 r3=40fe240c r4=44444444 lr=eeeeeee0 site=001001c0
debug: smoke: cond
svc 0x3d OutputDebugString r0=00100225 r1=00000009 r2=9fbe76c9 r3=40fe240c r4=44444444 lr=001001d0 site=001001f8
debug: smoke: ok
svc 0x03 ExitProcess r0=00100225 r1=00000009 r2=9fbe76c9 r3=40fe240c r4=44444444 lr=001001d0 site=001001d0
guest: EXIT ExitProcess
```

`seccomp=off` is normal under `qemu-arm` (it does not implement the filter) and `seccomp=on`
is what the device prints.

Run the real game (needs the owner's dump; never in CI, never committed):

```
./build/romtool elf "<rom.cci>" --out build/import        # writes build/import/code.elf
sh tools/run-guest.sh build/import/code.elf 30 build/guest/guest \
  --romfs "$(./build/romtool romfs-range "<rom.cci>")" \
  --save-dir build/save --frames 60       # the save data (the default); end after 60 frames
```

Since round 055 the game reaches its main loop and runs on without end (the audio frame and
the VBlank are raised whenever no thread can run, `ROADMAP.md` D9; since round 101 the audio
frame on its own grid of the virtual clock, 204.55 a second, D23). `--frames <n>` ends the run
at the first idle after the `n`th VBlank pair that would queue GX completions or the next pair,
with `dsp: <k> audio frames` and `guest: END after <n> frames` and exit 4;
without it, only the runner's time limit ends the run (exit 137, no named line). **Every
real-program command in a card or a doc passes `--frames`.** With `--frames 60` the run ends
after about 10,500 lines (about 1 MB of log). `--input-script <file>` presses buttons at given
frames (section 11); without it no button is ever pressed and the game stays on its title loop.
`--capture <dir>` records, frame by frame, what the game hands to the GPU into `<dir>/capture.bin`
and `<dir>/index.bin` (`docs/pica-capture.md`); put it under `build/` (1000 frames are 130 MB).
`--audio-out <file.wav>` (round 098) writes every audio frame the DSP's mixer makes as a WAV
file, 32728 Hz, stereo, 16 bits (640 bytes per frame); it prints nothing and changes nothing
else in the run. Since round 101 the audio frame runs on the virtual clock (D23): 204.55 audio
frames per second of the clock. Since round 154 (D33) the clock never passes a VBlank grid point
without raising its pair: when no thread can run, it moves to the earliest of the next grid point,
the next audio frame and the earliest sleeper's or timed wait's wake time, raises what is due there
and looks again, so a sleep across k grid points raises k pairs, each on its own grid point, and the
sleeper still wakes at its own time. 60 frames from boot are 1 s of sound (204 audio frames; until
round 154 the sleeps passed grid points without a pair, ledger A79 and A303, and 60 frames were
1.33 s, 272 audio frames). Grid points the clock passes while no VBlank can be raised (no relay
event yet, or "skip PDC" set) go without one and are not owed later.

Output on 2026-11-25 (the first rounds) **[measured]**, identical on the host and on the device;
`stub_bytes` re-measured on 2026-11-30 (round 150 upkeep, host): the 8-byte trap stub of round 113
adds 8:

```
guest: image exec 0x00100000+0x3c99a8 end 0x005c8000 entry 0x00100000 stack 0x4000
guest: patch svc=326 tls=221 barrier=61 cond_svc_like=1261 stub_bytes=10484
guest: net seccomp=off                    (seccomp=on on the device)
guest: enter pc=0x00100000 sp=0x10000000
svc 0x21 CreateAddressArbiter r0=0fffffe8 r1=00000000 r2=00000000 r3=00000000 r4=0054ab54 lr=00417cc0 site=0041a4a8
guest: STOP unimplemented svc 0x21 CreateAddressArbiter at site 0x0041a4a8
```

That last line is the work queue: the process stops at the first service call that has no
handler and names it. Implement that call, run again, read the next `STOP`.

Run on the device (root shell; the only directory we may use is `/data/local/tmp/oot3ds/`):

```
ADB=$HOME/Tools/android-sdk/platform-tools/adb
$ADB push build/guest/guest build/guest/smoke.elf /data/local/tmp/oot3ds/
$ADB shell 'cd /data/local/tmp/oot3ds && ./guest smoke.elf; echo exit=$?'
```

## 3. Output contract

Tests read these lines (`tests/guest/run.sh`, run by `tests/run.sh` and `tools/preflight.sh`). Do not
change their wording without changing the tests in the same commit.

Options added since this table was written, each with lines of its own: `--lever <mask>` (4 the
frame divider, 8 the panel, 1024 the picture in between (bits 0, 4 to 9, 11 and 12 are the renderer's); `guest: lever …`), `--state-save-at <frame> <dir>`, `--state-load <dir>`
and `--state-saves live|copy` (`guest: STATE saved|loaded|refused …`; `docs/savestate.md`), and
`--svc-trace <file>`. A value any of them refuses ends the run with `guest: FAIL <option>: …`.

| Line prefix | Meaning |
| --- | --- |
| `guest: image …` | the image was mapped; values are from the ELF |
| `guest: patch svc=N tls=N barrier=N cond_svc_like=N stub_bytes=N` | how many sites of each kind were rewritten |
| `guest: net seccomp=on\|off` | whether the safety net (section 6) is active |
| `guest: enter pc=… sp=…` | the game's first instruction is about to run |
| `svc 0xNN Name r0=… r1=… r2=… r3=… r4=… lr=… site=…` | one service call arrived, with the registers as the game set them; `site` is the address of the `svc` instruction; with `--boundary` the lines are kept in memory and only the last 64 are written when the process ends |
| `guest: STOP <reason>` | a handler met something it has no implementation for (an unknown operation, service or command); the process exits |
| `debug: …` | text the game passed to `OutputDebugString` |
| `guest: slow path: unpatched … svc … at …` | a service call came through the safety net; printed once per site |
| `guest: STOP unimplemented svc 0xNN Name at site …` | no handler; the process exits |
| `guest: STOP data abort at pc 0x… (guest code\|host code), address 0x…, lr 0x…, thread slot <n> (SIGSEGV\|SIGBUS)` | (round 239) the kernel sent a fault: `pc` and `lr` of the faulting instruction, `address` the fault address (`si_addr`), the slot of the thread that held the guest lock (0 the main thread); "guest code" is a `pc` inside `0x00100000`–`0x40000000`. The process then dies by that signal as before (exit 139 or 135), with no `atexit` handler run |
| `guest: EXIT ExitProcess` | the game ended itself |
| `guest: FAIL load: …` / `guest: FAIL patch: …` | the image was refused; the reason follows |
| `guest: FAIL romfs: …` | the `--romfs <file>:<offset>:<size>` argument was refused (malformed, or the range is not inside the file) |
| `guest: FAIL save-dir: …` | the `--save-dir <dir>` argument was refused (empty or too long); a second `--romfs` or `--save-dir`, or an unknown option, prints the usage line instead |
| `guest: FAIL frames: not a whole number from 1 to 999999999` | the `--frames <n>` argument was refused; a second `--frames` prints the usage line instead |
| `guest: FAIL input-script: …` | the `--input-script <file>` argument was refused: the file cannot be read or is 16777216 bytes (16 MiB; 1 MiB before round 150) or more, a line or an anchor is malformed, no line is left, or a RomFS anchor names no file (section 11); a second `--input-script` prints the usage line instead |
| `guest: record-input <file>` | `--record-input <file>` was given: the file is made anew (`fd:3` is an open descriptor instead, the pipe of the app on the Plus) and receives the input HID takes from the app (section 11, "Recording"); `guest: FAIL record-input: …` when it cannot be made or `--input-script` or `--state-load` is given too (then it is not made) |
| `guest: gx frame <n> lists <c> hash <h>` | `--gx-hash <k>` was given (round 150): every `k` frames, the GX fingerprint, the `c` command lists the game had handed to the GPU by frame `n` (ProcessCommandList) and the FNV-1a hash of their bytes in order; `--record-input` writes the same as `# frame <n> gx <c> <h>` every 600 frames, and `tools/recording.sh replay` compares the two. `guest: FAIL gx-hash: …` refuses a `k` that is not 1 to 1000000 |
| `guest: capture <dir>` | `--capture <dir>` was given: the recording is open, just before `enter`; the only line the option adds |
| `guest: FAIL capture: …` | `--capture <dir>` was refused (an empty name, the directory cannot be made, the files cannot be created), or the recording could not be written (then the exit code is 2 whatever ended the run); a second `--capture` prints the usage line instead |
| `dsp: <k> audio frames` | `--frames <n>` was given: the line before `guest: END`, the audio frames raised in the run (round 101, ledger A301); 0 when no DSP was started |
| `guest: END after <n> frames` | `--frames <n>` was given and the game has run `n` frames: the first time no thread could run after the `n`th VBlank pair at which GX completions or the next pair would be raised (the audio frames due before that are raised first; ledgers A78, A301); the process exits. A `STOP` for that idle (A70) comes first |
| `guest: boundary <file>` | `--boundary <file>` was given (round 078): the boundary file the app made (`runtime/shared/boundary.h`, ROADMAP D17) is mapped and accepted, just before `enter`; each frame record (`docs/pica-capture.md`) is published into its frame queue, the guest waiting while the three slots are full; since round 103, when the app said it reads the audio ring (`audio_consumer`), each audio frame of the mixer goes into that ring too, the guest waiting at the audio frame's idle while the high-water mark's frames (8, 39 ms) are unread, and dropping frames, counted, after a wait timed out with the app alive until the app reads again (ledger A307-A309) |
| `guest: MEASURE frames <a>-<b>, mean ms per frame: …` | `--measure <n>` was given (round 089) with `--capture` or `--boundary`: every `n` frames, the guest's wall time per frame split into the game (its code and every other service call), the heap compare, the copies into the frame record, the `capture.bin` writes, the wait for a free slot and the copy into it, with the GX commands, pages compared, write faults and record bytes per frame. The times differ run to run; without the option no such line is printed. `guest: FAIL measure: …` refuses a value that is not 1 to 100000 |
| `guest: FAIL boundary: …` | `--boundary <file>` was refused: the file cannot be opened, is not the size this build expects, cannot be mapped, or its identity or sizes are not this build's; a second `--boundary` prints the usage line instead |
| `guest: END the app asked to stop after <n> frames` | `--boundary`: the app set `app_request` to stop, seen at a publish or (round 103) at the audio ring's wait; `n` frames were published; the process exits |
| `guest: END the app is gone after <n> frames` | `--boundary`: a wait on the full ring, or (round 103) on the audio ring, timed out and the app's lock on the file was released (the app died); the process exits |
| `guest: END the app asked for a load of <dir> after <n> frames` | `--boundary` (round 185): the app asked for a load of a savestate; the guest answered it and ends so that the app starts a new guest with `--state-load <dir>` (`docs/savestate.md`, "Over the boundary") |
| `guest: STOP boundary: frame <k> is <n> bytes, a slot holds <m>` | `--boundary`: a frame record does not fit a slot; nothing of it is published |
| `guest: STOP boundary: audio_read <r> is not within the ring behind audio_written <w>` | `--boundary` (round 103): the app's audio index is ahead of the guest's or more than the ring behind it; nothing more is written |

| Exit code | Meaning |
| --- | --- |
| 0 | the game called `ExitProcess` |
| 2 | load or patch failure, a refused option, or a recording (`--capture`) that could not be written |
| 3 | `STOP`: a service call without a handler |
| 4 | `END`: `--frames` ended the run |
| 5 | `END`: `--boundary`, the app asked the guest to stop |
| 6 | `END`: `--boundary`, the app is gone |
| 7 | `END`: `--boundary`, the app asked for a load (round 185) |
| 137 | `tools/run-guest.sh`'s time limit killed the guest (no named line) |

## 4. Address space

The guest process reproduces the 3DS user address space one to one. The loader itself is
linked at `0x60000000` so that nothing of ours sits below `0x40000000`.

| Range | What | Who maps it | State |
| --- | --- | --- | --- |
| `0x00100000`–`0x005C8000` | the program: `.text` R+X, `.rodata` R, `.data`+bss RW | `loader.cpp`, from the ELF's `PT_LOAD`s | **[measured]** |
| `0x01000000`–`0x01100000` | our stubs (section 5), 1 MiB (`kStubSize`), R+X (mapped RW while patching, then `mprotect`ed) | `patch.cpp` (`apply_patches`) | **[measured]**; not in the range table (`loader.cpp`, `guest_range_add`), so `guest_range_ok` never accepts a guest pointer into it |
| `0x08000000`–`0x10000000` | heap, committed by the game through `ControlMemory` (commit, fixed page-aligned address inside the range); read-only or read-write as the game asks (permission 1 or 3) | `svc_memory.cpp`, `svc_control_memory` (`kHeapBase`, `kHeapEnd`) | **[reference]** Memory layout |
| `0x0FFFC000`–`0x10000000` | main-thread stack, 0x4000 bytes, ends at `0x10000000` | `loader.cpp`; size from the ELF's `PT_GNU_STACK` | size **[measured]**; address **[reference]** Memory layout ("0x10000000-StackSize") |
| `0x10000000`–`0x14000000` | shared memory blocks: GSP's at `0x10000000` (0x1000 bytes, read-write), HID's (0x1000 bytes, read-only for the game) at the address the game gives; each block is mapped once, anywhere in the range | `svc_memory.cpp`, `svc_map_memory_block` (MapMemoryBlock); the blocks come from `ipc_gsp.cpp` (RegisterInterruptRelayQueue) and `ipc_hid.cpp` (GetIPCHandles); the owners write HID's page with `mprotect` around the write | **[reference]** Memory layout |
| `0x14000000`–`0x1C000000` | linear heap, committed through `ControlMemory` with the linear flag (address 0 only); read-only or read-write as the game asks; handed out upwards from `0x14000000`, never reused after a free | `svc_memory.cpp`, `svc_control_memory` (`kLinearBase`, `kLinearEnd`, `g_linear_next`) | **[reference]** Memory layout |
| `0x1F000000`–`0x1F600000` | VRAM (0x600000 bytes), read-only for the game, zero-filled; only GSP writes it (RequestDMA), ledger A76 | `ipc_gsp.cpp` (`gsp_vram_map`, from `hle_init()`) | **[reference]** Memory layout; read-only: the game's exheader |
| `0x1FF00000`–`0x1FF80000` | DSP memory, 0x80000 bytes, read-write, zero-filled; mapped when LoadComponent is answered (not at start) | `ipc_dsp.cpp` (`dsp_memory_map`, called from the LoadComponent handler) | **[reference]** Memory layout |
| `0x1FF80000` | configuration memory, one page, read-only | `loader.cpp`, zero-filled until `hle_init()` writes fields | **[reference]** Memory layout, Configuration Memory |
| `0x1FF81000` | shared page, one page, read-only | `loader.cpp`, zero-filled; `hle_init` writes DATETIME_0 (`+0x20`) | **[reference]** Memory layout |
| `0x1FF82000` | thread-local blocks, 0x200 bytes per thread (eight per page), `kMaxThreads` (16) of them; the main thread has the first. In each block the service-request buffer is at `+0x80`, 0x100 bytes | `loader.cpp`, `kTlsArea` (two pages) | **[reference]** Memory layout, Thread Local Storage ("Number of threads * 0x1000 / 8") |
| `0x60000000`– | the loader and its C library | the kernel | **[measured]** |

All seven regions the game needs map at their exact addresses on the device **[measured]**
(spike S7). The whole range `0x00100000`–`0x40000000` is reserved with `PROT_NONE` before
anything else is mapped, so a stray allocation can never land inside it.

The constants are in `runtime/guest/guest.h`. Use them; never write an address literal.

## 5. The three rewritten instruction kinds

The game contains three kinds of instruction that cannot run as they stand. `patch.cpp`
rewrites them once, at load time, before `.text` is made read-only.

| Kind | Bit test on the instruction word `w` | Sites in the game **[measured]** | Replaced by |
| --- | --- | --- | --- |
| service call `svc N`: unconditional with any `N < 0x80`, or conditional with `0 < N < 0x80` | `(w & 0x0FFFFF80) == 0x0F000000` and `w >> 28 != 15`, and (`w >> 28 == 14` or `(w & 0x7F) != 0`) | 326 (322 unconditional, 4 conditional) | `b<cond> stub`; the stub enters `svc_common` |
| thread-register read `mrc p15, 0, Rt, c13, c0, 3`, any condition | `(w & 0x0FFF0FFF) == 0x0E1D0F70` and `w >> 28 != 15` | 221 (53 conditional) | `b<cond> stub`; the stub loads `g_cpu.guest_tls` into `Rt` |
| CP15 barrier `mcr p15, 0, Rt, c7, c10, 4` or `…, 5`, any condition | `(w & 0x0FFF0FDF) == 0x0E070F9A` and `w >> 28 != 15` | 61 (1 conditional) | in place: `0xF57FF04F` (DSB) or `0xF57FF05F` (DMB) |

Why each one:

- **`svc N`**: on this kernel a 32-bit `svc` ignores `N` and runs the Linux system call
  whose number happens to be in `r7`. It does not fault. It does something arbitrary.
- **thread register**: the game expects it to hold its thread-local block. In this process
  the C library owns that register.
- **barriers**: they work untouched, but the kernel traps and emulates each one (about
  0.4 µs). The replacement is what the CPU executes natively.

Not rewritten, on purpose:

- **A conditional `svc 0`.** The word `0x3F000000` is `svclo #0` and also the float `0.5`;
  `0xBF000000` is `svclt #0` and `-0.5`. The game's literal pools contain 1261 such words
  and nothing else of that shape **[measured]**, and the 3DS has no service call 0. They
  are counted as `cond_svc_like` and left alone.
- **Nothing in Thumb.** No `svc N; bx lr` pair exists in Thumb form in this game
  **[measured]**.

Stub for one service-call site (six words, generated at run time):

```
stub+0x00  push {lr}                 0xE52DE004
stub+0x04  ldr  lr, [pc, #0]         0xE59FE000    loads the word at stub+0x0C
stub+0x08  blx  lr                   0xE12FFF3E    lr becomes stub+0x0C
stub+0x0C  .word &svc_common
stub+0x10  .word site + 4            where the game resumes
stub+0x14  .word N                   the service-call number
```

Stub for one thread-register read into `Rt` (three words):

```
stub+0x00  mrc  p15, 0, Rt, c13, c0, 3     reads the C library's thread pointer
stub+0x04  ldr  Rt, [Rt, #offset]          offset of g_cpu.guest_tls from that pointer
stub+0x08  b    site + 4
```

The synthetic program `tests/guest/smoke.s` contains one of every kind and checks the
result itself; `tests/guest/run.sh` asserts the counts `svc=7 tls=3 barrier=2 cond_svc_like=1`.

One more word is rewritten, after these and after the savestate's image hash (so states are the
same with it), by `main.cpp`'s `poll_patch` (round 200, ROADMAP D48, which amends D30): the game's
movie thread (a Sheikah stone's vision) polls its state byte in `sub_004946B4` without a service
call, `bhi 0x004946D8` at `0x00494BE4`. It becomes `bhi` to a stub of the service-call layout
whose number is `0x100` (`kSvcPollYield`, which no `svc` instruction carries) and whose "site + 4"
word is the branch target: `threads_poll_yield` lets the best ready thread run, or with none the
clock moves on to the next idle event, after which the poller is ready again. A game image whose
word there differs is refused by name; an image without code there (the synthetic programs) is
left alone; `tests/guest/poll_yield.h` puts a copy of the loop there for `t_poll_yield` and
`f_poll_yield`.

## 6. The safety net

`trap.cpp` installs a seccomp filter: any system call issued from an instruction address
inside `0x00100000`–`0x40000000` is turned into the signal `SIGSYS`. The handler reads the
number from the `svc` instruction and calls the same `svc_dispatch()` as the fast path.

- Cost on the device: about 6 µs per call, against about 6 ns for a rewritten site
  **[measured]**, so it is a net and not a path. Each site that uses it prints one
  `guest: slow path:` line.
- It does not exist under `qemu-arm` (`seccomp=off`). A host test must therefore never
  execute an unpatched `svc`.

With `--capture` or `--boundary` there is a second signal handler (round 089): `capture.cpp`
write-protects the pages of the linear heap that a compare found equal to the recording, and
its SIGSEGV handler (SA_ONSTACK, on the same per-thread signal stacks) makes a page writable
again at its first write and marks it for the next compare. Any other fault goes to the action
that was there before, so a write to VRAM, HID's block or a freed page still ends the process
(exit 139). A handler that lets the kernel write into guest memory (a system call with a guest
output buffer, like FSFile Read's `pread64`) must call `capture_will_write()` first: the kernel
does not fault on a read-only page, it fails with EFAULT (ledger A217).
Round 239: every run has a handler for SIGSEGV and SIGBUS (`svc.cpp` on_fatal, installed by
`fault_stop_install()` before the capture's), which names a fault with its `guest: STOP data abort`
line and then puts the default action back, so the instruction faults again and ends the process
by the signal (exit 139). The capture's handler hands a fault that is not its own to it.
With `--measure` (round 151) the handler times itself: the faults it let through and their
time per block, at the `guest: MEASURE` line's end ("in the game: dsp ... ms per frame, the
write-fault handler over the block: N faults, U us"; the per-frame "write faults" figure
before it is their mean), with the DSP's audio frames' time; without `--measure`
it reads no clock.
Round 164 adds a second line per block, `guest: MEASURE faults frames <a>-<b>, per frame: …`
(`--measure` only; the first line is unchanged): faults, distinct pages faulted, re-faults (a page
that faulted earlier in the same frame, after a re-guard between GX commands), distinct pages
adjacent to an earlier faulted page of the frame, the hot pages (distinct pages that also
faulted in the previous frame, with their share), and the re-guard's `mprotect` calls, pages,
multi-page calls, bridgeable calls (the call starts at most 8 pages after the compare's previous
one, over pages that are all guarded: one call could have covered both) and time (the compare
stage's total keeps that time). A frame is the span between two `capture_frame` calls.

## 7. Writing a service-call handler

Every guest `svc N` arrives in `svc_dispatch()` (`runtime/hle/svc.cpp`) with the thread's
registers in a `GuestCpu`. The table of calls is `runtime/hle/svc_list.inc`.

To implement call `0xNN`:

1. In `runtime/hle/svc_list.inc`, change its line from `SVC_TODO(0xNN, Name)` to
   `SVC(0xNN, Name, svc_name)  // <stubbed|partial|done>: <limits>` — the status lives on that
   line (ROADMAP D28; a new service gets `// HLE-STATUS [<name>] <status>: <limits>` in its
   `ipc_*.cpp`).
2. Write `void svc_name(GuestCpu* cpu)` in a `.cpp` file in `runtime/hle/`. If it is a new
   file, add it to the compiler line in `tools/build-guest.sh`. Declare the function in
   `runtime/hle/svc_handlers.h`, next to the other handlers.
3. Read arguments from `cpu->r[0]` … `cpu->r[4]` exactly as `docs/hle-services.md` lists
   them for that call. Write results to `cpu->r[0]` (the result code, `0` = success) and
   `cpu->r[1]` (the output value, when the call has one). Touch nothing else.
4. Write its test as a C file in `tests/guest/` (next paragraph). `docs/hle-services.md`
   changes only when a register or call site is newly read off the game's code.

**Tests are C programs that run inside the loader**, built on `tests/guest/guest_test.h`.
Its header comment is the manual; the short version:

| File name | Must do | `tests/guest/run.sh` prints |
| --- | --- | --- |
| `t_<name>.c` | make real service calls with `svc_call()`, `CHECK()` the answers, end with `PASS("<name>")` | `ok:   guest test <name>` |
| `s_<name>.c` | ask for something that has no implementation; the loader must stop it (exit 3) before its `PASS`; line 1 is `// expect-stop: <text>`, which must be on the STOP line | `ok:   guest program s_<name> is stopped as it must be` |
| `x_<name>.c` | fail a `CHECK` on purpose | `ok:   guest program x_<name> fails as it must` |
| `c_<name>.c` | print `VRAM read`, then write memory the game may only read (or read through null); the host must kill it (exit 139) before its `PASS`, after exactly one `guest: STOP data abort … (guest code) …` line; a line 1 `// expect-stop: <text>` must be on that line too | `ok:   guest program c_<name> is killed as it must be, after its data abort line` |

| `f_<name>.c` | never end by itself; line 1 is `// frames: <n>`, and `--frames` must end it (exit 4) | `ok:   guest program <name> runs until --frames ends it` |
| `b_<name>.c` | an `f_` program that needs the boundary's input block | run by `tests/boundary/` |

Adding a file is all it takes; `tests/guest/run.sh` picks up every `t_*.c`, `s_*.c`, `x_*.c`, `c_*.c` and `f_*.c`.
Set-up that must happen before the game's first instruction goes into `hle_init()`
(`runtime/hle/svc.cpp`), which runs while the two system pages are still writable.

Rules, each of which exists because breaking it produces a crash far from its cause:

- **Never read or write through a pointer the game passed without `guest_range_ok(addr,
  len)` first.** It returns false for anything this process has not mapped for the guest.
  On false, return an error result; do not touch the memory. **Before writing** into such a
  buffer, also check `guest_range_writable(addr, len)` and stop by name when it is false: the
  program's code, the system pages and VRAM are registered but read-only, and a write there
  kills the host process (card 071).
- **Every region the HLE maps for the guest must be registered with
  `guest_range_add(addr, len, writable)`**, or the next handler will refuse pointers into it;
  `writable` is the protection the game will have there, not the one the HLE has while it
  sets the region up.
- **A handler changes only its documented result registers.** `entry.s` restores every
  other register, the flags, `FPSCR` and `d0`–`d15` from `GuestCpu` when the handler returns.
- **A call the game makes that has no handler stops the process.** Never return a made-up
  success to "get further"; a wrong answer shows up thousands of instructions later. The
  same holds inside a handler: an operation, a service or a command you have no
  implementation for ends in `hle_stop("…")` (declared in `runtime/hle/svc_handlers.h`).
- **Result codes**: bit 31 set means failure (the game tests exactly that bit after most
  calls **[measured]**). `0` is success.

A minimal handler, complete:

```cpp
// svc 0x28 GetSystemTick: no arguments; returns a 64-bit tick count in r0 (low) and r1 (high).
void svc_get_system_tick(GuestCpu* cpu) {
  const uint64_t ticks = threads_system_tick();
  cpu->r[0] = uint32_t(ticks);
  cpu->r[1] = uint32_t(ticks >> 32);
}
```

## 8. How a service call travels (for whoever touches `entry.s`)

1. The game reaches a rewritten site and branches to its stub.
2. The stub pushes `lr`, loads `&svc_common` and calls it; `lr` now points at the stub's
   three literal words.
3. `svc_common` stores `r0`–`r12`, `sp`, `lr`, the flags, `FPSCR` and `d0`–`d15` into this
   thread's `g_cpu`, sets `g_cpu.pc` to `site + 4`, switches `sp` to `g_cpu.host_sp` and
   calls `svc_dispatch(&g_cpu)`. The guest stack is only 16 KiB **[measured]**, which is why
   handlers never run on it. At most 12 bytes of guest stack are used, briefly.
4. On return it restores everything from `g_cpu` and jumps to `g_cpu.pc`.

`GuestCpu`'s field offsets are used by the assembly. `guest.h` pins them with
`static_assert`; `entry.s` repeats them as `.equ`. Change both or neither.

A thread starts in `guest_enter` with `lr` = `0x01000000`, the main thread included: the first
stub of the stub area (`kStubBase`), which `patch.cpp` fills with a jump to `guest_return_trap`
(also in `entry.s`). The address is fixed so that the copies the game pushes onto its stacks in
the linear heap are the same in every guest build (round 113; before, `lr` was the trap's own
address in the loader's text, and every recording's heap changed with the guest's layout,
review 190 finding 1). The reference gives a new thread only `sp` and `r0`
(Multi-threading, CreateThread), so a thread that returns from its entry function instead of
calling ExitThread lands there and stops with `guest: STOP guest thread returned from its
entry 0x…` (round 024). `guest_enter` keeps the entry address in the word at `g_cpu.host_sp`
for that line, and writes it once into the word just below the guest's stack top, from
where it jumps to it.

## 9. What is not done, and what is not proven

- **The game's first eleven service calls are known** (measured 2026-11-25 with a
  throwaway build of rounds 016-020, identical on host and device): CreateAddressArbiter,
  GetResourceLimit, GetResourceLimitCurrentValues, CloseHandle, ControlMemory twice,
  DuplicateHandle, ConnectToPort `srv:`, two requests to `srv:`, then **CreateThread**,
  where that build stopped. All of them have handlers today (`python3 tools/hle-status.py`).

- **Threads** follow `PLAN.md` §4.3: one host thread per guest thread, one guest thread
  running at a time, the lock handed over only inside a service call
  (`runtime/hle/threads.cpp`). Not modelled: a higher-priority thread woken from outside the
  game's own calls (risk R13). The wakes from outside are the VBlank and the audio frame:
  when no thread is ready and the next grid point comes first (since round 154 also while
  a thread sleeps, D33), GSP queues interrupts 2 and 3 and signals the
  game's relay event (ledgers A69, A70); when no thread is ready and the DSP's next audio
  frame is due before every other event (a sleeper's wake time, the next VBlank), the DSP runs
  that frame and its registered event is signalled (round 101, D23, ledgers A299-A302); with
  nothing to wake, the run stops. At most `kMaxThreads` (16) threads, one
  thread-local block each (card 071, ledger A139).
  At thread start the guest can see the entry address in the word at `stack_top - 4`, and
  `lr` points at the return trap's stub (`0x01000000`, round 113), not at guest code.
- **Configuration memory and shared page** are mapped zero-filled; `hle_init` writes the
  configuration page's APPMEMALLOC (`+0x40`) and the shared page's DATETIME_0 (`+0x20`, round
  087, ledger A214/A215). The game reads other fields; which ones is not known yet.
- **Preservation of `d0`–`d15` across a call is implemented but not proven by a test**: a
  build that skips the restore still passes, because no current handler disturbs those
  registers. The flags and the core registers are proven (a build that skips either fails).
- **VFP short-vector mode** does not exist on this CPU. The game's single `FPSCR` write
  does not request it **[measured]**; if that ever changes, the results will be wrong
  silently.
- **Three rewritten words lie outside every block `romtool cfg` recovers** (two `svc`, one
  barrier). An independent reviewer judged them to be code inside functions the block
  recovery does not reach. Nothing has run into them.
- **On the host there is no safety net** (`seccomp=off`). A `svc` that the patcher missed
  would execute as a Linux system call there and as a slow-path call on the device, so a
  run that prints a `slow path` line on the device is one the host cannot reproduce.

## 10. Sources: what is confirmed, what is not

The owner saved the documentation pages into `docs/reference/` on 2026-11-25. Read a page
there before relying on a fact; a fact that is not there yet is saved there first (WebFetch)
and cited from there (`AGENTS.md` §1).

Checked against those pages and found correct: the user address map of section 4 (Memory
layout), the thread-local block layout (Thread Local Storage), configuration memory
`+0x40` = application memory size, 64 MiB for a retail unit (Configuration Memory, Memory
layout), the request header layout and the service manager's request headers (IPC,
Services), the result code for an invalid handle (SVC), the two handle aliases (SVC), the
names and argument lists of every kernel call in `docs/hle-services.md` (SVC), the
scheduler rules behind `PLAN.md` §4.3 (Multi-threading), and `ControlMemory`'s operation
and permission values, including that the linear heap grows upwards (Memory Management).

**Still [from memory]** — the saved pages do not contain them:

- that resource-limit name 1 means committed memory. The heap size the game derives from
  our answer is consistent with it (ledger A36).
- the header word of each service *reply* (the request headers are confirmed).

A second, always-available source is the game itself: the code around a `svc` shows which
registers it loads before the call and which it reads after. That is how the register
columns in `docs/hle-services.md` were verified. To look at a site (local analysis only,
never paste the output into a doc or a commit message):

```
llvm-objdump -d --triple=armv6k --mattr=+vfp2 --no-show-raw-insn \
  --start-address=0x<site-36> --stop-address=0x<site+28> build/import/code.elf
```

## 11. The input script (`--input-script`)

Input in P2 is a scripted, deterministic button sequence (`ROADMAP.md` D12, ledger A81). The
file is plain text, smaller than 16 MiB (round 150; 1 MiB before), with as many lines as it holds
(round 113; up to then 256 lines and 16383 bytes); lines end with a line break. An empty line, or one that
starts with `#`, is skipped. Every other line is

```
<frame> <buttons>
<frame> <buttons> CPAD <x> <y>
<frame> <buttons> TOUCH <x> <y>
<frame> <buttons> CPAD <x> <y> TOUCH <x> <y>
<frame> <buttons> [CPAD <x> <y>] GYRO <yaw> <pitch> <roll> [TOUCH <x> <y>]
<frame> <buttons> [CPAD <x> <y>] [GYRO <yaw> <pitch> <roll>] GRAV <x> <y> <z> [TOUCH <x> <y>]
```

- `<frame>`: a decimal number from 1 to 999999999, above the previous line's. Frame `k` is the
  `k`th VBlank pair (the frames `--frames` counts).
- `<buttons>`: `none`, or button names joined by `+`, each at most once, with no spaces:
  `A B SELECT START RIGHT LEFT UP DOWN R L X Y` (the PAD bits 0-11 of `docs/reference/HID
  Shared Memory - 3dbrew.html`, in that order).
- `CPAD <x> <y>` (round 085, optional, after one space): the circle pad, `<x>` and `<y>` each an
  optional `-` and a decimal from 0 to 156 (the page's range, "approximately -0x9C(bottom/left)
  - 0x9C(top/right)"), so `x` is right and `y` is up. A line without it centres the pad. The game
  reads a pad within 40 of the centre as centred (ledger A200).
- `TOUCH <x> <y>` (round 123, optional, after one space, after `CPAD` when both are given): the
  bottom screen touched at pixel (`<x>`, `<y>`), `<x>` 0 to 319 and `<y>` 0 to 239, each 1 to 3
  decimal digits, (0, 0) at the screen's top left as the app maps a touch (A180). A line without
  it leaves the screen untouched. A script with at least one `TOUCH` writes the touch section at
  every frame exactly as the app's samples do (the same code, below: the entry with X, Y and the
  byte 1 while touched, all zero while not); a script without one writes no touch section, as
  before. `TOUCH up` (round 150): untouched, as a line without `TOUCH`, but the script then
  writes the touch section, as a recording needs ("Recording" below).
- `GYRO <yaw> <pitch> <roll>` (round 210, optional, after one space, after `CPAD` and before
  `TOUCH`): the device's turn in each frame from the line's on, each axis an optional `-` and 1
  to 10 decimal digits, a signed 32-bit value in 2^-16 degree, in the player's axes of
  `runtime/shared/boundary.h` ("Motion": yaw to the left, pitch the far edge up, roll clockwise
  as the player sees it). Held like the circle pad, so a steady turn is one line; a line without
  it turns nothing. The guest logs `guest: input frame <n> gyro <yaw> <pitch> <roll>` at each frame
  where the turn becomes non-zero or zero (the device starts or stops turning), with the script
  and with the app's angles alike; changes in between are not logged (a held device's sensor
  changes the turn at nearly every frame), but `--record-input` records each.
  While the game has the gyroscope enabled, HID writes each frame's turn into the gyroscope
  ring as the game integrates it (`runtime/hle/ipc_hid.cpp` gyro_frame, spike S26): per VBlank
  pair, for each axis with a value an entry of that axis alone followed by a 0 entry (two 0
  entries when none has one); the value is the one whose turn in the game (S26's atan model) comes
  closest to what is pending, and that turn, not the value times 0.01 degree, leaves the carry.
  Turns while the game has it disabled are dropped, and so is the carry at its Enable.
- `GRAV <x> <y> <z>` (round 214, optional, after one space, after `GYRO` and before `TOUCH`):
  the device's gravity from the line's frame on, each axis an optional `-` and 1 to 5 decimal
  digits within ±32767, in the units and frame of `runtime/shared/boundary.h` ("Motion": 512 a
  g, x right, y up the lower screen, z out of it, the accelerometer's sense: lying flat is
  `0 0 512`). Held like the circle pad; a line without it gives no gravity. With a gravity HID
  writes one accelerometer entry each frame, enabled or not, in the game's axes (word 0 = x,
  1 = -z, 2 = -y; `runtime/hle/ipc_hid.cpp` accel_frame), and signals the accelerometer's event
  only while the game has it enabled; without one, as before round 214 (zeros, only while
  enabled). The guest logs `guest: input frame <n> gravity <x> <y> <z>` where the gravity starts
  or stops being given, with the script and the app's samples alike.

**HOME and the shell (round 132).** A line can also be `<frame> HOME` or `<frame> SLEEP` (after
an anchor `+<frames> HOME`, `+<frames> SLEEP`), nothing after the word. At that frame (like every
line, once the game has mapped HID's shared memory) the system's notification for the
application is queued with APT and the notification event of APT Initialize is signalled:
`HOME` is NOTIFICATION_HOME_BUTTON_1 (a press of the HOME button), `SLEEP` is
NOTIFICATION_SLEEP_QUERY (the shell closed); `docs/reference/NS and APT Services - 3dbrew.html`,
"Notification". The buttons, the circle pad and the touch stay as the line before left them. A
notification before the game's APT Initialize, or a second one before the game has asked for
the first (InquireNotification), stops by name. Round 150: a `HOME` or `SLEEP` line may have the
frame of the line of buttons before it (not of another event); it is then taken after that line.
Since round 135 the Home Menu and the shell
answer at once: after HOME the game's JumpToHomeMenu is answered by the Home Menu's wake-up
(COMMAND_WAKEUP_BY_PAUSE), after SLEEP its ReplySleepNotificationComplete by
NOTIFICATION_SLEEP_AWAKE; the DSP sleeps and wakes with it, and the game runs on
(`tests/rom/checks/home-pause-resume.sh`, `sleep-pause-resume.sh`).

The buttons and the circle pad of a line are held from its frame until the next line's frame;
before the first line nothing is held. A press is therefore two lines, e.g. `100 START` and
`106 none`. A malformed line, `CPAD`, `GYRO` and `TOUCH` parts included, is refused with the message about
`"<frame> <buttons>"`.

**Anchors (round 113).** A frame counted from the start moves with every change of the run's
timing before it (a longer load, another order of audio frames). An anchor line names something
the game asks of our own handlers, and the lines after it count their frames from the frame at
which that is seen:

```
@ open /<name>          the game's next OpenFile of the save file /<name> (ipc_fs.cpp)
@ romfs /<dir>/<file>   the game's next FSFile Read of the RomFS that touches any byte of that
                        file, found by name in the image's own directory and file tables
                        (docs/reference/RomFS - 3dbrew.html, "Level 3 Format")
+<frames> <buttons>     a line after an anchor: held from the anchor's frame plus <frames>
```

- Lines before the first anchor are absolute, as above, so a script without anchors runs as it
  always did; every line after an anchor is `+<frames>` (1 to 999999999, rising within the
  anchor, `CPAD` as above). A `+` line before the first anchor, an absolute line after one, a
  script that ends with an anchor, or a RomFS file that `--romfs`'s image does not hold is
  refused before the game starts (without `--romfs` no RomFS read can come, so the file is not
  looked up).
- An anchor is watched only once every line before it is held and the anchor before it was seen;
  an event before that does not count, and one event sees one anchor. "The next" open or read is
  therefore the first one after the press that leads to it.
- The frame an anchor is seen at is the VBlank pairs raised when the game makes the request (the
  counter `--frames` uses), so `+1` is the next frame. Since round 154 (ROADMAP D33) a
  thread's sleep across k VBlank grid points raises k pairs, so a sleep inside a load does move the
  frame count; before it a sleep raised none (ledger A79, review 201). The guest prints `guest: input anchor <k>
  open|romfs <name> at frame <n>` when it sees anchor `k`. An anchor never seen holds the last
  line before it for the rest of the run, and at the end the guest prints `guest: input anchor
  <k> open|romfs <name> never seen; <n> script lines not held` (`ipc_hid.cpp`
  hid_input_report_unseen).
- In the run of `docs/input/sword.input` the game reads every RomFS file whole, at offset 0, when
  it loads it; a load reads several files over up to 18 frames, so an anchor on a file late in a
  load absorbs more of that load's length than one early in it.

**Recording (round 150, ROADMAP item 104).** `--record-input <file>` (with `--boundary`, never
with `--input-script` or `--state-load`: a recording replays from the start; a savestate saved
while it records goes on recording, docs/savestate.md) writes the input HID takes from the app's samples as a script of this
section that replays it: a line at the first frame HID writes and at every frame whose buttons
(the latch applied), circle pad, touch or gyroscope turn (round 210: the difference of the app's
accumulated angles to those of the sample before, as `GYRO`) or gravity (round 214, `GRAV`) differ from the line before, the first with `TOUCH`
(`TOUCH up` when untouched: the app's samples write the touch section from the first frame on);
the app's `HOME` or `SLEEP` at the frame APT took it, after that frame's line; every OpenFile of
the save archive as an anchor `@ open /<name>`, written once a line follows it, the lines after
it counted from it; a mark of the player (the app's L3, the boundary's `app_mark`) as the comment
`# mark <k> at frame <n>`, which the log also prints as `guest: input mark <k> at frame <n>`; and
the run's last frame as `# end at frame <n>`, the replay's `--frames`
(missing when the guest was killed: then `# frame <n> gx <c> <h>`, written every 600 frames, says
how far it got at least, with the GX fingerprint at that frame, `--gx-hash` above). The file is line-buffered. Replayed with `--input-script`
and the save as it was before the run, the program sees the same HID bytes at every frame
(`tests/guest/b_hid_record.c`). The anchors keep a replay on another build in step across loads
of the save; RomFS reads are not anchored.

What the guest does with it: at the idle of every VBlank pair, after the relay event, once the
game has mapped HID's shared memory, it writes one PAD entry as the saved page describes — the
virtual clock's tick at `+0` (the previous one moved to `+8`), the entry index at `+0x10`
(0, 1, …, 7, then 0 again), the held buttons at `+0x1C`, and the entry at `+0x28 + 0x10 ×
index`: held (with the circle pad's direction bits 28-31 from the page's thresholds, ±41;
A199), newly pressed, newly released, and the circle pad (X the low, Y the high `s16`; the raw
circle pad at `+0x20` stays 0, A198) — and signals HID's first two events
("signaled … when the sharedmem +0(PAD/circle-pad) … region was updated",
`HID_GetIPCHandles`). The block is read-only for the game (A66); it is made writable only for
that write, while no guest thread runs. Without the option nothing is written and no event is
signalled (A66 unchanged).

**Input from the app (round 082, ledger A177).** Under the app (`--boundary`) and without
`--input-script`, the source is the boundary's input block (`runtime/shared/boundary.h`,
"Input"): at the same point of every frame the guest reads the app's latest sample without
waiting for the app (a sequence lock, A178) and writes the PAD update above with the app's buttons
and one touch-screen update at `+0xA8` (tick, previous tick, index, the entry X, Y and the byte 1,
or all zero when not touched; A179, A180). It prints `guest: input frame <n> pad 0x<bits> touch
up|down <x> <y>` at frame 1 and at every change. A sample the app cannot write (a bit above 11, a
touch off the 320x240 screen) stops by name. With both options the script wins and the app's
block is not read, so every scripted test runs as before.

**The app's circle pad and short presses (round 096, ledger A253-A255).** The sample also carries
the circle pad (X and Y in the PAD entry's units, -156 to 156, Y up), which the guest writes where
the script's `CPAD` goes: each entry's `+0xC`/`+0xE` and its direction bits 28-31 (A199). A pad
past that range stops by name (`guest: STOP boundary input: circle pad (<x>, <y>) is not a sample
the app writes`); every change of it prints `guest: input frame <n> cpad <x> <y>`. A press shorter
than one frame is latched: the sample's `pressed` word holds every button of every sample the app
wrote since the one the guest acknowledged last, and the guest takes `pad | pressed` from a sample
it has not read before and `pad` from one it has (`boundary::take_input`), so such a press is held
for exactly the next frame.

**The app's HOME and sleep (round 138, ROADMAP item 74).** When the app leaves the screen
(`Main.java` onPause) it writes a system event into the boundary's `app_event` word
(`runtime/shared/boundary.h`, "System events"): `SLEEP` when the screen went off (the power key),
else `HOME`. Without `--input-script` the guest reads the word at the same point of every frame
and queues a new event with APT exactly as a script's `HOME` or `SLEEP` line (notification 1 or
3, same code), printing `guest: app HOME|SLEEP at frame <n> queued with APT`. While APT cannot take
a notification - before Initialize and the receipt of its start parameter, while one is queued,
during a sleep, or during a HOME until the Home Menu's wake-up is received - the event waits,
printed once as `guest: app ... at frame <n> held: APT cannot take a notification yet`, and is
taken at a later frame; of several events written meanwhile only the newest is taken. APT prints
`guest: APT notification <n> (...)`, `guest: APT JumpToHomeMenu: ...` and `guest: APT the shell
opens at once: ...` for every HOME and sleep, the script's too. While the app is away the guest
waits on the full frame queue as before; the Home Menu still returns at once in the guest.

