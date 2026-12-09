# Limits and risks

This chapter lists where the port behaves differently from a 3DS, what is not built yet, and
what could stop the port from working. It is a snapshot of 2026-12-09. The port plays the game
on the RG DS with picture, sound, saves and savestates, but nobody has played it from start to
end yet. Read this chapter before you trust a result in a place of the game that no run has
visited.

## Differences from a 3DS by design

### One guest core instead of two

The 3DS application runs on one core, and the game also starts threads on the second core. The
game passes processor id 1 for its sound-frame thread and 0 for a helper thread. In the port,
all guest threads run under the one guest lock and the one scheduler. Exactly one guest thread
executes at any moment.

| | 3DS | Port |
| --- | --- | --- |
| threads on the application core | one at a time, highest priority first | the same |
| a processor-1 thread | runs in parallel with the application core | waits for the guest lock like every other thread |
| preemption | only when a higher-priority thread is woken | only inside a kernel call or a service request |

Why: the 3DS scheduler on the application core never time-slices. Game code is written against
that. Two guest threads that run truly in parallel would create races that the original never
had, and those would look like random corruption. The price is that the sound-frame thread
cannot overlap with the main thread. So far no place of the game has shown a problem from this.
See [Kernel and services](05-hle-kernel-and-services.md).

### No interrupt from outside the game's calls

On a 3DS, an interrupt can wake a higher-priority thread at any instruction. In the port, a
thread runs until it makes a kernel call or a service request. Nothing from outside interrupts
it. The VBlank and the audio frame are raised only at an idle, when no guest thread can run.

This keeps every run deterministic, which the tests, the recordings and the savestates need. It
fails for code that waits in a loop without any call. The game has one such loop that we know:
its movie thread (the vision of a Sheikah stone) polls a state byte. The loader rewrites the
loop's back-edge at `0x00494BE4` into a yield, a title patch. While only such pollers are ready,
the virtual clock moves on to the next event, and then the pollers run again.

Another such loop would hang the game with no STOP line. Its site would then need its own title
patch. We chose this over a timer that preempts the guest, because a host timer breaks the
byte-identical replays and the exact savestates.

### Virtual time and real time

The game sees a virtual clock. It steps at every kernel call. When no thread can run, it jumps
to the earliest of three events: the next VBlank grid point, the next audio frame, the earliest
timeout.
The VBlank comes on a grid of 60 points in one virtual second.

Real time enters only through the sound. The guest process waits while 8 audio frames are
unread in the boundary, so the speaker's clock paces the game. Host runs never wait, so they
run as fast as the host allows and stay deterministic.

Consequences:

- A game second is not a wall-clock second exactly. Over a run they agree because the sound is
  consumed at its real rate.
- When the app process stops reading (the app in the background, the screen off), the guest
  process stops with it. The game does not run on while the player is away.
- A wait with a timeout ends at its virtual time, not its real time.

### Short-vector floating point

ARMv6 VFP has a short-vector mode, set by the vector length in `FPSCR`. The CPU of the RG DS
(Cortex-A55 in 32-bit mode) does not have it. The game writes `FPSCR` at one site, and that
write sets vector length zero, flush-to-zero and default-NaN. If a game version ever asked for
short vectors, the results would be wrong without any error.

## What the port does not support yet

### One game version, one file kind

The port takes only the USA version, Rev 1 (`CTR-P-AQEE`), decrypted, as a card image. Each
region has its own `code.elf`. Every place that names a game address is a fact of this version:

- the rewritten instructions and the title patches;
- the yield of the polling loop;
- the levers that widen the top screen's view and set the 2D layer to 1:1;
- the savestate's save point checks.

Other regions (EUR, JPN) and `.cia` files are planned. They wait on dumps from the maintainer. The
builder also offers `.3ds` files, as the same NCSD layout as `.cci`. No `.3ds` dump has been
checked yet.

### Renderer gaps

The renderer stops by name at what it does not handle. Known open stops and doubts on
2026-12-09:

