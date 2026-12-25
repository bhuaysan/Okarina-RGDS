# Sound

This chapter explains how the game makes sound on a 3DS and how the port does the same work on
the RG DS. On the 3DS a separate sound processor, the DSP, mixes the game's voices. The port does
not run the DSP's program. Our C++ code in the guest process reads what the game writes for the
DSP and mixes it. The app process plays the result through Android's AAudio. The sound output is
also the port's only real-time clock, so this chapter explains the pacing of the whole game too.

## The DSP on the 3DS

The 3DS has a DSP that runs its own firmware. The game loads that firmware with the service
`dsp::DSP` and then talks to it in two ways: through pipes, and through a shared memory region.

### The service dsp::DSP

The game sends these service requests at its sound start-up (in this order, as the port's log
shows them):

1. `LoadComponent` gives the DSP its firmware. The port answers it and maps DSP memory.
2. `RegisterInterruptEvents` gives the service the game's event for pipe and audio interrupts.
3. `GetSemaphoreEventHandle` gets the event of the DSP semaphore.
4. `SetSemaphoreMask`.
5. `WriteProcessPipe` writes 4 bytes to pipe 2: the start command.
6. `SetSemaphore` with the value `0x4000`, twice.
7. `ReadPipeIfPossible` reads the DSP's answer on pipe 2, twice.
8. `ConvertProcessAddressFromDspDram`, 30 times: it turns DSP addresses into the game's addresses.
9. `GetHeadphoneStatus`.

Later the game's sound thread waits on its event once per audio frame. When the event comes, the
thread writes the next audio frame's voice settings into DSP memory.

### DSP memory

DSP memory is `0x80000` bytes at `0x1FF00000`, readable and writable by the game. Two areas of
`0x8000` bytes each hold the structures that the game and the DSP share:

| Area | Address | Role |
| --- | --- | --- |
| 0 | `0x1FF50000` | the game writes even audio frames here |
| 1 | `0x1FF70000` | the game writes odd audio frames here |

Each area starts with a 16-bit frame count. The area with the higher count is the current one.
Inside each area there are 15 structures. The ones that matter most:

| Structure | Writer | Content |
| --- | --- | --- |
| input configuration | game | 24 inputs (voices), 192 bytes each: buffer address and size, format, rate, gains, filters, flags |
| input status | DSP | 24 inputs, 12 bytes each: enabled, sync count, play position, buffer id |
| ADPCM coefficients | game | 16 coefficients per input |
| DSP configuration | game | master volume, output mode, aux buses |
| intermediate mix | game and DSP | the aux buses' samples, for effects that the game itself computes |

On a 3DS, the firmware tells the game where these structures are. It sends their DSP addresses
on pipe 2 after the start command. The saved page says that these addresses change with the
firmware version. Our HLE never runs a firmware, so we chose our own layout. Each structure gets
its own range, large enough for everything the game's code touches. The count must be exactly 15.

### The audio frame

The DSP works in audio frames of 160 samples. Its native rate is 32728 Hz. So an audio frame
lasts 4.889 ms, and there are about 204.55 audio frames in one second. At each audio frame the DSP
does this:

1. It reads the current area.
2. It decodes each active voice from its buffer and resamples it by the voice's rate.
3. It applies the voice's filters and gains and adds it into the mixes.
4. It scales the sum by the master volume and sends it to the speaker.
5. It writes each voice's status back, so that the game knows where each voice is.
6. It signals the game's event.

## What the game writes

The game's own sound library runs as game code on the ARM CPU. It plays sequenced music and
effects from the sound archive in the RomFS. It writes only the voice settings that changed, with
a dirty flag per field, into the area of the current frame's parity. So no single area holds a
whole voice. The DSP side must keep 24 voice states of its own and apply each changed field.

A spike recorded both areas at every audio frame over 3000 frames of the title sequence. It
found:

- The 32-bit address fields have their two 16-bit halves swapped. The dirty-flag word does not.
- Buffer addresses are physical FCRAM addresses. The game's virtual address is the physical
  address minus `0x20000000` plus `0x14000000`.
- In the title sequence every voice was mono DSP ADPCM. Up to 20 voices played at once.
- The rate is a multiplier of the native rate, between 0.37 and 1.23 in that run.
- While nothing wrote the voice status, the game sent the same voice starts again every second
  frame. The game reads the status back. Without it, every sound would restart.

