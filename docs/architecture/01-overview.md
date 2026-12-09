# Overview

This chapter explains what the port is and where it sits among the usual ways to run a console
game on other hardware. It shows which layers of the 3DS run natively on the RG DS and which
layers our code rebuilds. Read it first: the other chapters assume the two-process design and the
terms that it introduces.

## What the port is

The port runs *The Legend of Zelda: Ocarina of Time 3D* (USA, Rev 1) on the Anbernic RG DS. The
game code is 32-bit ARM machine code. The CPU of the RG DS can execute 32-bit ARM code. Its Linux
kernel can start 32-bit programs, although its Android user space is 64-bit only. So the game code
runs on the CPU of the device without translation.

Everything else that the game expects from a 3DS is our code. That includes the kernel, the
services, the PICA200 GPU, the DSP, the buttons and the clock. We write this code from public
hardware documentation, from the game's own call sites and from black-box observation of the
oracle.

The port does not contain any game data. The player gives the port a decrypted dump of their own
copy. `romtool` reads the dump and writes two files: the game image `code.elf` and the RomFS.
[The 3DS](02-3ds-hardware.md) describes the container, and
[Boundary and app](08-boundary-and-app.md) describes how the files get onto the device.

## Four ways to run a console game

There are four common ways to run the code of one console on a different machine. They differ in
who or what turns the original instructions into work on the new CPU.

| Way | What happens to the game's instructions | Who does the work | Example |
| --- | --- | --- | --- |
| Emulator | A program reads each instruction at run time and does its work in software. An interpreter does this one instruction at a time. A JIT translates blocks of instructions to host code while the game runs and keeps them in a cache. | The emulator, for every instruction, all the time | Azahar, Citra |
| Recompiler port | A tool translates the machine code into another language (often C) before the run. A compiler then makes host code from that output. | A tool, once, before the run | a static recompiler |
| Decomp port | People rewrite the game's program as source code that compiles to the same machine code. The source is then compiled for the new machine. | People, over a long time | a decompilation project |
| Native execution (the port) | Nothing. The CPU of the new machine executes the original instructions. | The CPU of the device | this project |

Native execution is possible only in a narrow case. The new CPU must understand the old
instruction set, and the new operating system must let the old code run at the addresses it
expects. The RG DS meets both conditions for the 3DS game code.
[The RG DS](03-rg-ds.md) gives the measurements.

Each way also needs the rest of the console: the operating system, the GPU and the sound chip.
An emulator rebuilds them too. A recompiler port and a decomp port usually replace them with the
host's libraries. The port rebuilds them, because the game code talks to them directly.

## A comparison: Wine and DXVK

Wine runs Windows programs on Linux. On an x86 PC, the x86 code of a Windows program runs
natively on the CPU. Wine does not emulate the CPU. It rebuilds the Windows API, so that a call
into a Windows library arrives in Wine's code. DXVK is a second layer: it translates Direct3D
calls into Vulkan calls at run time.

The port has the same shape for the 3DS:

| Wine and DXVK on Linux | The port on the RG DS |
| --- | --- |
| The program's x86 code runs natively. | The game code runs natively in AArch32 mode of the Cortex-A55. |
| Wine rebuilds the Windows API. | Our HLE rebuilds the 3DS kernel calls and services (`runtime/hle`). |
| DXVK translates Direct3D to Vulkan at run time. | The renderer translates PICA200 command lists to GLES at run time (`runtime/pica`). |

One difference is important. A Windows program calls the Windows API through library functions,
which Wine can replace. The 3DS game code calls its kernel with the `svc` instruction, which is
inlined at 326 places. We must therefore change those instructions in the game code before it
runs. The next section shows how few words that is.

## What runs natively and what is rebuilt

| Layer of the 3DS | In the port | Where | Chapter |
| --- | --- | --- | --- |
| Game code (ARMv6K, VFPv2) | Native. The Cortex-A55 executes it in AArch32 mode. About 610 words are changed before the start. | guest process | [Native execution](04-native-execution.md) |
| Memory | Native, one to one. The game image, heap, linear heap, VRAM, DSP memory and the system pages are mapped at their 3DS addresses. | guest process | [Native execution](04-native-execution.md) |
| Kernel calls and services | Rebuilt (HLE). A C++ handler answers each kernel call and each service request. The 3DS operating system does not run. | guest process (`runtime/hle`) | [Kernel and services](05-hle-kernel-and-services.md) |
| PICA200 GPU | Translated at run time, as an emulator does it. The renderer reads the command lists and makes GLES calls on the Mali GPU. Vertex shaders become GLSL. | app process (`runtime/pica`) | [Graphics](06-graphics.md) |
| DSP | Split. The game's own sound library runs natively and writes to DSP memory. Our C++ code does the work of the DSP firmware once per audio frame. The firmware itself never runs. | guest process (`runtime/hle/ipc_dsp.cpp`) | [Sound](07-audio.md) |
| Time | A virtual clock. It moves with the kernel calls of the game, not with the real time. | guest process (`runtime/hle/threads.cpp`) | [Kernel and services](05-hle-kernel-and-services.md) |
| Buttons, touch, motion | The app process reads them from Android and writes them to the boundary. The `hid:USER` handler gives them to the game. | both | [Boundary and app](08-boundary-and-app.md) |
| Files | The `fs:USER` handler reads the RomFS in place and keeps saves as files on the device. | guest process | [Kernel and services](05-hle-kernel-and-services.md) |

