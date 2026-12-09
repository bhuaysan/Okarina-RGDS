# Glossary

This documentation uses each term below with one meaning only. When a chapter needs one of these
concepts, it uses the term from this list and no other word. The column "Do not use" lists the
words that we do not use for that concept. Some of these words keep another meaning in the text, for example a "shared memory block" of a 3DS service.

## The port and its parts

| Term | Meaning | Do not use |
| --- | --- | --- |
| **port** | This project: the software that runs *Ocarina of Time 3D* on the RG DS. | emulator, wrapper |
| **game** | *The Legend of Zelda: Ocarina of Time 3D*, USA version, Rev 1 (`CTR-P-AQEE`). | title (except in "title screen") |
| **game code** | The ARM machine code of the game, as the 3DS executes it. | guest code, binary, ROM code |
| **game image** | The decoded program file of the game (`code.elf`), made by `romtool` from the user's own dump. | executable, ELF (alone) |
| **RomFS** | The read-only file system in the game's ROM container. It holds the models, textures, sound and text. | assets, data partition |
| **guest process** | The 32-bit Linux process on the RG DS that executes the game code. Its program is `runtime/guest`. | game process, 32-bit side, emulator core |
| **app process** | The 64-bit Android app process. It draws the pictures, plays the sound and reads the input. | host process, frontend, 64-bit side |
| **boundary** | The shared file that connects the guest process and the app process (`runtime/shared/boundary.h`). | IPC, bridge, shared memory (alone) |
| **host** | The Linux PC that we use for development and tests. The guest process runs there under `qemu-arm`. | desktop, PC side |
| **maintainer** | The person who leads the project. The maintainer decides source questions and accepts pictures and gates on the device. | owner, lead |
| **device** | The Anbernic RG DS. | handheld, target, phone |

## How the game code runs

| Term | Meaning | Do not use |
| --- | --- | --- |
| **native execution** | The CPU of the device executes the game code directly. No program reads or translates the instructions. | direct execution, bare metal |
| **emulator** | A program that reads each instruction of another CPU and does its work in software (interpreter or JIT). | — |
| **recompiler** | A tool that translates machine code into another language before the run and compiles it again. | static translator |
| **rewritten instruction** | One of the instructions that the loader replaces before the game code starts: a kernel call (`svc`), a thread-register read or a CP15 barrier. | hook, patch (alone) |
| **stub** | A short piece of code that the loader makes for one rewritten instruction. | trampoline, thunk |
| **title patch** | A change to a word of the game code at a fixed address of this game version, for example the loop that polls without a kernel call. | hack, mod |
| **lever** | A setting that changes how the port runs, for example the full-panel view of the top screen. A lever can be on or off. | option, flag, toggle |
| **safety net** | The seccomp filter that catches a kernel call that the loader did not rewrite. | fallback, slow path (alone) |

## The 3DS operating system

| Term | Meaning | Do not use |
| --- | --- | --- |
| **HLE** | High-level emulation. Our C++ code answers the requests of the game. The 3DS operating system itself does not run. | OS emulation, LLE |
| **kernel call** | A request of the game code to the 3DS kernel, made with the `svc` instruction (for example `CreateThread`). | system call, syscall, SVC call |
| **service** | A 3DS system program that the game sends requests to, for example `fs:USER` (files) or `gsp::Gpu` (graphics). | module, sysmodule, server |
| **service request** | One message from the game to a service, sent with the kernel call `SendSyncRequest`. | IPC command, message (alone) |
| **handler** | The C++ function that answers one kernel call or one service request. | callback, implementation (alone) |
| **handle** | A 32-bit number that the game uses to name a kernel object (thread, event, mutex, session …). | descriptor, ID |
| **guest lock** | The lock that lets only one game thread run at a time. | big lock, global mutex |
| **virtual clock** | The time that the game sees. It moves with the kernel calls of the game, not with the real time. | game time, emulated time |
| **VBlank** | The signal at the start of each screen refresh. The port raises it on a grid of 60 points in one second of the virtual clock. | vsync, frame interrupt |
| **tick** | The unit of the 3DS system clock: 268 111 856 ticks in one second (`GetSystemTick`). | cycle |
| **audio frame** | One block of 160 sound samples that the DSP mixes, at 32728 samples in one second. | audio tick, sound frame |

## Graphics and sound

| Term | Meaning | Do not use |
| --- | --- | --- |
| **PICA200** | The GPU of the 3DS. | 3DS GPU (in running text) |
| **command list** | A list of PICA200 register writes that the game gives to the GPU. | command buffer, display list |
| **frame record** | All that the game gives to the GPU in one frame: the GX commands, their command lists and the memory they point to. | frame packet, capture (alone) |
| **renderer** | Our code that converts command lists into GLES calls (`runtime/pica`). | backend, GPU emulator |
| **combiner** | The six PICA200 stages that mix colours from textures, lighting and vertex colour. | TEV, blender |
| **DSP** | The 3DS sound processor. In the port, our C++ code does its work in the guest process. | audio chip |
| **picture** | One image that the app process shows on a panel. At 30 fps, one picture lasts two VBlanks. | frame (when you mean the shown image) |
| **top screen**, **bottom screen** | The two screens of the 3DS. The top screen is 400×240, the bottom screen 320×240. | upper display, lower display |
| **upper panel**, **lower panel** | The two displays of the RG DS, each 640×480. The top screen goes to the upper panel (display 2), the bottom screen to the lower panel (display 0). | screen 1, screen 2 |

## Method

| Term | Meaning | Do not use |
| --- | --- | --- |
| **STOP line** | The line that the guest process or the renderer writes when the game asks for something that we did not make. It names the request. | error, crash, unimplemented warning |
| **clean room** | Our rule that no one who writes code for the port reads emulator source code or leaked documents. | — |
| **oracle** | The installed, unchanged Azahar emulator that we use as a black box to compare results, and the separate role that may read its source and writes only behaviour notes in our words. | reference emulator |
| **reference frame** | A picture of a known moment of the game, made with the oracle. We compare our picture with it. | golden (except for our own test images) |
| **spike** | A short, time-limited test of one question. It ends with keep, kill or needs-more. | prototype, experiment |
| **frame recording** | A file of frame records of one run (`--capture`). The host tool `pica-replay` draws it again. | trace, dump |
