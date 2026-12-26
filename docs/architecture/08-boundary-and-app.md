# Boundary and app

The port runs as two Linux processes on the device. The 32-bit guest process executes the game
code and our HLE. The 64-bit app process draws, plays the sound and reads the input. This
chapter explains why there are two, how they talk through the boundary and how the app starts
the guest process. It also shows how input, savestates and the game data reach the game. The
boundary is the only interface between the two halves, so most design limits of the app come
from it.

## Why two processes

The game code is 32-bit ARM code, and the device runs it natively (see
[Native execution](04-native-execution.md)). The Android user space of the RG DS is 64-bit
only: `ro.product.cpu.abilist32` is empty, and there is no `/system/lib`. The Mali GPU driver
therefore exists only as a 64-bit library. A 32-bit process cannot load it.

So the work splits by what each process can do:

| Process | Bits | Runs | Why there |
| --- | --- | --- | --- |
| guest process (`runtime/guest`, `runtime/hle`) | 32 | the game code, the kernel calls, the services, the DSP work, the frame records | the game code must run in a 32-bit process |
| app process (`app/`, `runtime/pica`) | 64 | the renderer, the two panels, the sound output, buttons, touch, sensors, settings | only a 64-bit process can load the GPU driver and the Android libraries |

We accepted this price when we chose native execution over a recompiler. A recompiler would
have made one 64-bit process, but it would also have brought instruction decoding and the
indirect-jump problem into the project.

### Why the HLE stays in the guest process

The game makes a kernel call or a service request very often, and the caller waits for the
answer. A rewritten `svc` enters its handler in about 6 ns on the device. One crossing of the
boundary costs about 65 µs one way with the other side asleep. A kernel call that crossed to
the app process would be about 10 000 times slower than one answered in place.

The rule is therefore: every kernel call and every service request is answered inside the
guest process. Only bulk data crosses the boundary: one frame record per guest frame, the
mixed sound, the input sample and a few control words. The renderer is the one part of the 3DS
that we put in the app process, because it needs the GPU.

## The boundary

The boundary is one file in the app's private storage, `files/boundary.bin`. Both processes
map it with `MAP_SHARED`. The layout is one header, `runtime/shared/boundary.h`, that three
compilers build: the guest (NDK, armv7a, 32-bit), the app's native library (NDK, aarch64) and
the host tools (x86-64).