| Area | State |
| --- | --- |
| fragment lighting | ambient light, directional diffuse, the secondary colour with specular, and bump mode 1 are built. Lookup tables, spot lights, distance attenuation, fresnel, shadow and some clamp cases stop by name. |
| a light with a zero direction vector | stops: `pica: STOP LIGHT0_XY (0x144) is the zero vector`, in one cutscene setup. It waits for a behaviour note. |
| combiner sources | some sources still stop, for example a stage-0 source 13 |
| disabled sources | sources 1 and 2 with lighting off, and a disabled texture unit, read as zero, alpha included. This comes from a behaviour note, not from a hardware test. A lift in the Spirit Temple then draws fully transparent. The maintainer has not compared it with a reference yet. |
| face culling | the winding for two of the culling values is not confirmed against a reference |
| Mobiclip video | the game's own player runs as game code. A Sheikah stone's vision plays. No place has needed a decoder of ours so far. |

In the player's build of the app, a renderer STOP leaves out the one draw, shows a short note
and lets the game go on. This is built and tested on the host. Its check on the device is still
open.

### The game's own faults

The scene sweep forces the game to load an entrance directly. Some entrances then fault inside
the game code:

- In the sweep of all 1581 entrances, 42 runs ended with `guest: STOP data abort`. We traced
  these to the game's own reads of table entries that it never pairs with those setups in play.
- In the sweep of cutscene setups, data aborts remain at `pc 0x00478340`, `0x003513F4`,
  `0x0024AF54` and `0x0011800C`. One more abort at `pc 0x00256C4C` comes from a spawn command.
  Each is either a gap of the port or a read that the forced pair causes. This is not settled.
- One cutscene setup runs into the time limit: the guest loops on `SleepThread` and
  `SendSyncRequest`.

A fault of this kind on a path that a player reaches in normal play would be a real bug. None
has been seen in the maintainer's play so far.

### Not played through

On the device the maintainer has played from a new game to the sword, the Deku Tree, Hyrule Field,
the market and the Temple of Time, and the Ganondorf fight from a late save. Other runs reached
Goron City and the Lost Woods. Nobody has
played the whole game from start to end on the port. Places that no run reached may hold STOP
lines, picture differences or hangs. Public issue threads of emulators name some places to check
next. Among them are the Lost Woods' Skulltula as child, Gerudo Fortress and the inventory icons.

### Smaller gaps in the guest

- The guest restores `d0`-`d15` after a handler, but no test proves it: a build that skips the
  restore still passes, because no handler changes those registers today.
- Three rewritten words lie outside every block that the frozen recompiler's block recovery
  finds. Nothing has run into them.
- At most 16 guest threads.
- Two 3DS facts are still from memory, not from a saved page: that resource-limit name 1 means
  committed memory, and the header word of each service reply.
- The DSP has no effects, no front bypass and no surround.

## Firmware dependence

Native execution depends on conditions of this firmware, not on constants of the device:

| Condition | Measured on |
| --- | --- |
| the kernel runs 32-bit programs (`CONFIG_COMPAT=y`, kernel 6.1.141) | 2026-11-25 |
| the kernel emulates `SWP`, CP15 barriers and `SETEND` for 32-bit code | 2026-11-25 |
| an unprivileged app may execute a 32-bit program from its library directory | 2026-11-25 |
| app processes carry no seccomp filter that kills a 32-bit child | 2026-11-25 |
| the guest, its seccomp safety net and the boundary work with SELinux enforcing on this firmware's policy | 2026-12-09 |
| the process id limit is 32768 (the 32-bit C library needs at most 65535) | 2026-11-25 |

A firmware update could change any of these. Stock Android installs a seccomp filter for apps;
this firmware does not. The SELinux test set the mode at run time; it did not test enforcing
from boot.

What we do about it:

1. The maintainer keeps the firmware pinned. No update has been offered (2026-12-05).
2. After any firmware update, we run the two reproducers first: the CPU test against
   `qemu-arm -cpu arm11mpcore`, and the app-starts-a-32-bit-process test.
3. If a firmware stops native execution, the fallback is the recompiler. Its code (`recomp/`,
   `romtool cfg`) is frozen at commit `eed5df8`, and the work would restart there.

A spike also ran the unchanged guest natively under a Linux firmware for the RG DS (BananaOS,
Mesa Panfrost, GLES 3.1): 433 of 433 guest test programs passed and the game reached its main
loop. A Linux host for the app is not built.

## The risk register

Ranked as in the plan. "State" is the state on 2026-12-09.