The bit-to-field table of the dirty flags is on no public page. We found it in the game's own
setter code, one setter address per bit. The table is in `runtime/hle/ipc_dsp.cpp`.

## What the port does

The port does the DSP's work in the guest process, in C++, once per audio frame. We call this the
DSP HLE. The DSP firmware never runs. Nothing that the game sends needs the firmware's code. The
game only needs the documented memory interface.

### When an audio frame happens

The audio frame runs on the virtual clock, like VBlank (see
[Kernel and services](05-hle-kernel-and-services.md)). Audio frame `k` falls at
`ceil(k × 268,111,856 × 160 / 32,728)` ticks, which is about 1,310,740 ticks per frame. The
scheduler raises it at an idle: a moment when no game thread can run. At that moment the game's
sound thread has finished writing its area.

The first form of the port raised one audio frame per VBlank pair: 60 a second instead of 204.55.
The game's sound then played at the wrong speed. A spike found the rate on a saved page that
nobody had connected to the code. We moved the audio frame onto its own grid of the virtual
clock.

At each audio frame the handler does these steps (`dsp_voices_frame`):

1. Find the current area by its frame count (the 16-bit count wraps, so "higher" is modulo
   2^16). If both counts are equal, the game has not written yet: output silence.
2. Apply the DSP configuration: master volume, aux bus settings.
3. For each of the 24 inputs, apply the dirty fields and the ADPCM coefficients.
4. Mix each active voice into the main mix and the aux buses (below).
5. Add the aux buses that the game returned, scale by the master volume, saturate to 16 bits.
6. Write the input status of every voice into both areas.
7. Give the frame to `--audio-out` and to the boundary's audio ring.
8. Signal the game's event.

The status goes into both areas because the game reads it from one of them, chosen by a flag of
its own. The handler does not need to know which.