On the RG DS Plus the file has no name on a disk: the app makes it as shared memory
(`create_in_memory`, `memfd_create`) and gives the guest the name `/proc/<app>/fd/<n>`. The layout,
the lock and the wake-ups are the same. The reason is in
[Nothing waits for the card](#nothing-waits-for-the-card).

Rules of the layout:

- Only fixed-width fields. A `static_assert` pins every offset and size, so a difference
  between the three compilers stops the build.
- The file never holds a pointer. Each process maps the file at its own address, so every
  reference inside it is an offset or an index.
- Each word has exactly one writer. The other side only reads it.
- Each counter and each futex word sits on a cache line of its own.
- The header carries a magic word (`OT3B` in file order) and `kLayoutVersion`. We raise the
  version with every change. The guest refuses a file whose magic, version or sizes are not
  its own.

The layout version is 13 today. It grew one region at a time, as the work needed it:

| Version | Added |
| --- | --- |
| 1 | the control page and the three-slot frame queue |
| 2 | the input block: buttons and touch |
| 3 | the circle pad and the latch for short presses |
| 4 | the audio ring |
| 5 | system events (HOME, SLEEP) |
| 6 | the player's marks |
| 7 | the publish time of each frame slot |
| 8 | savestate requests and answers |
| 9 | the gyroscope's turn angles |
| 10 | the gravity from the accelerometer |
| 11 | the render thread's CPU time (`app_busy_us`), the player's switch for the pictures in between (`app_interp`) and the guest's word whether it has them (`guest_interp`) |
| 12 | the boots on the d-pad (`app_boots`) and the guest's word whether it has the hook for them (`guest_boots`) |
| 13 | the in-game save queue (`guest_commit`) |

### Regions

```
offset 0x0000    control page (4 KiB)
                   0x000  identity, sizes, run state, exit code, stop request
                   0x040  guest_signal   (futex word, guest writes)
                   0x080  app_signal     (futex word, app writes)
                   0x100  input sample   (app writes, guest reads once per frame)
                   0x180  app_event      (HOME, SLEEP)
                   0x1c0  app_mark       (the player's marks)
                   0x200  audio ring counters and constants
                   0x340  savestate words (0x340-0x447) and two 512-byte paths (0x500)
                   0x480  app_busy_us    (the render thread's CPU time)
                   0x484  app_interp     (the pictures in between wanted)
                   0x4c0  guest_interp   (the guest has them for this title)
                   0x488  app_boots      (which boots the d-pad's left and right put on)
                   0x4c4  guest_boots    (the guest has the hook for this title)
offset 0x1000    frame slot 0   (8 MiB)
                 frame slot 1   (8 MiB)
                 frame slot 2   (8 MiB)
then             audio ring     (32 entries x 640 bytes)
```

| Region | Writer | Reader | Content |
| --- | --- | --- | --- |
| control | both, word by word | both | run state, exit code, stop request, frame counters, wait timeout, timeout counters |
| frame queue | guest process | app process | one frame record per guest frame, in the `--capture` format of `docs/pica-capture.md` |
| input | app process | guest process | the twelve buttons, the circle pad, touch, the latch, gyroscope angles, gravity |
| audio ring | guest process | app process | mixed stereo PCM16 audio frames, 160 samples each, at 32728 samples in one second |
| events and marks | app process | guest process | HOME, SLEEP, the player's marks |
| savestates | both | both | requests, answers, the renderer's part (see [Savestates](#savestates)) |

The frame queue uses the same record format as a frame recording on the host. So the app and
the host tool `pica-replay` read the same bytes, and the header does not define a frame's
content a second time.

### The frame queue

The queue has three slots: one that the guest process writes, one that the app process renders,
and one ready. Frame `k` goes into slot `k % 3`. The guest process counts published frames in
`frame_seq`; the app process counts finished frames in `frame_done`.

A slot holds 8 MiB. The largest frame record we measured is 7.2 MB (frame 2 of the game, when
the first heap comparison records all that the game put there). The 95th percentile is 373 KB
and the median 42 KB. A larger frame is refused by name (`kTooBig`), never cut.

When all three slots are full, the guest process waits. This is back-pressure: the game cannot
run ahead of the renderer. We cannot drop a frame record, because the records are deltas of
memory. A dropped record would make every later frame wrong. The app process reads every frame
record and shows only the newest finished picture.

### Wake-ups

Each side sleeps on a futex word in the file while it waits. The two words are event counters:

- `guest_signal`: the guest process adds 1 after each publish and each change of the run state.
  The app process waits on it.
- `app_signal`: the app process adds 1 after each change of `frame_done` and of the stop
  request. The guest process waits on it.
- `audio_signal`: the app adds 1 after reading sound, raising the high-water mark or requesting
  a stop. The guest samples this word before loading the read position and the mark, so a
  change between the check and the wait prevents it from sleeping on the old limit.

The frame counters are plain words beside the futex words. An earlier sketch used the frame
counters themselves as futex words. Then a stop request changed no futex word, and a wake sent
between the waiter's check and its `FUTEX_WAIT` was lost. A counter that changes with every
event the other side waits for avoids that race.

The futex must be the non-private form. A test with `FUTEX_WAIT_PRIVATE` showed that no wake-up
ever crossed between the two processes: every wait ended at its 100 ms timeout.

Every wait has a timeout, 100 ms by default (`wait_ms`). A wait that ends by its timeout is
counted (`guest_timeouts`, `app_timeouts`), and a test fails on any.

### Quitting during a save

The guest sets `guest_commit` to pending under the queue lock before acknowledging a commit.
The helper clears it after the last job succeeds. A failure stays visible through exit.
On a stop request the guest finishes any savestate and the normal save queue before publishing
`kStopped`. A failed commit names the failed step in a `ControlArchive` STOP and gives exit 3
instead of the usual app stop (5).

The app checks both kinds of save while waiting for the child, including a commit queued after
the stop request. Either extends the one-second wait to 30 seconds from the original request.
A failed or interrupted commit makes the run fail and warns the player even on activity teardown.

### What a crossing costs

We measured the hand-over in a spike with a 32-bit child and a 64-bit app on the RG DS
(2026-11-26). Each run sent 1000 frames of 256 KiB, 30 frames in one second:

| Wait | One way, guest to app (p50 / p95) | Waiting side's CPU |
| --- | --- | --- |
| futex, non-private | 62-65 µs / 73-81 µs | 0.1 % |
| polling with `sched_yield` | about 1 µs | 98.5-99.8 % of a core |
| polling in a tight loop | 0.3-0.6 µs | 99.3-99.8 % of a core |

Polling is faster by about 60 µs. But it holds one of the four cores at almost 100 %, and the
render thread needs that core. The 65 µs come from waking an idle core: the CPU's idle state
`cpu-sleep` declares an exit latency of 220 µs. The futex costs under 1 % of a 33.3 ms
picture.

Reading the data costs more than the wake-up. 256 KiB took 145 µs to read once, about
1.8 GB/s. Copying the largest 7.2 MB record costs about 4 ms on each side, once. The 95th
percentile record costs about 0.2 ms.

### The audio ring

The audio ring is 32 entries. Each entry is one audio frame: 160 stereo samples of 16 bits, 640
bytes. The guest process writes an audio frame at each idle where the DSP runs (see
[Sound](07-audio.md)). The app's AAudio callback reads the ring and resamples it from 32728 Hz.

The guest process waits when the unread count reaches the app's target. Android
normally uses 8 audio frames (`kAudioHighWater`, 39.1 ms of sound). On the RG DS,
[Vulkan at 60 FPS](07-audio.md#lightning-on-the-rg-ds) uses 16.
The callback of the app process never waits, so the device's sound clock paces the guest
process. This is how real time enters the port. The virtual clock of the game moves with the game's
calls, and the audio ring holds the guest process back to the speed of the speaker. If
the app process stops reading, the guest process drops audio frames instead of waiting forever
(`audio_dropped`).

### Liveness: the app's lock

The guest process must know when the app process dies. A futex cannot tell it that.

The app process takes an exclusive `flock` on the boundary file and holds it for as long as it
lives. It opens the file with `O_CLOEXEC`, so the guest process does not inherit the lock. The
guest process opens the file itself. It can take a shared lock on it only after the app
process's lock is gone, and that happens only when the app process has died. A waiter that
times out checks this (`app_gone()`) and ends the run.

The other direction uses the run state. The guest process writes `kStopped` and its exit code
into the control page before it ends. The app process also sees the child's exit through
`waitpid`.

A new run never truncates a file that an older guest process may still map. The app process
makes the new file beside the old one, locks it, sizes it, and renames it over the old path.

### Nothing waits for the card

On the RG DS Plus the files directory lies on the SD card, with exFAT. A write there can wait for
the card, also when the program only writes to memory that is mapped from a file. The kernel
writes the changed pages back every 2 seconds and then write-protects them, so the next write to
each of them enters the file system again. `core::Start::slow_files` (1 on `okarina-linux`, 0 on
Android) keeps the run's threads away from that:

| What | Where it goes with `slow_files` |
| --- | --- |
| the boundary | shared memory without a file |
| the guest's `guest.log` and, in a played run, `play.input` | a pipe each; a thread of the app writes them to the card (`app/jni/guest_file.h`). The app reads the guest's lines from memory |
| the app's own log | a ring in memory and a thread (`app/linux/log_ring.h`) |
| the save | the guest's helper thread, on both devices (`runtime/hle/ipc_fs.cpp`) |
| a savestate | copied into memory at the frame boundary; a thread of the guest writes it, on every device (`runtime/hle/state.cpp`) |
| the shader cache | read ahead by an idle thread while the game runs (`app/jni/read_ahead.h`), so a draw finds its program in memory |

What the game reads from its RomFS still comes from the card, and the game waits for it. The
measurements are in [Performance](09-performance.md), "The card on the RG DS Plus".

## Starting the guest process

The app process starts the guest process. Two facts of the device decide how:

1. The installer extracts only the `lib/arm64-v8a/` directory of an APK, and only files named
   `lib*.so`.
2. An unprivileged app may execute a static 32-bit program from its native-library directory.
   We tested this as uid 10117 in the SELinux context `untrusted_app`.

So `app/build.sh` copies the 32-bit guest program into the APK as `lib/arm64-v8a/libguest.so`.
The file is not a shared library. It is a static 32-bit executable with a library name. The
app's native code starts it with `posix_spawn` from the native-library directory, with the
boundary file's path as `--boundary <path>`.

The APK carries a second guest, `libguest64.so`, for a CPU without 32-bit state
([Native execution](04-native-execution.md)). Before each run the app executes `libguest.so` once
without arguments, which prints its usage and exits. Only when the kernel answers `ENOEXEC` does it
start `libguest64.so` (`app/jni/guest_pick.h`). The try takes 2 ms on the RG DS and under 1 ms on the
RG DDS. Android's ABI list cannot decide this: `ro.product.cpu.abilist32` is empty on both devices
(read on 2026-12-17). The package of the RG DS Plus has no second guest, and nothing is tried there.

The 32-bit guest program is linked statically against the NDK's 32-bit C library for API level 34. A
build for API level 26 aborted at start with "TLS segment is underaligned".

The guest's standard output and standard error go to a log file in the app's storage. The
guest inherits the nice value of the thread that called `posix_spawn`; see
[Performance](09-performance.md) for the thread places.

The first test of this ran under SELinux permissive. A later test ran the app, the guest's
seccomp safety net and the boundary with SELinux enforcing on this firmware's policy. Both
worked. A future firmware with another policy or an app seccomp filter is a risk; see
[Limits and risks](11-limits-and-risks.md).

## The two panels

On Android the app can also present [Vulkan panels](12-vulkan.md#preparation-on-android).
The guest boundary and display scheduling stay the same. EGL samples the
shared hardware buffers in the final blit.

The RG DS has two displays, each 640×480 at 60 Hz. Android shows them as two independent
displays:

| Android display | Name | Physical panel | 3DS screen | Window |
| --- | --- | --- | --- | --- |
| 0 | "Built-in Screen", INTERNAL | lower panel | bottom screen | the `Activity` |
| 2 | "HDMI Screen", EXTERNAL, `FLAG_PRESENTATION` | upper panel | top screen | a `Presentation` |

Each window holds a `SurfaceView` with its own EGL surface. The panel order was first read from
`dumpsys` and was wrong. A look at the device settled it.

The default picture:

| Screen | Native size | Drawn at | On the panel |
| --- | --- | --- | --- |
| top screen | 400×240 | 2x, 800×480 | the game's view widened to 4:3, box-filtered onto the whole 640×480 upper panel; the 2D layer at 1:1 |
| top screen, letterboxed (`lever 0`) | 400×240 | 1.6x | 640×384, centred, 48 px bars above and below |
| bottom screen | 320×240 | 2x | 640×480, the whole lower panel |

On the RG DDS the panels are the other way round: the `Activity` on display 0 has the upper panel and
the top screen, and the `Presentation` on display 2 the lower panel and the bottom screen
([The RG DS](03-rg-ds.md#the-rg-dds)). The default picture there is 3x on both: 400×240 at 1200×720
and 320×240 at 960×720, each on its whole panel. The top panel has the 3DS screen's own shape, so
the view is not widened.

Upscaling is nearest only. [Graphics](06-graphics.md) explains the widened view and the 2D
layer.

### No single-display fallback

The split layout is the only layout. When the app finds no presentation display, it stops with
the line `FAIL no presentation display: one screen has nowhere to go`.

We chose this on purpose. Every device we support has both panels. A
single-display layout would need a second composition path, a focus switch between screens and
its own tests. The settings are a separate activity, not an overlay, so no screen ever takes
the key focus from the game.

## Input

The app process writes one input sample into the boundary at every event. The guest process
reads the sample once per guest frame and gives it to `hid:USER`.

A sample is protected by a sequence lock: `input_seq` is odd while the app process writes, and
even when the words form one whole sample. The guest process never waits for the app process.
If it reads a torn sample several times, it keeps the old one.

### Buttons and the latch

The twelve 3DS buttons are bits 0-11 of "PAD State" on 3dbrew's HID page:

| 3DS | RG DS |
| --- | --- |
| A, B, X, Y | A, B, X, Y |
| L, R | L, R |
| START, SELECT | START, SELECT |
| d-pad | the hat axes |
| circle pad | the left stick |

A short press can begin and end between two guest frames. The latch (`input_pressed`) holds
every button that was down in any sample since the guest process last acknowledged a sample
(`input_ack`). So the game sees each press for at least one frame.

### Circle pad

The left stick gives Android's `AXIS_X` and `AXIS_Y`, each from -1 to 1. `app/jni/input.h`
converts them:

1. Inside a radius of 0.10 from the centre, the pad is centred. This keeps a resting stick's
   noise out of the game. The game has its own, larger dead zone.
2. A vector longer than 1 is shortened to length 1. The 3DS circle pad is round, and a square
   stick's diagonal would otherwise reach a radius that no 3DS reports.
3. Each axis is scaled to ±156 (`kCpadMax = 0x9C`, from the HID page), Y positive up.

### Touch

Touch goes only to the lower panel. A point maps through the place where the app draws the
bottom screen, at 2.0x on the RG DS:

```
x_3ds = floor((x - left) * 320 / w)
y_3ds = floor((y - top)  * 240 / h)
```

Surface pixels 2n and 2n+1 both give 3DS pixel n. There is no offset and no dead zone. A point
off the image is no touch, because a 3DS has no touch outside its screen.

### Aiming by motion

The game aims in first person with the 3DS gyroscope, which `hid:USER` reports in a ring of its
shared memory. A thread of the app process reads the device's gyroscope and accelerometer
through an `ASensorEventQueue` with its own looper. It integrates the turn and writes three
accumulated angles (yaw, pitch, roll) and a low-passed gravity vector into the input sample:

| Field | Unit | Note |
| --- | --- | --- |
| `input_gyro_yaw`, `_pitch`, `_roll` | 2⁻¹⁶ degree | each wraps modulo 2³², so the guest takes the difference of two samples |
| `input_grav_x`, `_y`, `_z` | 1/512 g | in the lower panel's frame; all three 0 means no sensor |

The axes are the player's: yaw is positive when the device turns left, roll is positive when
it rolls clockwise. Android reports the sensors in the device's natural orientation and does not turn
them with the picture. The app therefore turns each event by the lower screen's
`Display.getRotation()` (`app/jni/motion_core.h`, `to_screen`). The RG DS reports 0, so nothing
changes there. The panels of the RG DDS are portrait by nature and report 1. A thread of its own keeps the sensor events out of the queue of the UI
thread and the render thread.

The guest's `hid:USER` turns the angles into ring entries. We read from the game code how the
game uses them:

- one fixed step of 0.01 s per ring entry;
- a stillness and drift filter;
- a dead zone of 1.8 °/s;
- an amplification of 2.1 on yaw and 1.46 on pitch.

The writer avoids the dead zone and carries the rounding residue to the next entry, so slow turns are not lost. The
accelerometer keeps the game's own "up" correction true.

The render thread pauses motion when it stops taking frames for the menu. The Activity
also pauses motion when it leaves the screen. Under `g_present_mu`, either may resume motion
only when both pauses have ended and the run is still active. The sensor thread turns off
both sensors. Event publication and pause share a lock so even a batch already being read
cannot write a turn after pause returns. On resume we discard events older than the resume
time (Android sensor timestamps and `CLOCK_BOOTTIME` include suspend). The first fresh gyro
event sets the time and rate for the next interval. The accumulated angles stay intact,
even if the looper missed the entire pause.

Aiming by motion is on by default. Sensitivity and inversion are settings.

### Keys of the port

The stick clicks are free on the 3DS layout, so the port uses them:

| Keys | Action |
| --- | --- |
| L3 | a mark in the recording ("it stutters here") |
| R3 | the fps counter on or off |
| L3 + R3 | save a savestate |
| SELECT, then L3 + R3 | load the savestate |

| L2, R2 | hold a finger on item slot I and II (the menu's "Controls" chooses) |
| D-pad left, right | Iron Boots, Hover Boots: on, and off at the next press (the same page) |

L2 and R2 are not 3DS buttons. While one is held the app writes a touch in the middle of the chosen
button of the bottom screen; a real finger wins. So a slot works as under a finger, held items
included, and on every version of the game. The touch is there on the game's other screens too.

On the RG DS the joypad's key layout has L2 and R2 as keys (312, 313) and as trigger axes; the app
takes either, and both at once are one press (checked on 2026-12-18 with `sendevent`).

The boots need the game's own code: see [Native execution](04-native-execution.md#the-boots-on-the-d-pad).
The d-pad still reaches the game, which uses it in its menus.

A chord fires once, at the press that completes it. A held chord does not repeat. SELECT is
kept from the game while a load's chord holds it. L3 and R3 alone act on their release.

### The menu

Both devices have a key with Anbernic's mark beside the home key. It opens a menu over the
game. On the Plus the key is the joypad's `BTN_MODE` (316), read at the device on 2026-12-14; the home key
is another device (`adc-keys-back`, 309), so the two cannot be confused.

While the menu is open the game stands still. The render thread reads no frame, so the guest
process waits on the full frame queue, as it does while the app is away, and the sound is
paused. The top screen keeps its last picture, dimmed, under a line with the time and the
battery. The bottom screen shows the list. The d-pad, A, B and the finger go to the menu and the
game gets no input. A button still held when the menu closes stays up for the game until it is released,
so the A that chose "Resume" does not also act in the game.

| Entry | What it does |
| --- | --- |
| Resume | closes the menu; B and the menu key do the same |
| Save state, Load state | one of four slots, `states/slot1` to `slot4`; left and right choose the slot |
| Pictures a second | 30 or 60, at once while the game runs: 60 draws a picture between two steps of the game's logic ([Native execution](04-native-execution.md#picture-in-between-lever)). The default is 60 on the RG DDS and 30 on the RG DS and the RG DS Plus (the maintainer, 2026-12-17); a choice is kept as `fps=30` or `fps=60`. All three supported regions offer both settings |
| Top screen size | Plus supports 800x480, 1024x576 or 1024x768. Standalone Android offers resolution and screen shape. Changes take effect at the next start. |
| Frame counter | R3's counter, at once |
| Controls | its own page: L2 and R2 (off, item slot I or II, Ocarina, View), the d-pad's left and right (off, Iron Boots, Hover Boots), the stick's dead zone (0 to 30 % of its range). Each applies at once |
| Game language | Auto or one of the languages the version has (USA English, French, Spanish; Europe English, French, German, Italian, Spanish; Japan only Japanese); takes effect at the next start |
| Screenshot | both screens without the menu, top above bottom, as a PNG in `screenshots/` |
| Info | the build, the sizes the screens are rendered at, the run's folder |
| Quit game | asks once, then ends the run as the held home key does. On Android the app closes and its task leaves the recents list, so the launcher is back; until 2026-12-19 it stayed, with the line of how the run ended over the frozen screens. That line is now only for a run that ended by itself |

The finger chooses the row under it while it is down, so one that landed beside its row can slide
onto it; lifting it does what the row does. On a value `< ... >` the left half steps back and the
right half steps on, anywhere else on the row the finger is A. A save and a load cannot be taken
back: there the first tap only chooses the row, and a tap on the chosen row saves or loads. A finger
that was on the screen when the menu opened or closed counts for nobody until it is lifted.
A menu key cancels a held touch. Moving or lifting that finger cannot act on the new selection,
even if another key returns to the original row, page or slot. Android's ACTION_CANCEL also
discards the tap. Only a fresh ACTION_DOWN starts another gesture. During play, cancellation
releases the finger just as lifting it does.

While "Save state" or "Load state" is chosen, the top screen shows the slot in its middle, two
fifths of the screen wide: the top screen's picture as it stood at the save, the slot and the time.
The menu's save keeps that picture, at most 480 pixels wide, as `picture.ppm` in the slot's
directory ([Savestates](../savestate.md)). An empty slot says "Empty", a slot saved before
2026-12-19 "No picture".

A save or a load closes the menu first: the guest process must run to answer it. A load starts
a new guest process from the slot, which takes some seconds. The chords of the stick clicks
keep their own state, `states/quick`.

The menu's picture is drawn on the CPU with the port's own 5x7 font into a canvas of half the
panel's size (the top's has the whole panel's, for the slot's picture), uploaded as a texture and
blended over the screen. We did not render text with
GL draws per glyph: the menu changes only at a key press, so one upload per change is cheaper
and the same code paints the picture in the host test. The screenshot's PNG stores its pixels
uncompressed (4.7 MB for both panels), because the port has no compressor and a stored PNG
opens in any viewer.

The settings live in `settings.txt` in the run's folder. Without an `fps` line the device's default
holds, so a choice made on one device is not carried as a default to another. `okarina-linux` reads it at the
start; an explicit `--native` or `--render` wins over the file's size.

The game asks cfg:u for its language once, at its start, so the menu's choice waits for the
next start. The menu learns the version from the guest's `guest: title <US|EUR|JPN>` line and
says "not known yet" before it. A chosen language goes to the guest as `--language`; Auto passes
what the platform gives: on Android the APK's `lang` setting or the device's language, on the
Plus nothing, which is English (BananaOS sets no `LANG`, checked 2026-12-14). The menu's own
words stay English: its font has ASCII only.

On the RG DS (Android) the same key is scancode 68, `KEYCODE_F10` through the joypad's key
layout, and the system already uses it: at every press `system_server` moves the key focus to
the other display (`KEYCODE_F10: switchFocusedScreen` in logcat, 2026-12-14). The app cannot
stop that; consuming the key does not. So the app takes the key for the menu and makes the
focus move harmless: the window on the second display takes the focus too and hands its keys
and joystick events to the activity. Before, that window refused the focus and the buttons
were dead after every second press of the key.

The Android builder and developer shell use a separate settings screen for size.
The standalone APK uses the same menu row as the Plus, with Android presets instead.
The menu had a "Brightness" entry on the Plus until 2026-12-19. The maintainer had it taken out on
every device that day. An app could not have offered it for both panels everywhere: on the RG DS
no window and no setting an app may write moves the top panel's backlight (a test app, 2026-12-19:
0.7 on the bottom's window took its backlight from 24 to 179 of 255, the top's stayed 36 with every
way tried); on the RG DDS each window moves its own panel.
The menu had a "Smoothing" entry until 2026-12-14 (the smoothed upscale of
`docs/architecture/06-graphics.md`). It is gone: the filter cost GPU time that the fight against
Ganondorf does not have (`docs/architecture/07-audio.md`). A `smooth=` line in an older
`settings.txt` is ignored. A slot takes about 45 MB
(measured on the Plus on 2026-12-14, one save in the Kokiri replay).

### HOME and SLEEP

A 3DS tells an application when the player presses HOME or closes the shell. The app does the
same when it leaves the screen:

- The screen goes off (power key, the shell closed): the game gets SLEEP through `apt`.
- Any other leave (HOME, the recent apps, another app in front): the game gets HOME.

The app writes `app_event`: the newest event in bits 0-7 and a count in bits 8-31. The guest
process takes the word once per frame and holds a new event until `apt` can take it. Several
events while the app is away count as one: the player's last step decides. We did not use a
queue, because a queue would make the game replay a pause that the player has long ended.

While the app is away, the guest process waits on the full frame queue, so the game does not
run on.

## Savestates

A savestate is one moment of the game that the player can load again in seconds. It has two
parts:

| Part | File | Written by | Holds |
| --- | --- | --- | --- |
| the guest's part | `guest.bin`, `savedata/`, `meta.txt` | the guest process | guest memory, the HLE state, the scheduler, the threads, the save files |
| the renderer's part | `renderer.bin` | the app process | the PICA200 register file and shader memory, VRAM and the linear heap as the renderer has them, which buffers the screens show |

The renderer must store its own part. The game writes a PICA200 register only when its value
changes, and the guest process does not parse the command lists. So only the renderer knows
the state that the next picture depends on.

### What the guest's part stores

`docs/savestate.md` has the full format (version 4). In short, `guest.bin` stores:

- every range of the guest's address space, with its writability, and the bytes of every
  writable range and of the read-only ranges that the HLE writes (VRAM, the configuration and
  shared pages, HID's block); pages of zeros are left out;
- every live kernel object, with pointers written as indices, and the handle table;
- each thread's record and its saved registers, the virtual clock and the scheduler counters;
- the globals of each service: GSP, APT, HID, the DSP with its 24 voices, `fs:USER` with its
  open save files, `y2r:u`;
- the shadow of the write tracking, so the frame records after a load are equal to those of a
  run that was never stopped.

It does not store `.text`, `.rodata` or the stub area. The new process makes them again, and an
FNV-1a 64 hash of the patched game image proves they are the same.

### The save point

A state is written at one place: right after a VBlank pair, before that frame's input. At that
moment no thread holds the guest lock, and every thread is parked in a blocking call. A spike
showed that every parked kind resumes exactly in a new process (20 of 20 cases on the RG DS,
under the seccomp net).

### The refusal rule

A save that cannot be taken exactly is refused by name. It never ends the run and never leaves
a directory. Examples of a refusal:

- a thread is inside a call that the seccomp safety net answers (its float registers are in a
  signal frame, not in its saved record);
- the frame record of the current frame already holds data;
- the renderer did not write its part;
- a kernel object has a reference that no module declared;
- a file in the save folder that the game could not have made.

The app shows the reason for 3 s over the lower panel and writes it to logcat:
`state: save refused: <why>`.

A load checks everything before it touches guest memory: the magic, the version, the image
hash, every record's size, every index and every stored address. A hostile file for each field
is in `tests/guest/state_hostile.sh`.

### Save and load over the boundary

A save:

1. The app process writes a request into `app_state`, with the directory in `app_state_path`.
2. At its next VBlank pair, the guest process asks the app process for the renderer's part
   (`renderer_ask`) and copies its own part into memory.
3. The app process has finished every frame before the state's. It writes `renderer.bin`'s bytes
   and the slot's picture into shared memory that both processes have (`--state-part-fd`), and
   answers. The game goes on.
4. A thread of the guest process writes everything into `<dir>.tmp`, syncs it, renames
   `<dir>.tmp` to `<dir>`, syncs the parent directory and answers `kStateSaved`. The panel says
   "Saved" only then.

So the game stands for the copies and not for the disk. Until 2026-12-19 it stood until the files
were synced, 4.4 to 7.3 s on the RG DS Plus ([Performance](09-performance.md), "A savestate on the
RG DS Plus"). The end of a run waits for the thread.
One further request can wait during the write. The menu and stick clicks reserve the same place
atomically. Only the render thread handles pictures. It keeps the waiting menu request's action,
slot and picture together until it sends the request to the guest. The app reports further requests
as busy and logs any waiting request it cancels when the run ends.

The rename makes the save atomic: a kill during a save leaves the old state or none, never a
partial one. On Android's shared storage, `renameat2` with `RENAME_EXCHANGE` fails with
`EINVAL`, so there the guest process renames through `<dir>.old`. If the primary name is missing, the menu reads the date and optional picture
from a backup with a regular `OOT3DSST` marker. It sends the primary name after any pending save
finishes, so only the guest restores the backup during play. After the guest exits, the app itself
restores a quick state on request before opening `renderer.bin`.

Before the copies, a quicksave in shared storage
held the game for 1.78-1.88 s on the RG DS, against 1.09 s in private storage. On the RG DDS it was
0.38-0.56 s, against 0.23-0.38 s (2026-12-19, `docs/savestate.md`).

A load does not happen inside the running guest process. A guest's threads cannot be replaced
in a running process. So:

1. The app process asks for a load.
2. The guest checks the records, pages and live save files against the requirements of a fresh
   guest. It asks the app to check `renderer.bin` against the saved frame. Either side can
   refuse the load and keep playing.
3. After both checks succeed the guest answers `kStateLoading` and ends with exit code 7.
4. The app opens the renderer session from `renderer.bin` and makes a new boundary file whose
   `first_frame` is the state's frame.
5. It starts a new guest process with `--state-load <dir> --state-saves live`.

A load on the RG DS took 0.24 s. On the RG DDS the first picture came 0.33-0.57 s after the key press. `--state-saves live` leaves the player's own save files as they
are. A load on the host uses the state's copy of the save files instead.

A run is deterministic, so a loaded state can be checked against the run that was never
stopped. `tools/state-same.sh` saves at frame N, loads, runs to frame M, and compares the
guest log, the GX fingerprints and (with `capture`) the pictures. It prints `STATE: SAME`.

## Getting the game onto the device

The repository, the APKs we publish and the builder carry no game data. The player supplies
their own decrypted dump of `CTR-P-AQEE` Rev 1.

### The rule on keys

The port never handles key material: no AES, no keyX or keyY, no tickets. It accepts only a
container that the player has already decrypted with their own tool. `romtool verif` proves
that an image is decrypted without any key: it checks the exheader hash, the superblock hashes,
the per-file hashes and the hash tree. An encrypted dump is refused by name.

A decrypted container still holds a compressed `.code`. `romtool` decodes it into `code.elf`
without any key (see [The 3DS](02-3ds-hardware.md)).

### Standalone Android launcher

After storage access is granted, `Main` settles the old folder name before
`Launcher` creates or scans `Okarina-RGDS` on the selected volume. On API 30+
`StorageManager` supplies the directories and IDs of mounted, writable removable
volumes. On earlier versions the launcher uses primary storage. Only the ID
is saved. A missing ID on a later launch returns to the picker before any
folder is created. Switching volumes leaves each folder and its saves intact.
A failed directory listing gets its own error message.
While waiting for a ROM, the launcher scans again on resume. **Search again**
also works when a USB transfer leaves the app in the foreground.

The picker reads usable space from the private files directory and the
mounted card. The import checks the staging directories again after clearing
unfinished files. The 510 MB budget covers a new import alongside any existing
game. For SD installs it is split into 500 MB for RomFS and 10 MB internally
for the executable and stamp. This excludes the original ROM and later
graphics caches. Low space does not prevent selecting an installed game.

Each volume has a separate installation. Internal storage keeps the original
private `files/game` layout. For a card, the private runtime directory is
`files/card-<volume ID>`. It holds the executable, stamp, settings and caches.
The importer writes RomFS directly to the matching Android app directory
on the card, in the inactive one of `game-0` and `game-1`. No full internal
copy is needed. A private symbolic link at `game.next/romfs.bin` points to
that file. Before stamping, the app checks its length against the import
result. `GameStore` publishes the link and executable together by renaming
`game.next` to `game` after moving the previous game aside. Recovery restores
the old directory if publication was interrupted. Only after publication
does it remove the previous data. A launch checks that the link targets one
of the two slots on the selected card. Uninstalling removes app data, while
shared saves stay intact.

Before import, the launcher records the original file identity, size and
modification time in memory. Only a successful publication offers removal.
A keeps the ROM. X opens a confirmation and Y permanently removes the file.
The confirmation uses a different touch row. Before deletion the app checks
storage access, the selected volume, the installed game stamp and the original
file attributes again. A missing file key or a symbolic link skips the offer.
No delete request survives a restart.

### Three earlier packaging methods

We built the ways onto the device in this order:

| Way | Where it runs | What it does | State on 2026-12-09 |
| --- | --- | --- | --- |
| PC builder | the player's computer | `oot3d-builder build --rom <rom> --out <apk>`: checks the dump, writes `code.elf` and the RomFS into a copy of the template APK, signs it with a key it keeps for the player | built; frozen at its command line |
| import in the shell APK | the RG DS | finds the dump in `OoT3D-Native/`, checks it, copies the RomFS and writes `code.elf` into the app's private storage | built |
| builder APK | the RG DS | reads the dump, builds and signs the game APK on the device, installs it through Android's package installer | built and run on the RG DS; replaces the two above once it plays from a clean device |

All three use the same template APK: a shell without game data. A game APK has its own package,
`dev.oot3dnative.game`, and the dump's own HOME Menu icon. A developer build,
`dev.oot3dnative.app`, stays separate.

In a game APK, the RomFS is stored uncompressed and 4-byte aligned in
`assets/game/romfs.bin`. The guest process reads it in place from `base.apk` with `pread`:
`--romfs <sourceDir>/base.apk:<offset>:<size>`. Nothing is stored twice. `code.elf` is
unpacked once into `files/` at the first start.

Measured on the RG DS:

| Step | Time | Source |
| --- | --- | --- |
| import in the shell APK (check, copy while hashing, `code.elf`) | 11.07-11.22 s | measurement log, 2026-12-05 |
| builder APK: build of the 474 MB game APK | 12.5-13.7 s, of which the dump read 7-8 s and the v2 signature 1.1 s | a spike, 2026-12-08 |
| builder APK: first install, with one Install tap | 13.4 s | `docs/builder.md`, 2026-12-09 |

The first install needs the "install unknown apps" switch and one Install tap. A later build by
the same builder installs as an update without a dialog on Android 14 and keeps the game's
private files.

The signature is APK Signature Scheme v2 with RSA-2048 and SHA-256, made with Android's own
APIs. No third-party library is used. The builder makes the player's key at the first build
and keeps it in its private storage. If the key is lost, the builder guides the player through
one reinstall.

### Settings

The standalone Okarina.apk offers storage selection and launcher language before play. Its manifest omits
SettingsScreen. Motion aiming stays on at 100% without inversion. Before choosing Vulkan or
GLES, Launcher.displaySettings reads the menu's view and counter from files/settings.txt.
The first view is 2x full panel (4:3 on RG DS). The RG DS offers 2x, Panel and 1x for both
4:3 and 5:3. The RG DDS offers those resolutions at 5:3 only. Old settings.properties files
do not affect this app.

A builder-generated game APK carries its settings in `assets/settings.properties`: resolution (2x, panel size,
1x), the 4:3 top screen, aiming by motion with sensitivity and inversion, and the fps counter.
On the RG DDS the settings screen offers 3x and 1x, and no 4:3: its top panel is 5:3 and
3x is its panels' size, so the other choices would change nothing (`Settings.java`, `forStart`).
Sound is always on. Settings that the game's own settings screen changes go into
`files/settings-override.properties`. At start the order is: intent extra, then the override,
then the builder's value, then the built-in constant. A rebuild with a new builder value wins
over the player's older override of the same key.

### Where saves live

A packaged or imported game keeps its saves on the selected shared volume. On internal storage the path is
`/storage/emulated/0/Okarina-RGDS/saves/savedata/`, and its savestates in
`Okarina-RGDS/states/`. An uninstall does not remove this folder. A new install, even one signed
with another key, finds the saves there. The game needs "All files access" for it; on the RG DS
and the RG DDS this is granted by default.

The price is weaker protection. Any app with all files access can change these files. The
checks for a private directory (mode 0700, own uid) cannot hold on shared storage.

Recordings, the shader cache and the private game import are lost with an uninstall.

The folder was named `OoT3D-Native/` before; the app renames an old one at its start
(`SharedFolder.java`).

## Play recordings

The app records each run that has no input script and does not start from a savestate. It
keeps the newest recordings in `files/recordings/` with a copy of the save as it was before the
run. With `--record-input <file>`, the guest process writes all input that `hid:USER` takes from
the app as an input script:

- a line at each frame where the buttons, the circle pad, touch, the gyroscope turn or the
  gravity change;
- HOME and SLEEP at the frame where `apt` took them;
- each open of a save file as an anchor, so a replay on another build stays in step;
- each mark of the player (L3) as a comment `# mark <k> at frame <n>`;
- every 600 frames the GX fingerprint: the count and the FNV-1a hash of the command lists so
  far.

`tools/recording.sh pull` gets the recording from the device. `tools/recording.sh replay` runs
the game code on the host with the recorded input and the save as it was before the run, and
compares the logs and the fingerprints:

```
REPLAY: SAME <k> lines and <j> GX fingerprints through frame <n>
```

This works because the guest process is deterministic: the virtual clock moves only with the
game's calls, and all host input follows guest progress. A recording of a hang on the device
names the hang on the host, where a debugger can look at it. The marks lead straight to the
frame where the player saw a stutter.

## Sources

- `runtime/shared/boundary.h`: layout version 13, offsets, futex words, lock, input, events, savestate words
- `app/jni/app.cpp`, `app/build.sh`: `posix_spawn`, `libguest.so`, `boundary.bin`
- `app/jni/guest_file.h`, `app/jni/read_ahead.h`, `app/linux/cli.cpp`: `slow_files`
- `app/jni/input.h`, `app/jni/input.cpp`, `app/jni/motion.cpp`: dead zone, circle pad, touch mapping, sensor thread
- `app/src/dev/okarina/app/Main.java`: the `FAIL no presentation display` line
- `docs/savestate.md`: state format, save point, refusal rule, load by restart, chords, shared storage
- `docs/builder.md`: PC builder, import, builder APK, settings override, saves in shared storage
- `docs/guest-process.md` §11, `tools/recording.sh`: recordings and `REPLAY: SAME`