| # | Risk | What it means | State |
| --- | --- | --- | --- |
| R1 | PICA200 combiner and lighting fidelity | wrong colours or a STOP in a place nobody has visited | open. The combiner stops by name at a source it does not handle; lighting is built in parts from saved pages, the papers 3dbrew names and behaviour notes; the sweeps look for what is left. |
| R11 | native execution depends on this firmware | a firmware update could stop the game from starting | open. Firmware pinned; SELinux enforcing tested; the frozen recompiler is the fallback. |
| R13 | thread model: one guest thread at a time, switching only at calls | a hang or a wrong order in code that relies on an interrupt | open. Triggered once: the movie thread's polling loop, patched into a yield. Another such loop would hang until its site is patched. A processor-1 thread does not run in parallel. |
| R15 | 3DS facts not confirmed by a saved page | a handler on a wrong fact fails far from its cause | mostly closed. Address map, thread-local block, request format and scheduler rules confirmed. Open: resource-limit names, service reply headers. |
| R4 | audio: the DSP runs code that the game supplies | silence or a high CPU cost | closed for play. The DSP firmware never runs; our code does its work on the shared memory once per audio frame. The maintainer accepted the sound by ear. Open: effects, front bypass, surround. |
| R12 | two processes | latency or stutter from the boundary | closed. About 65 µs one way; only bulk data crosses. |
| R14 | a rewritten word that was data, or a call that was not rewritten | a corrupted constant, or a call through the slow path | guarded. Patterns need at least 20 fixed bits; the one ambiguous shape, a conditional `svc 0`, is the float 0.5 and is left alone; a missed call reaches the safety net, which reports each site once. |
| R3 | Mobiclip video | black or broken cutscene videos | open but quiet. The game's player runs as game code; one vision plays; no decoder of ours needed yet. |
| R5 | quality of the Mali driver | GL bugs, display quirks | handled where found: our own program cache, depth and stencil read back through a shader pass. Other drivers (GLES 3.1) untested in the app. |
| R6 | memory: 2.9 GiB of RAM, a 32-bit guest address space | out of memory | closed so far. The RomFS is read from the file, never loaded whole; no asset cache; RSS far under the 900 MiB budget. |
| R7 | legal exposure of a public repository | takedown | open. The repository is not public; no game data in it; a clean-room audit of `docs/reference/` comes before any publication. |
| R8 | effort | scope creep | open. Left: the rest of the game, lighting, other regions, the product shell. |
| R2 | indirect branch coverage of a recompiler | none | retired: native execution needs no branch-target list |
| R9, R10 | the `.code` payload not code, metadata inconsistent | none | closed: the payload was compressed, and `romtool` decodes it |

## Lessons from beliefs that turned out false

Some limits were found only after we believed the opposite. They show where the next surprise
may come from:

- **A wait nobody signals.** We believed that HID writes nothing without input. The ocarina then
  waited forever for the accelerometer's event while the music played on. Since then HID updates
  the accelerometer and signals its event every frame once enabled.
- **A torn save.** We believed that save files written through to the host need no commit. A
  kill between two of the game's writes left a torn save. The commit is now atomic, and a save
  survives a kill on host and device.
- **A skipped VBlank.** We believed that the clock may skip a VBlank while all threads sleep. The
  guest then ran 59.44-59.75 VBlanks in one second, and each skipped VBlank was a late picture.
  The clock now never passes a grid point without raising it.
- **The emulator's own setting.** An observation of the oracle once showed a GSP answer that
  depends on other processes. Azahar runs the game alone, so the answer was its own choice, not
  the hardware's. We dropped the fix before it merged.

## Sources

- `PLAN.md` §2, §4.3, §10, §11: firmware facts, the thread model, the risk register, milestones
- `ROADMAP.md` "State at a glance": sweep results, renderer state, the Ganondorf fight
- `ROADMAP.md` items 123, 136, 145, 147, 152, 153, 158, 162, H3, H18: open work and owner questions
- `ROADMAP.md` D8, D9, D23, D24, D30, D33, D48, D52, D59: fallback, the clock, pacing, the poll yield, regions, the player build
- `README.md` "Status": not played to the end
- `docs/guest-process.md` §9, §10: what is not done or not proven, facts still from memory
- `docs/findings.md`: culling winding, other open checks
- `docs/assumptions.md`: invalidated rows A66, A79, A82
- `docs/oracle/combiner-sources-disabled.md` (via `ROADMAP.md` item 152): zero sources (oracle note)
- `docs/spikes/S20-selinux-enforcing.md`: enforcing tested, what is not covered
- `docs/spikes/S28-linux-host.md` (via `ROADMAP.md` item 147): the guest under BananaOS
- `builder/oot3d_builder/gui.py`: `.3ds` offered beside `.cci`