When a voice's last buffer ends, its status says "not enabled" and, for one audio frame, flags
buffer id 0. The game takes a buffer off its list only when the flag is set and the reported id is a
different one (`0x004A05D4`, `0x004A3BB4`), and its own ids start at 1. Without the flag the sound
never ended and kept its place in its sound player. That is how Link lost his voice ([voice buffer measurements](../open-points-history.md#20-voice-buffers)).

### The mixer

| Part | What the port does |
| --- | --- |
| formats | mono PCM8, PCM16 and DSP ADPCM (the GameCube format: 8-byte frames of 14 samples, a header byte with predictor and scale) |
| looping | an embedded buffer, then queued buffers, with the loop flag |
| rate | the position moves by `160 × rate` samples per frame, kept with 16 fraction bits |
| interpolation | linear, between sample `n - 1` and sample `n` |
| filters | the simple filter (one pole) and the biquad filter (two poles, two zeros), in integer arithmetic |
| mix 0 | 4 gains per voice: two left, two right; left is left A plus left B, right is right A plus right B |
| mixes 1 and 2 | the two aux buses, 4 channels each |
| master volume | one float from the DSP configuration |
| output | stereo, 16-bit, saturated |

The game asks for interpolation mode 0 with polyphase select 1 or 2. The page names those values
but not their filters. We use linear interpolation for both. This is an approximation, and only
the ear can judge it.

The filters follow the page's formulas. The simple filter is `y[n] = b0 × x[n] + (-a1) × y[n-1]`.
The biquad is the direct form 1 of a normalized two-pole filter. The DSP stores `-a1` and `-a2`,
so it adds those terms. The game's own values confirm the sign. Under water the game turns on the simple filter as a
low-pass with a gain of 1.0 at 0 Hz.

### The aux buses

The DSP has no effects of its own in the port. The game makes its effects in its
own code on the ARM CPU. It uses the aux buses for that:

1. The mixer sends each voice's mix-1 and mix-2 signal into the two aux buses.
2. It writes the buses into the intermediate-mix structure of the other area.
3. The game reads them there, applies its effect, and writes the result back in place.
4. At the next audio frame that area is current. The mixer adds the game's result to the output.

So the effects come one audio frame late. A probe confirmed the layout. An impulse written into one word came back from the game's effect,
spread across the following words, 13 and more frames later.

### What stops

Every feature that the mixer does not have stops the guest process with a STOP line that names
it. The mixer never plays a guessed sound. These stop by name:

- a stereo voice, the IMA codec or an unnamed codec, a fade
- a filter bit that the page does not name
- an interpolation mode other than 0
- a gain, a rate or a master volume that is not a finite number
- a DSP effect block in the aux configuration that is not zero
- a voice that plays before the game has set the master volume

One format bit, "front bypass", has a name in a public header but no description. The game sets
it from the start of a new game. The mixer ignores it.

### Sleep and wake

When the player presses HOME or the device goes to sleep, the game puts the DSP to sleep:

1. It writes state 3 (sleep) to the pipe.
2. It reads the reply register: the port answers 1.
3. It unregisters its event and sends `UnloadComponent`.

While the DSP sleeps, the scheduler raises no audio frames. To wake it, the game sends
`LoadComponent` again, gets a new event and writes state 2 (wake).

### --audio-out for tests

On the host, `--audio-out <file.wav>` writes every audio frame of the mixer into a WAV file:
32728 Hz, stereo, 16 bits, 640 bytes per frame. It changes nothing else in the run. The header's
sizes are written again after each frame, so the file is complete whatever ends the process.

Runs on the host are deterministic, so the same run gives the same WAV file. With 60 frames from
boot the file holds 1 s of sound: 204 audio frames. The mixer's tests use synthetic tones that we
encoded ourselves.

## The audio ring in the boundary

The guest process and the app process share the boundary file (see
[Boundary and app](08-boundary-and-app.md)). The audio part of it is a ring:

| Field | Value | Meaning |
| --- | --- | --- |
| entry | 640 bytes | one audio frame: 160 stereo samples, 16-bit, left and right interleaved |
| ring size | 32 entries | 156 ms at 32728 Hz |
| high-water mark | 8 entries | 39 ms; the guest process waits while this many entries are unread |
| `audio_written` | guest | audio frames written in total |
| `audio_read` | app | audio frames read in total |
| `audio_signal` | app | futex word, increased after reads, mark increases and stop requests |
| `audio_dropped` | guest | audio frames not written because the app was stalled |
| `audio_timeouts` | guest | waits that ended by their timeout |

Each counter has its own cache line. The guest process writes an entry, then stores `audio_written` with
release order. The app loads `audio_written` with acquire order, copies the unread entries, then
stores `audio_read`. So no entry is ever read while it is written.

The high-water mark of 8 entries is two of the RG DS mixer's 20 ms bursts. The app can set
another mark from 1 to 32 without a change of the boundary's layout.

### Back-pressure

When the app reads the ring, the guest process writes an audio frame only while the unread count
is below the current mark. Otherwise it waits on `audio_signal` at that idle. So the app's reading paces the game.

The app can stall, for example during a long system pause. The game must not stall with it for
ever. The rule is:

1. A read, a higher mark or a stop request wakes the guest. The wait can also time out.
2. After a timeout the guest process checks the app's lock on the boundary file. If the app is gone, the
   guest process ends.
3. If the app is alive but does not read, the guest process drops each new audio frame at once and counts
   it in `audio_dropped`.
4. As soon as the app reads again, the guest process waits normally again.

The guest process drops the newest frame, not the oldest unread one. The app may be copying the oldest
one at that moment. With the drop, each entry always has one writer at a time.

## Pacing: real time enters only here

The game sees only the virtual clock. VBlank and the audio frame are points on that clock, and
nothing in the guest process looks at real time. On the host this keeps every run byte-identical:
nothing waits, and tests stay deterministic.

On the device, the speaker must play 32728 samples a second. The app's AAudio callback runs at the
real rate of the speaker. It takes audio frames from the ring, and the guest process waits when the ring
is full. So the guest process runs exactly 204.55 audio frames, and thus 60 VBlanks, per real second, as
long as it is fast enough. Sound and picture share one clock and cannot drift apart.

We looked at other clocks first:

| Option | Why not |
| --- | --- |
| the AAudio callback raises the audio frame | a real-time thread enters the guest process's scheduler; runs are no longer deterministic |
| the display paces VBlank | the display (about 60 Hz) and the audio crystal drift apart; the ring overruns or underruns within minutes without drift control |
| a timer on the host | a third clock, with both problems above |

The frame queue of the boundary also blocks the guest process when all three slots are full. Frame
records are deltas, so a dropped one would break every later frame. The app therefore replays
every frame record and shows only the newest picture. In normal play the frame queue has room,
and the audio ring is what holds the guest process back.

If the guest process is slower than real time, the ring runs empty. The app then plays silence and counts
it. The game itself runs slower but sounds right between the gaps. There is no time stretching.

## The app's sound output

The app's sound output is one AAudio output stream (`app/jni/audio.cpp`):

| Setting | Value |
| --- | --- |
| sharing mode | shared |
| format | PCM 16-bit, 2 channels |
| sample rate | 48000 Hz requested, so that Android does not resample |
| performance mode | low latency |
| usage | game |

The RG DS's mixer runs at 48000 Hz with 960-frame bursts (20 ms). It has no fast mixer, so AAudio
takes its normal path. The total output latency was not measured.

### Lightning on the RG DS

At 60 FPS the guest can draw an extra picture between game steps. During
Ganondorf's lightning the extra work can delay the next DSP writes until
AAudio runs out of samples. With Vulkan on the RG DS, selecting 60 FPS now
raises the audio target from 8 to 16 blocks. This gives the ring up to
39.1 ms more queued sound and enables the [reserve check](09-performance.md#sound-during-the-lightning-at-60-pictures-on-the-plus).
At ten blocks or fewer the guest skips the extra picture. The game's own
steps and the sample rate stay the same.

Selecting 30 FPS restores the eight-block target after the menu refill.
An explicit `--ei audiohw` fixes the target across menu changes. GLES and
the RG DDS keep their existing defaults.

On 2026-12-25 the RG DS replayed `20261221-014917-dev60-played` from boot
once per target with fresh copies of the same save, Vulkan 2× and
`--ei lever 1048 --ei profile 1 --ei warmup 145 --ei measure 105`.
The first run used `--ei audiohw 8`, the second the new default.
Both windows covered all four attacks and recovery. The second launch
restored the Vulkan driver cache. Preparation finished before warm-up.

| 105 s window | 8 blocks | 16 blocks |
| --- | ---: | ---: |
| Guest frames | 8704–14833 | 8710–15010 |
| Callbacks short of sound | 838 | 0 |
| Silent output frames at 48 kHz | 137830 (2871 ms) | 0 |
| AAudio xruns | 0 | 0 |
| New upper pictures per second | 58.3 | 57.4 |

The one-second log windows overlapping the four attacks starting at guest
frames 9775, 11375, 12445 and 14035 accounted for 723, 766, 666 and 717 ms
of silence with eight blocks. With 16 blocks the guest reported 126 steps
limited by audio alone over the full run. One short callback (790 missing
output frames) remained in the first ten seconds of warm-up.

### On the RG DS Plus

On the RG DS Plus the sink is a thread of its own that writes to an ALSA playback PCM
(`app/linux/audio_alsa.cpp`), one 10 ms period at a time. Its blocking write is the clock that
paces the game. Two settings decide how much sound waits between the guest process and the speaker:

| Setting | Default | Option |
| --- | --- | --- |
| ring high-water mark | 16 entries, 78 ms | `--audio-hw` (1-32) |
| ALSA buffer | 40 ms | `--audio-buffer` (10-500) |

The game makes sound until both are full, so the sound lags the picture by up to about 120 ms.
Before the flip thread, the defaults were 24 entries and 80 ms, about 200 ms of lag. With less,
the guest process's stalls ran the ring empty.

Replays on the device on 2026-12-14 (`tools/linux/play.sh replay`, silence counted after the
first 10 seconds):

| Scene | 24 / 80 ms | 16 / 40 ms | 12 / 40 ms | 8 / 40 ms |
| --- | --- | --- | --- | --- |
| boss fight, 220 s | 27 ms | 78, 82 ms | 192, 220 ms | 273 ms |
| Hyrule field, 230 s | 0 ms | 0 ms | 18 ms | |
| village, 330 s | | 0 ms | | |

Most of the boss fight's silence falls in its scene change at about 150 seconds. With 16 / 40 ms
the boss fight stays at 0.04 % silence, under the 0.1 % limit. With 12 / 40 ms it reaches 0.1 %.

The maintainer played the last fight against Ganondorf with 16 / 40 ms on 2026-12-14. The sound
matched the picture, but crackled where many effects were on screen: the lightning ball, the
spin attack, Ganondorf hit by his own lightning. That run's replay counted 1418 ms of silence
(0.49 %), and 1070 ms (0.37 %) with 24 / 80 ms. In both, the worst ten seconds held 475 ms. There
the game ran at down to 95 % of real time, a stall longer than either setting covers. The smaller
setting adds about 350 ms in shorter gaps around it.

The stall is the GPU's. A replay with `--profile 1` showed it in those seconds: the render
thread never waited for a frame and spent about 430 ms a second in the swap, and the guest
process waited for a free frame slot, not for the sound. It made 52-54 guest frames a second
instead of 60, so it made too little sound. The same replay with 16 / 40 ms and one change:

| Run | Silence after 10 s |
| --- | --- |
| as played: 2x, `--smooth 1` | 1418 ms (0.49 %) |
| 2x, `--smooth 0` | 536 ms (0.19 %) |
| 1x (`--native 0`), `--smooth 1` | 0 ms |

The crackle is the picture's cost, not the sound's: the lightning's effects fill more than the
GPU can at 2x, and the smoothing adds to it.

### The fight against Ganondorf without the crackle

Three changes of 2026-12-14 took the cost out at 2x. Each row is the same replay
(`build/plus-runs/20261214-190634-audio-16-40`, 16 / 40 ms, 2x, `--smooth 0`, `--profile 1`),
with nothing else measuring on the device and a start at 56 °C or cooler. "Slow seconds" are
the seconds of the heavy stretch, 225 to 300, in which the guest made fewer than 59 VBlanks.

| Build | Silence after 10 s | Silence, seconds 225-300 | Slow seconds of 75 | Wait for flips, ms a second |
| --- | --- | --- | --- | --- |
| `main` (cd69b92), 2 runs | 580, 781 ms | 445, 598 ms | 15, 16 | 311, 314 |
| the flip thread and the transfer's pass, 3 runs | 547, 133, 175 ms | 196, 112, 133 ms | 6, 3, 4 | 54, 115, 66 |
| and the present's sampler, 4 runs | 0, 0, 0, 0 ms | 0, 0, 0, 0 ms | 1, 2, 0, 1 | 105, 73, 120, 71 |

The first run of the second row has 309 of its 547 ms in one second outside the stretch (second
60): the guest made 40 VBlanks there while the render thread waited for frames, so that pause
was not the picture's.

1. **A present no longer waits for the flip in flight** (`app/linux/kms.cpp`, the flip thread).
   The render thread used to wait at each present for the event of the panel's previous flip.
   A picture whose GPU work missed its refresh came one refresh later, and the render thread,
   which needs 22-34 ms of CPU a picture, lost that time. Now one flip may be in flight and one
   held behind it; the flip thread submits the held one and reads the events.
2. **The DisplayTransfer's copy costs one read per pixel** (`runtime/pica/replay/targets.cpp`).
   Without the 2x1 downscale the pass copies a texel; it now does only that, into a texture
   cleared first so that the GPU does not load the old picture before it overwrites it.
3. **The sharp present costs one read per panel pixel** (`app/jni/blit.h`). The fragment
   computed its texel with integer arithmetic and fetched it; it now reads through a nearest
   sampler at a coordinate from the vertex shader. Both panels' captures of frame 16300, in the
   lightning, are equal byte for byte before and after. This pass covers both panels,
   1.57 million pixels a picture.

With all three the lightning's seconds (271-275) held at least 57.9 guest VBlanks a second in
the four runs, against as few as 54.8 before the third. The render thread still waits 248-361 ms
a second in `eglSwapBuffers` in seconds 272-274, and 348-430 ms in second 113. We took that for the
GPU's limit; measured on 2026-12-18 it is not ([Performance](09-performance.md), "The lightning on
the RG DS Plus"): the GPU's jobs take under half of such a second, and the render thread's own work
was the limit in the seconds with the most draws. The slow seconds left are those: the guest made
57.3-58.8 VBlanks in them and the ring did not run empty.

The in-game menu's "Smoothing" is gone with these changes: the maintainer allowed it, and the
filter costs GPU time exactly where none is left. The same replay with all three changes and
`--smooth 1` counted 792 ms of silence, 668 ms of it in seconds 225-300 (one run, throttled to a
mean of 1690 MHz in that stretch). `okarina-linux --smooth 1` still draws it.

The other recordings with all three changes, one run each (`--profile 1`, the default
`--smooth 0`): the boss fight counted 0 ms of silence after the first 10 seconds (78 and 82 ms
in the table above), Hyrule field 0 ms and the village 0 ms, with 52 of 1965, 7 of 6578 and
13 of 9556 top pictures late.

The maintainer played the fight with the three changes on 2026-12-15 (312 seconds, 44 °C at
the start and 65 °C at the end, never throttled): no crackle, and the game ran smoothly. The
run's log counts 25 ms of silence after the first 10 seconds, in four underruns between seconds
110 and 120, and none in the 190 seconds after. A replay of that run (`--profile 1`, one run)
counted 24 ms, in seconds 187 and 188 of the lightning, where the guest made 57.2 VBlanks and
the render thread waited 351 ms in `eglSwapBuffers`. So the heaviest second can still cost
about 25 ms of sound; nobody heard it.

What we tried on the device and dropped, each with the same replay: Bifrost without IDVS
(`BIFROST_MESA_DEBUG=noidvs`) changed nothing; clearing the scene's buffers after each transfer,
so that the next frame loads nothing, left the lightning's seconds as they were; a CPU clock
held at 1800 MHz reached the thermal trip all the same.

**When the device throttles.** BananaOS lowers the CPU's clock once the SoC reaches 70 °C
([Performance](09-performance.md), "Heat, power and battery"). The fight runs at 66-70 °C, so
some runs throttle and some do not. The second run of the last row throttled for most of the
stretch (mean clock 1635 MHz) and still counted no silence. A run started hot, at a mean of 1509 MHz
and down to 1104 MHz, counted 234 ms in seconds 237-239: 11500-12800 draws a second there take
all of the render thread's core at that clock. That is the CPU's cost per draw, not the GPU's.

### The callback

The data callback reads the ring and resamples from 32728 Hz to the stream's rate. It uses a
callback and not a thread of our own, because the callback runs on a high-priority thread that
the device's mixer drives. That makes it the real-time clock that the pacing needs.

The callback must not lock, allocate, sleep or write files. `read_audio` meets that. It does an acquire load, a copy of 640 bytes per entry, a release store
and one futex wake of the guest process. The wake does not block. The callback writes no log lines. It counts in atomic counters, and the render thread
logs them.

When the route changes, for example when headphones are connected, AAudio calls the error
callback. That callback must not close the stream itself. It starts a thread that closes the
stream and opens a new one. When the app leaves the screen, it pauses the stream, and no callback
reads the ring.

### The resampler

The resampler (`app/jni/resample.h`) uses linear interpolation between the two input frames
around each output frame, per channel, rounded to the nearest 16-bit value. It has no low-pass
filter. Upsampling from 32728 to 48000 Hz makes no alias of its own.

Positions are exact integers. Output frame `j` sits at input position `j × 32728 / 48000`. The resampler keeps it as a whole
part and a remainder in units of 1/48000 of an input frame. Over any run, 48000 output
frames take exactly 32728 input frames. The two clocks never drift apart.

## The sound gap after a wake

After a power off and on, the RG DS lost about 0.4-0.6 s of sound. A spike measured why:

- The presents of the pictures were not the cause. They cost the same before and after.
- The replay of frame records was slow for 0.5 to more than 1.5 s. Each stage cost 1.2-1.3
  times its normal time, and the threads waited in the run queue. The same slowdown came in the
  0.3 s before the power key went down. The CPU frequency did not change.
- So the cause is the system around a power transition, not our restart.

After a menu or Activity pause, the app raises the mark to 32 and signals the guest. The stream
is still paused, so a writer asleep at the previous mark would otherwise wait for a timeout.
The app starts the stream when it sees at least 20 frames or observes that 500 ms have elapsed.
The high-water mark stays at 32 while that reserve plays. Meanwhile the
app replays every frame but leaves out a present when the ring is low and a newer frame is ready.
This ends when the sound has recovered, or after 3 s at most.

| | Silence in the 10 s around the wake (4 runs) | Underruns |
| --- | --- | --- |
| before | 0.40-0.59 s, mean 0.477 s | 52-90 |
| after | 0.05-0.11 s, mean 0.087 s | 5-18 |

The sound now starts 243-314 ms after the wake. The rest of the gap is the system's slow phase
lasting longer than the reserve.

### Short menu pauses on the Plus

On 2026-12-20 two instrumented runs of the same Kokiri recording on the Plus opened the
menu at frames 150, 156, 300 and 450 for 76–88 ms. Both ran through frame 540. The probe
timed the first completed ALSA write containing a nonzero sample after resume. This excludes
the time from submission to sound at the speaker.

| Build | Guest audio timeouts | Dropped frames | Time to first nonzero write, in pause order |
| --- | ---: | ---: | --- |
| c80a668 | 4 | 0 | 917.8, 930.1, 937.4, 929.8 ms |
| With the wake | 0 | 0 | 7.9, 10.6, 0.7, 0.7 ms |

The first two resumes raised the mark from 16 to 32 in both runs. With the wake, the last
two found 32 frames already queued at a mark of 32.

## Tracing the voices

`OKARINA_DSP_TRACE` in the guest's environment (any value) prints which sounds the game starts.
It changes nothing else, so a replay with it plays as one without it.

- `dsptrace <frame> in <input> dirty <flags> active <before>-><after> had <buffer> reset <0|1>
  emb <address> n <samples> fmt <format> q <bitmap>`: an input whose configuration starts,
  stops, queues or switches it, at the audio frame counted from the DSP's start. `emb` is the
  physical address of a new embedded buffer, 0 if there is none. The same sample address is the
  same sound, so a sound can be followed through a run by its address.
- `dspgain <frame> in <input> addr <address> gain <l a> <r a> <l b> <r b> aux <bus 0> <bus 1>`:
  after an input's gains or embedded buffer changed, the mix-0 gains as the mixer will use
  them and the first gain of each aux bus. A sound that starts but is not heard shows here.
- `dspbusy <frame> active <n> playing <n> looping <n> <input>:<address>[L] ...`: once every
  205 audio frames (about a second), the inputs playing and their buffers, `L` for a looping one.

A sound can be tied to a button by its starts in the frames after the button's presses. That is
how the [voice buffer fix](../open-points-history.md#20-voice-buffers) was measured.

## Measuring silence

A measured run on the device counts two things in the app's sound output:

- an **underrun**: a callback that found the ring short while the guest process was running
- **silence**: the output frames of silence that those callbacks wrote

Counting starts with the first frame read and stops when the guest process stops. The perf tool reads the
counts per second and for the whole run.

The gate for a measured scene says: at most 0.15 % silence, and underruns only in transition
seconds. A transition second holds a load pause, or is the second before or after one. A load pause
is a new picture that comes 4 or more VBlanks after the one before it. The silence that counts is the output frames of
silence in seconds that are not transition seconds, over all output frames of the run. The
first limit was 0.1 %. The maintainer raised it to 0.15 % after the threads' placement was changed.

The DSP's own cost is not small on the device. A spike before the mixer estimated it at well under
5 % of one core. A profile of 2026-12-01 put the DSP handler at 2.1 ms of the guest process's CPU time per
VBlank. That was about 12 % of the guest process's samples in that scene (measurement log).

## Sources

- `runtime/hle/ipc_dsp.cpp`: HLE status, DSP memory, areas, voice protocol, mixer, filters, aux buses, sleep, `--audio-out`
- `docs/hle-services.md`: the game's `dsp::DSP` requests in order, sleep and wake requests
- `docs/guest-process.md` §2, §3: `--audio-out`, the audio frame grid, boundary output lines
- `runtime/shared/boundary.h`: audio ring layout, high-water mark, back-pressure and drop rule
- `app/jni/audio.h`, `app/jni/audio.cpp`: AAudio stream, callback rules, counters, reopen
- `app/jni/resample.h`: linear resampler, exact positions
- `tools/perf-attribute.py`: how silence and underruns are counted against the gate
- 3dbrew [DSP Memory Region](https://www.3dbrew.org/wiki/DSP_Memory_Region), 3dbrew [DSP Services](https://www.3dbrew.org/wiki/DSP_Services), 3dbrew [Hardware](https://www.3dbrew.org/wiki/Hardware), Retro Modding Wiki "DSP (File Format)": DSP facts