The line between "native" and "rebuilt" is the instruction `svc`. Everything that the game code
does between two kernel calls runs on the CPU unchanged. Everything that a kernel call asks for is
our code.

## How much of the game code we change

The code segment `.text` of the game image is 0x3C99A8 bytes (3 971 496 bytes). At 4 bytes
per ARM instruction word, that is 992 874 words, so roughly one million. The loader changes
612 of them in the default configuration.

| Change | Words | Why | Source |
| --- | --- | --- | --- |
| Kernel call `svc N` | 326 (322 unconditional, 4 conditional) | On the RG DS kernel, a 32-bit `svc` ignores `N` and runs the Linux system call whose number is in `r7`. | `docs/guest-process.md` §5 |
| Thread-register read `mrc p15, 0, Rt, c13, c0, 3` | 221 (53 conditional) | The game expects its thread-local block in this register. In the guest process the C library owns the register. | `docs/guest-process.md` §5 |
| CP15 barrier `mcr p15, 0, Rt, c7, c10, 4` or `5` | 61 (1 conditional) | The kernel traps and emulates each one. The replacement is the ARMv7 `DSB` or `DMB`, which the CPU executes natively. | `docs/guest-process.md` §5 |
| Poll loop (title patch) | 1 | The movie thread polls a state byte without a kernel call. On the virtual clock that loop would never end, so its branch becomes a yield. | `runtime/guest/main.cpp`, `poll_patch` |
| Camera words (full-panel lever) | 3 | The lever widens the game's view from 5:3 to 4:3, so the top screen fills the 640x480 panel. The lever is on by default. | `runtime/guest/main.cpp`, `kPanelSites` |
| **Total** | **612** | about 0.06 % of the words in `.text` | |

The kernel calls and thread-register reads become branches to stubs. A stub is a short piece of
code that the loader writes into its own area at `0x01000000`. The barriers are replaced in place.
The loader also leaves 1261 words alone on purpose: they look like a conditional `svc 0`, but they
are floating-point constants in the literal pools. [Native execution](04-native-execution.md)
explains the bit tests and the stubs.

A second lever, the frame divider, changes 2 more words. It is off by default. It is not in the
total above.

The loader checks each title patch against the word it expects at that address. A game image with
a different word there is refused by name. So the title patches work only for USA, Rev 1.

## Two processes

A Linux process is either 32-bit or 64-bit. The game code needs a 32-bit process. The GPU driver
of the RG DS exists only as 64-bit libraries. So the port uses two processes:

```
  64-bit app process                                    32-bit guest process
  (Android app, Java + C++)                             (static ARM program runtime/guest)
  ---------------------------------                     ----------------------------------
  two panels: Presentation on display 2,                loader:  maps code.elf at 0x00100000,
    Activity on display 0                                        rewrites 612 words
  renderer runtime/pica:                                HLE runtime/hle:
    PICA200 command lists -> GLES 3.2                            kernel calls, services,
  AAudio output, resampled from 32728 Hz                         threads, virtual clock,
  gamepad, touch, gyroscope, accelerometer                       DSP work
                                                        the game code, executing natively
          |                                                        |
          |          boundary: one file, mapped by both            |
          +----- frame records  <----------------------------------+
          +----- audio ring     <----------------------------------+
          +----- input state    ---------------------------------->+
          +----- control (run state, HOME, savestates) <---------->+
```

The app process starts the guest process with `posix_spawn`. The 32-bit program ships in the APK
under a `lib*.so` name, because the installer of this device extracts only that directory.

The boundary is one file in the app's private storage. Both processes map it with `MAP_SHARED`.
Each region in it has one writer. A futex word in the file wakes the other side. One crossing
costs about 65 µs one way (measured 2026-11-26).

That cost decides where code lives. A kernel call must be answered in nanoseconds, so the whole
HLE runs in the guest process. Only bulk data crosses the boundary: one frame record per frame,
the mixed sound, and the input state. The layout is in `runtime/shared/boundary.h`.
[Boundary and app](08-boundary-and-app.md) describes it.

## History: from a recompiler to native execution

We first planned a static recompiler. It was to translate the ARM11 code into C and compile the C
for ARM64. The first phase built instruction decoders, a block-recovery tool (`romtool cfg`) and
an oracle harness. Its gate asked for 10 000 generated blocks that match QEMU. When we stopped,
it had generated none.

On 2026-11-25 a spike asked a cheaper question: can the device run the code as it is? The kernel
configuration showed `CONFIG_COMPAT=y`. A 16 KiB test program in hand-written assembly, loaded at
`0x00100000`, gave results identical to `qemu-arm -cpu arm11mpcore` on every CPU word. That spike
also showed that all 3DS regions map at their own addresses, and that a `svc` can be caught.

The test ran from a root shell. A second spike, on the same day, started the same program from an
installed, unprivileged app. It also exchanged 2000 requests with the app through a shared file.
Both spikes ended with "keep".

We then decided that the game code runs natively and is not recompiled. The decision removed
instruction decoding, block recovery and the indirect-jump problem from the project. It added a
loader, three kinds of rewritten instruction and the second process. `recomp/` and `romtool cfg`
are frozen. They stay in the tree as the fallback if a firmware stops running 32-bit programs.

The lesson was that the plan's first architecture had become the problem statement. Two hours on
the device answered a question that a phase of recompiler work never asked.

## Is the port an emulator?

For the CPU, no. No program of ours reads, interprets or translates the game's instructions. The
CPU executes them, and our code runs only when the game makes a kernel call. This is the claim
that the name "native execution" makes, and it holds.

For the rest, the honest answer is "partly". The renderer does what the GPU part of an emulator
does: it reads PICA200 registers and makes host GPU calls. The DSP work and the kernel calls are
high-level emulation (HLE), as in an HLE emulator. The virtual clock is also an emulator
technique.

So the port is a native CPU with an emulated machine around it. That is why the glossary allows
"HLE" for the operating system layer and "emulator" only for programs that interpret or translate
instructions.

## Where to read next

| If you want to know | Read |
| --- | --- |
| Which parts of the 3DS the game uses | [The 3DS](02-3ds-hardware.md) |
| Why the RG DS can run the game code | [The RG DS](03-rg-ds.md) |
| How the loader maps and rewrites the game code | [Native execution](04-native-execution.md) |
| How kernel calls, threads and the clock work | [Kernel and services](05-hle-kernel-and-services.md) |
| How PICA200 command lists become GLES | [Graphics](06-graphics.md) |
| How the DSP work is done | [Sound](07-audio.md) |
| How the two processes talk, and how the game gets onto the device | [Boundary and app](08-boundary-and-app.md) |
| How fast it runs, and why | [Performance](09-performance.md) |
| How we find work and check results | [Method](10-method.md) |
| What is different from a 3DS | [Limits and risks](11-limits-and-risks.md) |

## Sources

- `PLAN.md` §1: what the port is, the two-process reason, the "not an emulator" statement
- `PLAN.md` §2: `.text` size 3 971 496 B, counts of `svc`, thread-register and barrier sites
- `PLAN.md` §4.2–§4.6: the guest process steps, HLE placement, renderer, app, boundary regions
- `ROADMAP.md` "State at a glance" and D8: native execution decided, recompiler frozen, the price of two processes
- `docs/guest-process.md` §1, §2, §4, §5: the process diagram, the `guest: image` and `guest: patch` lines, the bit tests and counts, `cond_svc_like=1261`, the poll-loop rewrite
- `runtime/guest/main.cpp`: `poll_patch` (1 word), `kPanelSites` (3 words), `kDividerWords` (2 words, off by default)
- `runtime/hle/ipc.h`: lever bits `kLeverDivider1` and `kLeverPanel`
- `runtime/hle/ipc_dsp.cpp`: the DSP firmware never runs; its work is done once per audio frame
- `docs/spikes/S7-native-aarch32.md`: identical CPU results, 3DS regions mapped, `svc` behaviour, kernel configuration
- `docs/spikes/S8-app-launch.md`: the 32-bit program started from an unprivileged app, shared file exchange
- `docs/spikes/S11-frame-handover.md`: about 65 µs one way across the boundary
- `docs/retros/P1-recompiler-not-needed.md`: the recompiler phase and its lesson
- `docs/recompiler.md`: the frozen state of `recomp/` and `romtool cfg`
