# Performance

The port shows 30 pictures in one second on both panels, at 2x internal resolution, with the top
screen on the whole upper panel. This chapter defines what "30 fps locked" means here and shows
where the time goes. It explains how we measure and lists the changes that helped and those
that did not. Native execution removed the cost of translating the game code. What remains is the
renderer's cost per draw on the CPU, and most of this chapter is about that.

## The goal: 30 fps locked

The game draws one picture every two VBlanks, so 30 pictures in one second is its own rate.
The [optional 60 Hz mode](#extra-pictures-during-the-lightning-on-the-plus) can add
intermediate pictures. The acceptance criteria below apply to the default mode.

"30 fps locked" is a measured rule, not an impression. A mean of 29.6-29.9 fps was already there
before the rule existed. What the player saw was single late pictures, which a mean hides.

### What is counted

1. **Where.** We count each new picture on the display where it shows, from the display's
   own presentation times. We do not count at the end of `eglSwapBuffers`. In one run the
   swaps' ends read 70.4 % on time where the display showed 99.3 %.
2. **On time.** A new picture is on time when its distance to the picture before it, in
   display refreshes, equals their distance in guest VBlanks.
3. **Load pause.** A picture that comes 4 or more guest VBlanks after the one before it is a
   load pause: the game itself drew nothing. It is left out and counted apart.
4. **Transition second.** A second that holds a load pause or shows no new picture is a
   transition second. So are the second before it and the second after it.
5. **Locked**, for one run:
   - at least 99 % of the pictures in seconds that are not transition seconds are on time, on
     each panel;
   - no picture is 2 or more refreshes late outside transition seconds;
   - at most 0.15 % of the run is silence, not counting transition seconds, and sound
     underruns occur only in transition seconds.
6. **The gate.** Three scenes, cut from the maintainer's own play with their own save (each a save
   and a recorded input, under 2 minutes including the boot). Each scene runs 3 times in a row, and
   all 9 runs must be locked. The maintainer also looks at it.

### Why transition seconds are left out

The rule first counted every picture. The gate then failed on scenes at 98.1-98.7 % on time.
A re-count of the recorded runs showed that the late pictures sat in groups of 4 to 8 at the
area changes. Outside the transition seconds every run was at 99.65-100 %. Five changes of
the render thread in a row had moved nothing, because they worked on the wrong seconds.

The maintainer had already called the dips at area changes "not priority 1". So the rule now takes
the share outside transition seconds. The whole run's share is still printed. Sound uses the
same window. An earlier, narrower window for sound failed three runs, each on about 2 ms of
silence in the second right after a load pause.

Under the default rule, one picture 2 or more refreshes late outside a transition fails
the run. Plus P1 and P2 use the share alone for pictures, as described below.
In 25 recorded runs of the three scenes this happened once. The
maintainer set that single picture aside for the gate pack.

### The rest of the ship gate

This table and the gate above are the RG DS's. The Plus has its own, in the next section.

| Criterion on the RG DS | Rule |
| --- | --- |
| frame rate | 30 fps locked, as above |
| memory | RSS under 900 MiB |
| heat | no throttle in a 20-minute run: Thermal Status 0 throughout, no CPU or GPU frequency ceiling lowered by the kernel |

### The ship gate on the RG DS Plus

The maintainer set these criteria on 2026-12-14. Two of the RG DS's rules say nothing on the Plus.
RSS leaves out the GPU's buffers, and the one crash from lack of memory came at 544 MB of RSS
with 4 MB available. BananaOS has no Thermal Status, and its first trip point is 70 °C.

All of them hold for the default settings: the top at 800x480, the bottom at 640x480, sharp
(`--smooth 0`), sound on, the brightness and volume as they are set.

| Criterion | Rule |
| --- | --- |
| P1 rate | Replay `kokiri`, `hyrule` and `boss` three times each after one uncounted run per scene. All 9 runs must reach at least 99 % on time on each panel outside transitions and pass the audio checks above. |
| P2 heat | Replay `kokiri, hyrule, boss` twice in a row without a pause, about 26 minutes. Run this sequence on the charger and on battery. In each sequence the second Hyrule and boss runs must each meet P1's 99 % threshold per panel and pass the audio checks. Throttling does not fail the chain. |
| P3 memory | `MemAvailable` never under 256 MB in any acceptance run; in the chain each scene's lowest value in round 2 at most 32 MB under round 1's; no out-of-memory line in `dmesg`. CMA, shmem and RSS are written down without a limit |
| P4 stability | every run ends with `END ok`, and its log has no `pica: STOP`, `Killed` or `MESA: error` and no draw left out |
| P5 first start | a `kokiri` replay with empty shader caches: P4, locked after the wait, and the progress text on the panels while it waits. The wait's length has no limit |
| P6 played run | the maintainer plays freely for about 20 minutes and finds nothing wrong; P3's floor and P4 hold |
| P7 battery | a measurement without a limit: the power, and the hours it gives |

`sh tools/linux/accept.sh` makes the runs, and its `report` judges them (`docs/development.md`,
"The RG DS Plus"). A criterion that asks for a run nobody made is "not measured", never a pass.

**P1 and P2 on the Plus.** On 2026-12-23 the maintainer chose the 99 % threshold per
panel and run. A picture two or more refreshes late counts once against that share.
The report still lists those pictures. `accept.sh rate` and `accept.sh heat` select
this rule with `perf-attribute.py --plus-p1` and `--plus-p2` respectively.
P5 keeps the default rule. Earlier results below use the rule in force on their date.

**The window.** Each replay warms up for 30 s and is measured up to 5 s before its recording
ends: 300 s of `kokiri`, 200 s of `hyrule`, 185 s of `boss`. The 30 s hold the boot, the title
and the save's load. A long window thins out a short bad stretch, so the report also prints the
lowest on-time share of any 60 seconds in a row. That number is not judged.

**What the chain does not show.** Each replay is a process of its own and gives its memory back
at its end. Round 2 against round 1 therefore shows only what outlives a process. A leak inside
one process is caught by the 256 MB floor alone. The restarts also cool the device a little, so
the chain is milder than 26 minutes of play.

ASSUMPTION: 256 MB and 32 MB are set, not derived from a failure. The lowest value seen before
they were set was 488 MB. A run that stays above the floor and still runs out of memory would
prove them wrong.

## The result

Measured on the RG DS (measurement log):

| Date | Setting | Result |
| --- | --- | --- |
| 2026-12-02 | 1x, top letterboxed (the gate) | locked in 8 of 9 runs, on time outside transition seconds 99.67-100 %; the ninth run's one late picture set aside |
| 2026-12-02 | 1x, title, 20 minutes | Thermal Status 0 in all 176 samples; CPU 1992 MHz and GPU 800 MHz at their ceilings throughout; GPU sensor at most 63.9 °C, SoC at most 65.0 °C |
| 2026-12-02 | panel size (`native 1`) | locked in 6 of 9; not the default |
| 2026-12-03 | 2x, top letterboxed, queue margin 11 ms | locked in 9 of 9 (4 of 9 before the margin) |
| 2026-12-04 | 2x, top on the whole panel, 2D layer at 1:1 (today's default) | locked in 9 of 9 |
| 2026-12-08 | 2x default, Ganondorf fight replay | on time outside transition seconds 99.48-99.61 % in 3 runs |

Memory at the gate (2026-12-02): the app process 264-275 MB RSS, the guest process 85-91 MB.
At 2x the app process reached 327-334 MB (2026-12-08). Both are far under 900 MiB.

### The result on the RG DS Plus

Measured on 2026-12-15 with the installed `v0.0.1-171-ga461c07-dirty`: commit a461c07 and changes
not committed when it was built. Kernel 7.2.7-banana, brightness 499 of 1666 on both panels,
speaker level 100 %. The chain on battery ran at 20.9 °C in the room; for the runs on the charger
nobody read it. "On time" is the share outside the transition seconds, the worse panel first to last over
the runs.

| Criterion | Verdict | Numbers |
| --- | --- | --- |
| P1 rate | **fail** | `kokiri` locked in 3 of 3 (99.96-99.98 % on time), `hyrule` in 3 of 3 (99.98-100 %), `boss` in 0 of 3 (99.82-99.94 %, but one picture 2 or more refreshes late on each panel in every run) |
| P2 heat, charger | **fail** | 26.6 minutes; round 2: `hyrule` locked (99.97 %), `boss` not (99.92 %, the same one picture). CPU sensor at most 64.4 °C, GPU sensor 63.3 °C; never throttled, CPU 1992 MHz and GPU 800 MHz throughout |
| P2 heat, battery | **fail** | 26.6 minutes; round 2: `hyrule` locked (99.98 %), `boss` not (99.73 %, the same one picture). CPU sensor 45.6 to at most 63.9 °C, GPU sensor 62.8 °C; never throttled |
| P3 memory | **pass** | lowest available 456 MB over 26 runs (in the played run; 489 MB in the replays); round 2 at most 6 MB under round 1 (`kokiri` on the charger); no out-of-memory line |
| P4 stability | **pass** | 26 of 26 runs clean |
| P5 first start | **pass** | 13 s from the program's start to the first picture, the progress text captured on the panels ("905 of 1064 (9 s)"), then locked (99.96 %) |
| P6 played run | **pass** | 34 minutes on battery, the maintainer found nothing wrong; lowest available 456 MB, `END ok`; CPU sensor at most 65.0 °C, never throttled |
| P7 battery | measured | 3.55 W on average, 5.0 hours from 4247 mAh at that mean current; the charge fell from 100 to 91 % in 26.6 minutes, which gives 4.9 hours |

No replay had silence or an underrun outside the transition seconds. The lowest on-time share of any
60 seconds was 98.90 %, in `boss` of round 1 of the chain; in the nine counted runs of P1 it was
99.68 %. Written down without a limit: CMA free 72-254 MB, shmem up to 152 MB, the app's RSS up
to 133 MB, the guest's up to 94 MB. The played run had 547 ms of silence in all, 241 ms of it
between seconds 480 and 490; it has no on-time share, because a played run is not profiled.

**The round of 2026-12-16.** Rate and the chain on the charger again, with
`v0.0.1-199-gcc29621-dirty`, the same brightness, speaker level and kernel; nobody read the room's
temperature. The table above stays the last whole round.

| Criterion | Verdict | Numbers |
| --- | --- | --- |
| P1 rate | **fail** | `kokiri` locked in 3 of 3 (99.96-100 % on time), `hyrule` in 2 of 3 (99.95-100 %), `boss` in 2 of 3 (99.12-99.92 %) |
| P2 heat, charger | **pass** | 26.6 minutes, all six replays locked; round 2: `hyrule` 100 %, `boss` 99.86 %. CPU sensor at most 63.3 °C, GPU sensor 62.2 °C; never throttled |

The third `hyrule` lost frame 2968 to a log write that blocked the render thread ([SD card measurements](../open-points-history.md#16-sd-card-stalls)).
The first `boss` lost frame 5109 on the top panel, below. The second `boss` is locked and has the
lowest on-time share, 97.42 % in its worst 60 seconds: many single pictures 1 refresh late, most of
them published in time. Their cadence stood at the queue margin; the next round has the change.

**P1 again, the evening of 2026-12-16**, with `v0.0.1-204-gc5d4337-dirty` (package `8804dba7c0a2`,
on the charger): **pass**. All 9 counted runs are locked and the 3 uncounted ones too, none with a
picture 2 or more refreshes late outside the transition seconds.

| Scene | On time, the worse panel | Worst 60 seconds |
| --- | --- | --- |
| `kokiri` | 99.96-99.99 % | 99.82 % |
| `hyrule` | 100 % | 100 % |
| `boss` | 99.86-99.90 % | 99.65 % |

Two changes since the round before:
- The fragment programs that earlier runs drew are loaded while the app waits
  ([Graphics](06-graphics.md), `hold_open`). Frame 5108 is published about 31 ms after the receive
  instead of 37, and 5109 came at most 1 refresh late in all four `boss` runs.
- A picture that is shown one refresh after its own moves the cadence by that refresh
  (`app/jni/ontime.h`, `Slip`). With the programs held and no such move, 11 to 34 pictures of a
  `boss` run were flipped a refresh late (six runs, one of them not locked). With it 2 to 6 were
  (the four runs of this round). It moves for one refresh only and at most once in 2 s: a first
  version without these limits made single longer hitches worse in the host test
  `measure-ontime`, 77.9 % on time against 88.5 %.

The uncounted `kokiri` ended with `END FAIL` although it played to its end and is locked: a page
flip was refused at the start ([first page flip](../open-points-history.md#18-first-page-flip), fixed the day after). So P4 does not hold for this
round.

**P2 on battery**, the same build, 23:00 the same day: **pass**. All six replays are locked in
26.6 minutes; round 2: `hyrule` 100 %, `boss` 99.90 % on time (the worse panel). CPU sensor 45.0 to
at most 64.4 °C, GPU sensor 63.9 °C; never throttled, CPU 1992 MHz and GPU 800 MHz throughout.
Nobody read the room's temperature. Both panels stood at full brightness, 1666 of 1666, against
499 in every chain before. So its power is no comparison with P7 above: 4.89 W on average, 3.5
hours from 4247 mAh, the charge from 100 to 87 %. The chain on the charger was not repeated with
this build; its pass is the one of `v0.0.1-199-gcc29621-dirty`.

**The round of 2026-12-17**, with the build of `main`, `v0.0.1-214-gb929d42` (package
`7c7a098e0b81`), everything on battery, brightness 499 of 1666, speaker level 100 %, the same
kernel; nobody read the room's temperature. No criterion fails. Two verdicts rest on older runs: P2 on the
charger (`v0.0.1-199-gcc29621-dirty`) and P6 (the played run of 2026-12-15).

| Criterion | Verdict | Numbers |
| --- | --- | --- |
| P1 rate | **pass** | 9 of 9 locked: `kokiri` 99.98-99.99 % on time, `hyrule` 99.95-100 %, `boss` 99.90 %; worst 60 seconds 99.68 %. Frame 5109 at most 1 refresh late |
| P2 heat, battery | **pass** | 26.6 minutes; round 2: `hyrule` locked (99.98 %), `boss` locked (99.80 %). CPU sensor 53.8 to at most 60.6 °C, GPU sensor 60.0 °C; never throttled |
| P3 memory | **pass** | lowest available 470 MB in this round's 19 runs, in the first start; round 2 at most 5 MB under round 1 (`kokiri`) |
| P4 stability | **pass** | 19 of 19 runs of this round clean, no page flip was busy |
| P5 first start | **pass** | 12 s from the program's start to the first picture, the progress text captured on the panels ("865 of 1080 (8 s)"), then locked (99.99 %) |
| P7 battery | measured | 3.41 W on average, 4.6 hours from 4247 mAh at that mean current; the charge fell from 50 to 40 % in 27 minutes, which gives 4.4 hours |

One of the 19 runs is not locked: `kokiri` of round 2 of the chain, which P2 does not judge. A log
write held the render thread for 141 ms, and frame 19680 came 5 refreshes late on the top panel
and 6 on the bottom one ([SD card measurements](../open-points-history.md#16-sd-card-stalls)).

**P1 on 2026-12-19, the card no longer waited for** ("The card on the RG DS Plus" below), with
`v0.0.2-31-g1e294fd-dirty` (package `a472eb5eb0f9`), on battery, both panels at full brightness
(1666), speaker level 100 %, the same kernel; nobody read the room's temperature: **pass**. All 9
counted runs are locked and the 3 uncounted ones too, none with a picture 2 or more refreshes late
outside the transition seconds and none with silence.

| Scene | On time, the worse panel | Worst 60 seconds |
| --- | --- | --- |
| `kokiri` | 99.94-99.99 % | 99.82 % |
| `hyrule` | 99.95-100 % | 99.83 % |
| `boss` | 99.92 % | 99.74 % |

No second of the 12 runs has more than 1.1 ms in the log's writes. Frame 5109 of `boss` came 1
refresh late in all four runs. The lowest available memory was 481 MB; the boundary now counts as
memory (24 MB) and not as a file. The other criteria were not measured again with this build.

**What fails `boss`.** It is one picture, guest frame 5109, about 85 s into the recording. The
frame before it, 5108, brings 41 new textures. The game draws on meanwhile, so the rule sees no load
pause. The texture work of that frame, step by step (2026-12-16, one replay each, the `TEXFRAME`
line of a measured run):

| Build | Textures of frame 5108 | Decode | GL | 5109, top |
| --- | --- | --- | --- | --- |
| before | 53.0 ms | 14.1 ms | 38.4 ms | 2 refreshes late (3 or 4 in P1 of 2026-12-15) |
| textures stored outside AFBC | 33.5 ms | 13.9 ms | 19.3 ms | 2 |
| and the decode with NEON, into one kept buffer | 25.7 ms | 6.7 ms | 18.9 ms | 1 |
| and spare textures made ahead | 17.1 ms | 6.7 ms | 10.3 ms | 1 |

The last two were locked (`perf: END boss`), but the margin is thin. In the acceptance of the same
day the last build was locked in 5 of 6 `boss` replays, the uncounted one included. In the sixth 5109
came 2 refreshes late on the top panel, with the same texture time (17.6 ms) and the same publish
time (38.5 ms after the receive, 36.7 to 38.8 in the other runs where it was late). So the display's
phase decides, and the frame has to become shorter still. [Graphics](06-graphics.md) has the how, under "Textures:
decoded on the CPU". The replay of the fight against Ganondorf, new, old (`--lever 184`), old, new:
locked, not, not, locked; the top on time 99.99, 99.77, 99.44 and 99.99 %. Panel pictures of the two
paths are equal byte for byte at frames 5114, 5150 and 8100 of `boss` and 6000 of `kokiri`. At 5150
the old path alone gives two pictures from run to run, because `--shot` takes the next picture
shown; one of them is the new path's. At 5112 the two captures differ and no repeat was made.

The window of the earlier boss measurements (150 s warm-up, 65 s measured) began after it.

## Where the time goes

```
guest process                         app process
-------------                         -----------
game code + HLE + DSP                 render thread (core 3, alone)
+ write tracking                        parse the frame record
  about 7.5 ms a VBlank                 GL calls for each draw  <- the limit
        |                               present to both panels
        |   frame record (boundary)       about 16-19 ms a picture
        +-------------------------->
                                      GPU: under half busy at 2x
```

A picture lasts 33.3 ms. The measure tool reports each side's steady cost as `perf: LOAD`:

| Side | Cost | Date |
| --- | --- | --- |
| guest process | 7.5-8.4 ms a VBlank | 2026-12-02, gate runs |
| app process, render thread | 16.2-18.8 ms a picture | 2026-12-02, gate runs |
| GPU busy at 2x | 37.8 % mean, no sample above 59 % | 2026-12-03, 9 runs |
| GPU busy at 1x / panel size | 21.8-22.3 % / 39.9-40.1 % | 2026-12-02 |

The render thread is the dominant cost, and it is CPU time, not GPU time. Most of it goes into
the GL calls for each draw. The GPU is never the limit in the measured scenes.

### The guest process

A profile by function of the guest process (2026-12-01, scene 2, before the write-tracking
change below) split its 17-18 ms of CPU a VBlank over 8 threads:

| Part | Share |
| --- | --- |
| the hand-over of the guest lock between threads (futex wait and wake) | 31.5-31.7 % |
| the write faults of the write tracking, with their kernel entry and signal delivery | 23-25 %, about 63 faults a VBlank |
| the game code itself | 22.5-23.4 % |
| the DSP | 12.0-12.6 % |
| the frame record's compare, copy and slot | 8.0-8.2 % |

The write tracking builds the frame records. It write-protects the linear heap with
`mprotect`. A write by the game faults, and the handler unguards the page and marks it dirty. At
the next GX command, the guest process compares the dirty pages with its shadow. See
[Graphics](06-graphics.md) for the record format.

### The render thread

The worst place we know is the Ganondorf fight. A profile of its hit seconds (2026-12-06)
showed the render thread at 41.74 ms of CPU a picture, with 137 draws a picture:

| Where | Share |
| --- | --- |
| the GL driver | 49.5 %, about 151 µs a draw |
| our code | 28.8 % |
| the C library | 13.0 % |
| the kernel | 4.3 % |

`glDrawRangeElements` alone took 36.5 %, about 111 µs a draw. The cause was the driver's cost
per draw times the number of draws, which doubles in a hit: about 200 to 460 draws a picture.
About 60 % of those draws repeat the draw before them in everything but three vertex uniforms.

## How we measure

### Short replays from a savestate

The [Plus Vulkan player](12-vulkan.md#run-a-controlled-comparison) restores the
colour attachments from a [version 2 renderer state](../savestate.md#vulkan-panels-on-the-rg-ds-plus).
Its [trace example](12-vulkan.md#read-a-free-play-trace) measures displayed FPS and
separates preparation from pipeline creation during play. Exclude the run that creates
the state from timing comparisons. Saving reads the panels back and writes them to the card.

For a reproducible drop in picture rate, uneven motion or loss of sound, **save once
and replay the critical section** on the device. Each trial then needs just the warm-up,
the event and the recovery. If events are far apart, save before each one. Use the
[Plus commands](../savestate.md#replaying-recorded-input-from-a-savestate-on-the-plus)
to make and reuse the state.

1. **Find the event in the original run.** Match an input or visible cue to guest
   frame numbers and confirm it with the workload or the symptom in the log. Choose
   the start and end frames before comparing builds. Include the lead-in and check
   the seconds afterwards separately. A short burst can disappear in a whole-run mean.
2. **Make one reference state.** Replay the original input from its starting save
   to a point early enough for the sound queue, shaders and display cadence to settle
   before the first window. Allow roughly 60 guest VBlanks per second of warm-up and
   leave a margin. Record the frame actually saved. Keep the complete input, both
   halves of the state and its save files together, outside git.
3. **Check the baseline first.** Restore it with the unchanged build. Confirm the
   loaded frame, the same action and the same symptom. Check that the measurement
   covers the entire window. If the event moved or the problem disappeared, move the
   state earlier, extend the run or replay from boot. Recreate an incompatible state.
4. **Compare one change at a time.** Give each trial a fresh copy of the state's save
   files. Keep the device, input, picture mode, sound, caches, profiling and warm-up
   comparable. Screen one event first, then repeat promising changes over all the
   relevant events in A, B, B, A order. Record temperature, clock limits and throttling.
   If only one build throttles, show that result separately from comparable pairs.
5. **Confirm in context.** Use a longer replay for the candidate and the existing
   [acceptance runs](#the-ship-gate-on-the-rg-ds-plus) for release decisions. Start from
   boot for cold caches, heat, memory growth or a fault that depends on earlier play.
   For a fault on loading a state, measure the load itself, including its first frames.

**Example on the Plus, 2026-12-21.** In recording `20261221-024458` the guest resumed
at frame 9001. With sound on and the 60 Hz option, the first Y press of interest was at
9956, about 16 s later. We used 4 s of warm-up followed by 16 s of measurement for
the first attack. This let us try each change in about 20 s of play instead of replaying
the first 166 s to reach that press. The same state with 126 s of measurement covered
all four attacks. These durations are specific to this recording.

| What to compare | Guest frames, start included and end excluded |
| --- | --- |
| Each attack, from 60 VBlanks before Y to 120 after | [9896, 10076), [11570, 11750), [14509, 14689), [16065, 16245) |
| Recovery around the end of the fourth attack | [16214, 16394) |

The recovery overlaps the fourth window. Report it separately. In one earlier replay,
32 of 35 long intervals fell beyond that attack's end. The
[command list experiment](#reusing-command-lists-during-the-lightning-on-the-plus)
shows the per-attack results alongside the mean over the entire measurement.

#### What to record for each comparison

- **Picture rate.** Use actual display times. The stock `WINDOW` lines locate busy seconds
  by guest frame range. `MEASURE pictures on the display` covers the whole measurement.
  For exact cuts the test build buffered the top panel's guest frame, display timestamp
  in ns and refresh distance in `DisplayClock` (`app/jni/app.cpp`) and wrote them at exit
  as `PANEL frame timestamp_ns refreshes`. The regular player omits these lines.
  Require a complete trace including the preceding flip. Count each interval by its
  ending frame. Divide the new pictures in the cut by the seconds from the preceding
  flip to the last included flip. Count the fewest new pictures in any 60 consecutive
  refreshes and the intervals of at least three refreshes (50 ms at 60 Hz). A long
  interval can be on time for its guest frame. Report per-event rates and their
  arithmetic mean. With only summary logs, give the available window and precision.
- **Sound.** Check `MEASURE audio` for underruns, silent output frames and ALSA xruns.
  Divide silent frames by the logged output rate to get seconds. Use `WINDOW` to locate
  losses and check `END` for timeouts and dropped audio. Report any silence during
  startup separately. A cumulative exit count alone cannot locate a dropout.
- **Picture equality.** Keep timing runs free of readbacks. Compare both
  panels separately with identical guest frames and the same intermediate poses.
  Name the range checked. A matching command list alone cannot establish pixel equality.
- **Evidence.** Keep the recording ID, state frame, build IDs, options, window bounds,
  order, conditions and app, guest and memory logs per trial under `build/plus-runs/`
  on the development host. Check `END ok`, failures, omitted draws and missing samples before
  quoting a result. Report both variants, their spread and any limits on the comparison.

### The tools

| Tool | What it does |
| --- | --- |
| `MEASURE` lines | the app process and the guest process print their own times per window: pictures on the display, stages, waits, sound |
| `tools/device-measure.sh <scene> <n>` | installs the inputs and a fresh copy of the save, runs the app `n` times, collects the logs |
| `tools/perf-attribute.py` | judges a run: prints `perf: LOAD` (each side's steady cost), then `perf: SLOW` (the worst second) or `perf: END` (the gate holds) |
| `tools/device-profile.sh` | a profile by function with simpleperf, with call graphs |
| R3 in the app | an fps counter of new pictures in one second; no statistics overlay |

### The rules

1. **Device preparation.** Take a thermal baseline. Wake and unlock the screen. On the Plus,
   start through BananaOS and leave its menu and other processes alone.
2. **Discard the first run after an install.** The driver's shader cache and the program
   cache are cold on it. That run is never counted.
3. **One row per measurement.** Every claim about speed has a row in the measurement log, with the
   date, the commit, the setting and the ranges over the runs.
4. **Base load before tails.** While a side is busy for more than half a picture's 33.3 ms,
   `perf: LOAD` is the work, not `perf: SLOW`. A side's ordinary second can look like a "slow
   second" when its base load is high.
5. **A profile before a change.** No change to a side is cut before that side has a profile by
   function.
6. **Screen A/B in one session.** A new change ships behind a runtime switch, a lever. We screen
   it against the default in one device session, interleaved (A1 B1 B2 A2), on one scene. Only
   the candidate for the merge gets the full confirmation: 3 scenes × 3 runs. A change measured
   on a replay is confirmed on 3 runs of that replay.
7. **Split failures before a change.** Before working on a gate number, sort its failures by
   where they sit: which second, which class, ours or the system's.
8. **The 20-minute run once.** Run the heat test at the ship gate. Check for throttling
   during short trials too.

### Picture equality

A speed change must not change the picture. We check this on the host with a frame recording:

- **Identical:** the replay gives the same digests as the main branch. Such a change is plain.
- **Equivalent:** some digests differ, and every differing frame is under a threshold. The
  maintainer looks at the differing frames side by side before the first merge of that kind of
  change.

The rule exists because "identical pictures" had ruled out changes whose difference nobody can
see. One exception is accepted by name: several held draws may reorder opaque draws that meet at
equal depth. On the Ganondorf recording that changes 76 pixels in 74 frames, 1 or 2 a frame.

## Changes that helped

| Change | Effect | Date |
| --- | --- | --- |
| VBlank pairs on a fixed grid of the virtual clock | the guest process had run 59.44-59.75 VBlanks in one second while the sound clock ran at its nominal rate; every skipped VBlank was a late picture | 2026-11-30 |
| thread places: render thread alone on core 3, guest threads on cores 0-2, both at nice -16 | the cheapest decisive device run of the phase | 2026-11-30 |
| write tracking unguards up to 8 pages ahead of a fault and bridges its re-guard over small gaps | faults 64.6 → 19.4 a VBlank, guest `LOAD` about 1.2 ms lower | 2026-12-01 |
| an ETC1 texture block decoded once, 4.3 times faster | the biggest texture burst 101 → 57 ms | 2026-12-01 |
| present queue margin of 11 ms at 2x | 2x locked in 9 of 9, from 4 of 9 | 2026-12-03 |
| draws that differ only in vertex uniforms drawn as instances of one `glDrawElementsInstanced`, uniforms from a buffer ring | Ganondorf fight on time about 80 → 81-85 % | 2026-12-06 |
| one linked program per vertex and fragment shader pair, not a program pipeline object | a draw call 40-41 → 21-23 µs on a bench | 2026-12-07 |
| a render pass's GL calls recorded and issued back to back | the driver's cache misses from our own work between draws disappear | 2026-12-08 |
| several held draws, so interleaved kinds of draw join into instanced calls | Ganondorf fight 99.48-99.61 %; GL draw calls a run 2.75 M → 1.85 M | 2026-12-08 |
| RG DS Plus: held page flips submitted by a flip thread of their own (`--flip 2`), so the render thread replays the next frames instead of sleeping until a flip's time | boss replay: 10 s windows under 99 % of real time 7 → 0, sound underruns after the first 10 s 1229 → 0; seconds 150-215: 25.9 → 29.8 pictures a second, top on time 76.2 → 86.3 %; Hyrule Field on time 86.8 → 99.6 % (top) | 2026-12-13 |
| RG DS Plus: a present no longer waits for the flip in flight; one flip in flight and one held behind it (`app/linux/kms.cpp`) | replay of the fight against Ganondorf, seconds 225-300: the render thread's wait for flip events 311, 314 → 54-115 ms a second | 2026-12-14 |
| RG DS Plus: the DisplayTransfer's copy and the sharp present read one texel per pixel and nothing else (`runtime/pica/replay/targets.cpp`, `app/jni/blit.h`) | the same replay, with the row above: silence after 10 s 580, 781 → 0 ms in four runs; seconds under 59 guest VBlanks 15, 16 → 0-2 of 75 ([Audio](07-audio.md) has the steps) | 2026-12-14 |
| RG DS Plus: the game's textures stored outside AFBC through a view, ETC1 decoded with NEON, spare textures made in idle time (`runtime/pica/replay/textures.h`) | the 41 new textures of the boss replay's frame 5108: 53 → 17 ms; that replay locked in 6 of 7, before in 0 of 3 | 2026-12-16 |
| RG DS Plus: several held draws with separable programs too, as on the RG DS (`runtime/pica/replay/pipeline.h`, `kLeverSingle`) | replay of the fight against Ganondorf: GL draw calls a run 1.17 M → 0.71 M; the render thread in the eight heaviest seconds busy 845-856 → 728-742 ms a second ("The lightning on the RG DS Plus") | 2026-12-18 |
| the command lists' long runs taken whole, and a write to memory compared only with the textures of its pages (`runtime/pica/pica.cpp` `Gpu::block`, `runtime/pica/replay/textures.h`) | replay of the fight against Ganondorf on the RG DS Plus: the render thread in the eight heaviest seconds busy 726-739 → 600-603 ms a second ("The command lists in blocks") | 2026-12-18 |
| the first picture after a load pause goes on in the cadence instead of at the first refresh it can reach (`app/jni/app.cpp` `pause_refresh`) | replay of the fight against Ganondorf on the RG DS Plus: top pictures late 8, 7, 7 → 2, 3, 2, and 5 in a later run ("The cadence over a load pause") | 2026-12-19 |
| a TextureCopy of a whole held colour buffer done in GL, and a reader writes back only the buffer it reads (`runtime/pica/replay/targets.h`) | the game's ending on the RG DS Plus: read-back 645 → 0 ms a second, 68 % of real time → locked at 30 pictures, 55 % → locked at 60 ([The ending in sepia](#the-ending-in-sepia)) | 2026-12-19 |
| a draw whose indices and vertices the stream buffers still hold copies nothing (`runtime/pica/replay/kept.h`) | three replays on the RG DS Plus: the render thread busy 328-419 → 282-354 ms a second, in the eight busiest seconds 495-559 → 421-468; on the RG DS 5 to 7 % less ("Vertex data kept") | 2026-12-19 |

The base load of the guest process fell from 11-12 ms to 7.7-8.2 ms a VBlank during the work on
the gate.

### The Ganondorf fight, step by step

The fight was the hardest place. Each step had a spike that named the cause before the change:

1. Instancing removed the repeated draws, but each remaining draw still cost about 41 µs in the
   driver, whatever changed. We called this the floor.
2. A call graph inside the driver split one draw's 52 µs. Building the GPU job took 17 µs, and
   tracking the draw in the frame's lists 14 µs. Validating the program pipeline object took
   9 µs, 4 of them to format a log message on every draw. Indices and attributes took 4 µs. The
   kernel took nothing per draw.
3. A bench that reproduced the floor showed that linked programs take a call from 40-41 to
   21-23 µs.
4. With linked programs a call still cost 43 µs in the app. The driver ran at 0.13
   instructions a cycle with 25 L2 refills per 1000 instructions. Our own code between draws
   ran at 0.61. Our work evicted the driver's data from the caches. Issuing a pass's calls back
   to back restored the driver's clean profile on the bench.
5. Several held draws joined more draws into instanced calls.

A change of a fragment shader's uniform values also cost the driver 100-150 µs a draw on a
bench. A frame-wide uniform buffer was tried first, but it did not touch the floor of step 1.

### The lightning on the RG DS Plus

Until 2026-12-18 we took the fight's lightning for the GPU's limit on the Plus, because the render
thread waits long in `eglSwapBuffers` there. Measured, it was the render thread's CPU. One replay of
the played fight (`build/plus-runs/20261215-002016-gfx-2x-played`, 18674 frames, default settings,
`--profile 1`), Panfrost's job times read once a second:

| Second of the replay | Draws | Render thread busy | GPU fragment / vertex jobs | Wait in the swap |
| --- | --- | --- | --- | --- |
| 253, the lightning | 14082 | 901 ms | 35-38 % / 19-21 % | 19 ms |
| 265-270, a close-up of Ganondorf | 3900-4105 | 440-478 ms | 39-40 % / 7-8 % | 154-188 ms |

The job times count a job's wait as well, so they are upper bounds. No second of the five runs
read this way had the fragment jobs above 45 %. The long swaps are in the seconds with the fewest
draws: there the render thread is early and waits for a buffer the display still holds. The replays
of 2026-12-14, before the three changes of [Audio](07-audio.md), read 48-52 % at most at 2x in the
same way.

The cause: the Plus draws with separable programs (`--lever 56`), and step 5 above, several held
draws, was written for linked programs only. So the lightning's draws that come in turn, A B C A B
C, each made a GL call of their own. With separable programs a held draw's instanced call needs
less than with linked ones: the variant's pipeline has the held draw's own fragment program, whose
values are the held draw's at that place in the list, so only the variant's vertex program is sent
to (`Pipeline::draw_hole`).

The same build, `--lever 120` (one held draw, the path before) against `--lever 56`, the same
replay, three runs each, Panfrost's profiling on (2026-12-18; the first run after the install is
the first of the new path's):

| | one held draw | several |
| --- | --- | --- |
| GL draw calls a run | 1 169 207 | 707 960 |
| draws joined as instances | 181 747 in 19 721 calls | 642 994 in 37 292 calls |
| render thread busy, mean of the eight seconds with the most draws | 845, 853, 856 ms | 728, 735, 742 ms |
| and its wait for frames there | 94, 99, 130 ms | 212, 261, 262 ms |
| its busiest second | 880, 901, 924 ms | 764, 769, 787 ms |
| its least wait in any second | 0, 44, 71 ms | 0, 131, 136 ms |
| draw stage, mean a frame | 5.61-5.73 ms | 4.34-4.43 ms |
| GPU vertex jobs, mean (two runs each) | 15.2, 15.3 % | 12.8, 12.8 % |
| top pictures late (by 2 or more refreshes) | 13 (1), 7 (0), 6 (0) | 8 (0), 7 (0), 7 (0) |
| silence | none | none |

The late pictures left are single ones, a refresh late, in the first two minutes and none in the
lightning. Four more runs of the new path without the profiling (the chain of "Heat, power and
battery") had 8, 7, 7 and 8, none by 2 or more.

The pictures: on the host the recording's 18001 frames give 268 digests that differ between the two
paths with separable programs, and 260 with linked programs, which the RG DS draws with. Fourteen
of them compared at 2x: one differs in no pixel of the top screen, thirteen in one pixel of
384 000. It is the accepted case of [Graphics](06-graphics.md), "Picture equality": two meshes at
equal depth. `tests/pica` runs the slots' cases with separable programs as well. On the Plus both
panels' pictures at guest frame 16931, in the lightning, are equal byte for byte between the two
paths (`--shot 16931`, one replay each).

The other scenes with the new path, the acceptance's windows (2026-12-18): `hyrule` and `boss` once
each, both locked (99.90 and 99.71 % of the top pictures on time in the window). `kokiri`
three times: the second locked; the first, the first run to read the village's files from the card
again after 250 MB of our measuring files had been copied there, had guest stalls of 36 to 477 ms
at five frames no earlier run stalled at; the third had frame 19678 five refreshes late, published
late by the guest ([SD card measurements](../open-points-history.md#16-sd-card-stalls)). In neither was the render thread busy in
the slow second: it waited 511 and 572 ms of it for frames.

### The command lists in blocks

With the repeats joined, the render thread's stages in the eight heaviest seconds of the same replay
were, over five runs of 2026-12-18 (`--profile 1 --lever 56`): GL calls 245-261 ms a second, parse
238-245, arrays 72-76, config 53-56, the transfers 50-54; the present's parts took 37-40 ms of CPU. Only
2.1 % of the draw calls could have been merged with the one before, and none had the same arrays.

A profile by function (simpleperf, four windows of 6 s around those seconds, 15372 samples of the
render thread) split the parse:

| Part of the parse | Share of it |
| --- | --- |
| the command lists, one parameter at a time (`Gpu::write`, `Gpu::submit`, the registers' handlers) | 62 % |
| two linear searches of the texture cache for every write to memory (`Cache::made_from`, `Cache::written`) | 19 % |
| the C library, most likely the copy of the written memory | 8 % |
| `draw_config`, `framebuffer` | 4 % |

A picture of the lightning writes about 61000 parameters (the host recording's frames 16800-16999):
30 % are the vertex shader's float uniforms, 16 % the fog table, 7 % fixed attributes, and most of the
rest are runs of registers that are only stored. `Gpu::block` takes these runs whole. Anything that a
handler would stop at, and any other form, still goes through `Gpu::write`. The texture cache counts its
textures by pages of 4 KiB, and a write to a page without one is not searched for: there are some 480
writes to memory a picture, most of them under 128 bytes.

One build, `--lever 2104` (bit 11 set, the path before) against `--lever 56`, three runs each in turn
(old, new, new, old, old, new), the first run after the install left out, Panfrost's profiling off:

| | before | blocks |
| --- | --- | --- |
| render thread busy, mean of the eight seconds with the most draws | 726, 737, 739 ms | 600, 601, 603 ms |
| parse there | 249-256 ms | 133-138 ms |
| its wait for frames there | 170, 249, 266 ms | 373, 377, 383 ms |
| its busiest second | 763, 780, 800 ms | 624, 636, 643 ms |
| render thread busy, mean of every second | 437-446 ms | 387-388 ms |
| GL draw calls a run | 707 960 (one run 707 875) | 707 960 |
| top pictures late (by 2 or more refreshes) | 9 (0), 10 (1), 6 (1) | 8 (0), 6 (1), 9 (0) |
| silence, output frames of 12.96 million | 0, 314, 0 | 0, 0, 0 |

The late pictures did not change: they were not the render thread's. The pictures are the same:
`tools/replay-same.sh` against main gives SAME for the recording's 18001 frames, with linked and with
separable programs. `tests/pica/t_blocks.cpp` compares the two paths' processors byte for byte.

Dividing the render thread was considered from the same numbers and not done: the three cores left
are the guest's.

### The cadence over a load pause

The late pictures of the Ganondorf fight fall on the same guest frames in every replay, and several of
those frames bring a burst of new textures. The burst is only half of the cause. At a change of scene the
game leaves gaps of 6 and 5 guest VBlanks between its pictures, and about ten frames after the second
gap comes the first heavy picture: 2898 and 2908, 4003 and 4013, 6495 and 6506, in `boss` 3020 and
3030, 3403 and 3413, 4458 and 4468, 5567 and 5577.

After such a gap the app took the first refresh the picture could reach, as it does for a late one.
The first pictures of a scene are light and ready early, so the cadence then stood at the queue
margin of 11 ms, and the first heavy picture missed its refresh. That late picture moved the cadence back,
which is why only one was late each time.

Now the first picture after a gap of 4 or more guest VBlanks (`ontime.h` `kPauseVBlanks`) is
queued where the cadence would have put it, counted in guest VBlanks, but at most one refresh past
the first it can reach. So a cadence that fell behind still catches up at a pause.

One build on the Plus with a switch for the old way, the fight three runs each in turn (270 s from
second 30), the other scenes one each, 2026-12-19, the first run after the install left out:

| | first refresh | cadence kept |
| --- | --- | --- |
| the fight: late top pictures | 8, 7, 7 | 2, 3, 2 |
| late bottom pictures | 8, 8, 7 | 2, 3, 2 |
| `boss`, top and bottom (by 2 or more refreshes) | 11 (2), 10 (2) | 6 (1), 6 (1) |
| `hyrule` | 2, 2 | 1, 1 |
| `kokiri` | 8 (0), 9 (1) | 6 (0), 6 (0) |
| from the guest's publish to the refresh, top, mean of each 1000 pictures of the fight | 39.7-63.1 ms | 42.1-61.5 ms |
| lowest MemAvailable in the fight | 475, 470, 475 MB | 470, 469, 472 MB |
| RSS of the app, highest | 84, 85, 86 MB | 86, 88, 87 MB |
| silence in the measured time | none | none; `boss`: 4495 output frames |

The silence of `boss` came with frame 3286, which the guest published 116 ms after it was due, at no
pause and without a `STALL` line. Runs before the change have such frames too
([SD card measurements](../open-points-history.md#16-sd-card-stalls)). The build without the switch then ran `boss` three times and the
fight once: none had such a frame or silence. Late top pictures: 4 (1), 5 (0) and 7 (0) in `boss`,
5 (0) in the fight.

What is left: 3030 and 3413 of `boss` were late in all three of those runs, so there the kept cadence is
not enough. In the fight 2908, 4013 and 6506 were late in none of the four runs with the change; 4233,
a light frame, was late in all four on at least one panel.

A picture is not shown later on the whole: the old cadence moved to the same place, one late picture
on. The pictures themselves do not change, only the refresh they are queued for.

ASSUMPTION: the RG DS and the RG DDS gain the same way, since the code is shared (pictures two
refreshes apart only). Neither was measured; a replay there with more late pictures than before would
prove it wrong.

### The card on the RG DS Plus

Single pictures came 5 or 6 refreshes late in `kokiri` at frames 19678 to 19680, in 2 of the
41 replays that got there up to 2026-12-19. The game saves there, at frame 19675. The save itself is
a helper thread's work, but its `fsync` keeps the card busy: for 199 and 205 ms in those two runs,
50 to 100 ms in most others. In three runs it took 214 to 272 ms and no picture was late, so a thread
of the game also has to write to the card just then.

Measured on 2026-12-19 with `kokiri` and 16 MB written and synced to the card every 5 s. A probe
read the kernel stack of every thread that waited for the disk. The build before is
`v0.0.2-18-gf35aee3-dirty`:

| Who waited | For what | Longest |
| --- | --- | --- |
| the guest, writing a frame | a page of `boundary.bin` the kernel had written back (`exfat_page_mkwrite`) | 414 ms |
| the app's audio thread | the same file | 338 ms |
| the guest, writing a line | `guest.log`, every 100 frames in a measured run | 675 ms |
| the render thread | a shader binary loaded for a draw (a run through the title, with the other changes below in) | 1767 ms |

`boundary.bin` was 24 MB on the card, and the game changed it all the time. So the port kept the card
busy by itself: 238 MB written in the 331 s of a replay without other load.

What changed is in [The boundary](08-boundary-and-app.md#nothing-waits-for-the-card). The same replay
before and after:

| Build | Card load | Game files in memory | Worst picture | Silence in the window | Written by the port |
| --- | --- | --- | --- | --- | --- |
| before | yes | yes | 39 refreshes late | 0.53 % | |
| before | yes | no | 22 | 0.45 % | |
| after | yes | yes (2 runs) | 1 | 0 | |
| after | yes | no | 1 | 0 | |
| before | no | yes | 1 | 0 | 238 MB |
| after | no | yes (2 runs) | 1 | 0 | 0.8 MB |

In one of the loaded runs after the change the save at frame 19675 took 231 ms, longer than in the
two runs that were late there, and no picture near it was late.

The "after" runs are from before the shader cache was read ahead. That was checked with the title
sequence for 100 s under the same load, with nothing of it in memory: 1080 files, 7.8 MB, read in
1.4 s, and no draw waited for the card.

Not removed: a place whose game files are not in memory yet is read from the card, and the game waits
for that read. The loaded run with nothing in memory read 48 MB and was locked.

### A savestate on the RG DS Plus

A savestate held the game for seconds, with the sound gone. The cause is the card: 55 MB written to
its page cache took 0.13 to 0.15 s, the sync after it 4.22, 6.04, 4.24 and 4.41 s, and the same
write to memory 0.13 s (2026-12-19, without the game). So the card takes 9 to 13 MB/s. The picture
of the menu's slot is not the cause.

The state is now copied into memory while the game stands, and a thread of the guest writes it while
the game goes on ([Savestates](../savestate.md), "Behind the game"). Measured from outside, by
reading the boundary's frame counter every millisecond, in the Gohma fight, four saves by the chord
and then four from the menu:

| Build | The game stands | Asked to on the disk |
| --- | --- | --- |
| before (`v0.0.2-56-gd2f7d4a`) | 6.42, 4.79, 4.64, 4.43; 4.31, 5.69, 4.77, 4.96 s | the same |
| after | 0.42, 0.36, 0.40, 0.38; 0.39, 0.39, 0.38, 0.39 s | 4.8 to 6.3 s |

Nearly all that is left is the renderer's part, which the render thread reads back from the GPU and
copies (0.35 to 0.39 s).

A first version gave the card whole files. A read of the game then waited behind them: `hyrule`
replayed with 20 saves in 180 s and the page cache dropped before each had the guest in `pread64` of
the game file for 2.5 s. So the thread writes 256 KiB at a time and waits for each:

| `hyrule`, page cache dropped every 9 s | Longest gap between two frames, the copies left out |
| --- | --- |
| no save | 159 ms |
| saves, whole files | 2623 ms |
| saves, 256 KiB at a time | 182 ms |

Ended 2 s after the chord, the game closed 3.2 s later with the new state in place. With the guest
killed at the same moment, the older state was still there, whole.

### The first picture after loading a savestate

The app keeps its EGL surfaces when a load starts another guest. It also kept the last frame
queued on each screen. On a rewind, subtracting that frame from the new guest's first queued
frame as unsigned integers could give a distance of nearly 2³² VBlanks. The Plus logged a
wait of about 71 billion ms on both panels and capped each wait at 100 ms. The frame queue
filled and the sound ran out. This lasted until a gap in the game's pictures let
`pause_refresh` bring the target back within one refresh of the first one it could reach.

Each guest now has its own `DisplayClock` and screen placements (`app/jni/app.cpp`, `run`).
The first picture on each panel takes the first refresh it can reach. A scene change within a
guest keeps its cadence as before. The host test `state-load-clock` loads frame 1 on the same
surfaces and checks the requested presentation time of every swap.

On the RG DS Plus on 2026-12-21, two builds of `243273c` with and without this change ran the
first 1700 guest frames of `kokiri` at the default 30 pictures a second. After a warm-up, the
order was A, B, B, A, B. Each run saved with L3 + R3 at frame 350 or 351 and loaded with
SELECT + L3 + R3 near frame 1065. The rate is the second ten-second window of the new guest
(204.55 audio frames a second is real time). Silence counts all its silent output samples at
48 kHz, including the start of the new guest.

| Build | Audio frames a second | Silence in seconds | Silence after the first 10 s |
| --- | --- | --- | --- |
| A, clock kept | 75.6, 71.0 | 16.861, 19.294 | 10.760, 12.856 s |
| B, fresh clock | 204.4, 204.6, 204.7 | 0.087, 0.097, 0.072 | none |

The same chords at the title without an input script gave 69.5 and 204.5 audio frames a
second, respectively. A stayed slow to the end of the run, over a minute after loading.
Total silence fell from 44.268 s to 0.066 s. Both title runs and all five replays ended
with `END ok`. Only A logged the 100 ms limit on either panel.

One more `kokiri` replay per build measured the displays for 20 s starting 1 s after the
first picture of the new guest. Both loaded frame 351. Use `--profile 1 --profile-off 5
--warmup 1 --measure 20` to leave out the GPU timer queries and the guest's own stage log.
The guest refuses to save while that log is active.

| After the load | A | B |
| --- | --- | --- |
| App presents per second, mean | 9.98 | 29.87 |
| Time waiting for page flips | 19.04 s | 9.80 s |
| Late pictures on each panel | 197 | 0 |
| On-time intervals on each panel | 0 of 198 | 593 of 593 |
| Load pauses counted separately on each panel | 0 | 2 |
| Silent output samples in the window | 66.78 % | 0 % |

These are equal windows of wall time. A reached guest frame 772 and B reached 1620.
The logs are in `build/plus-runs/perf24/`.

### The ending in sepia

The game's last picture, the castle courtyard with Zelda at the window, turns sepia and fades. On the
RG DS Plus the game ran at about half speed there, for some 30 s. The maintainer's recording
`20261219-154903-card-played` has it at guest frames 90766 to 91690.

At each of its 463 steps the game draws the scene, copies the top screen's colour buffer into a
texture (GX TextureCopy, 480x400 RGBA8 at physical `0x182447C0`, to a 512x512 texture at
`0x183AB300`, starting the copy at `0x183E3300` in the capture of frame 91200) and draws that
texture over the same buffer. The copy ran on the CPU. So the render
thread waited for the GPU, read the colour buffer back, read the depth buffer back too, which nothing
there reads (about 12 ms of the step), and decoded the texture.

The copy now stays in GL ([Graphics](06-graphics.md), "Transfers"). The replay of the whole recording
on the Plus, 26 minutes, before (`v0.0.2-31-g1e294fd-dirty`) and after, both measured on 2026-12-19:

| Seconds of the stretch | Pictures a second | Guest VBlanks a second | Read-back, at most | On time, worse panel | Silence |
| --- | --- | --- | --- | --- | --- |
| before | 30 | 41 | 652 ms a second | 10 % | 7.8 s |
| after | 30 | 60 | 0 | 99.6 % | 0.25 s, from the capture itself |
| before | 60 | 33 | 638 ms a second | 8 % | 13.8 s |
| after | 60 | 60 | 0 | 99.8 % | 0 (a second run with a capture: 0.3 s, around it) |

Both runs at 30 took a panel capture at frame 91000, which stops the render thread for about 350 ms.
All of the silence after the change is in that second. So 30 pictures were slow there too, only less.

The picture: the recorded command stream of frames 90703 to 91800, drawn on the Plus's own GPU by the
renderer before and after, gives the same digests for all 1098 frames, with pictures in between and
without, and so it does on the host. In the app the panel captures at frame 91000 are equal at 30 and
at 60 after the change. Against the capture before it, 1.1 % of the colour values differ, nearly all by
1 of 255 and at most by 8, all on one patch of floor. Since the renderers agree on the same commands,
ASSUMPTION: the difference comes from what the game sent in a run at 41 VBlanks a second. A digest that
differs between the two renderers would prove it wrong.

`kokiri`, `hyrule` and `boss` ran once each with the change, at 30 pictures, counted as P1 counts them:
99.99, 100 and 99.90 % on time on the worse panel, no silence. The four P1 runs of the same day had
99.94 to 100, 99.95 to 100 and 99.92 %. In `boss` that is 5 late pictures of 4908 where the others had
at most 4, which one run cannot tell from chance.

The RG DDS drew the ending with the change on 2026-12-19, at 60 pictures, from a savestate at frame
89703 with the recording's inputs: the sepia picture is right, no silence in the stretch, no STOP. The
maintainer watched it and found nothing wrong. How many pictures were on time was not measured, and
neither was the ending there before the change.

The RG DS drew it the same evening, in the same way, once at 60 and once at 30 pictures. In the 15 whole
seconds of the stretch it kept real time, with no read-back and no silence; 2 pictures were late on each
panel at 60 and 1 at 30. The maintainer watched it there too and found nothing wrong. Right after the
stretch, where the credits start, 0.17 s of sound were missing at 60. A shader was built there for the
first time (171 ms). The run at 30 came second, had it in the cache and missed 0.02 s. The ending was not
measured on the RG DS before the change.

### Vertex data kept

Each draw copied its indices and vertices into the stream buffers, 46 to 63 ms of the render thread's
second on the RG DS Plus. Counted on the host over the recordings `boss`, `hyrule` and `kokiri` (guest
frame 5000 to the end), no page of 4 KiB that a draw's indices and vertices lie on had changed since the
same ones were copied last in 98.3, 96.1 and 94.8 % of the draws. A stream writes no range twice before
it gets new storage, so those bytes are still there. The renderer now draws from them
([Graphics](06-graphics.md), "Vertex fetch and draws").

On the Plus, 2026-12-19, one replay each with `--lever 4152` (bit 12 set, every draw copies) and
`--lever 56`, both of a pair with one build, `--profile 1 --profile-off 1`, 30 pictures:

| | `boss` | `hyrule` | `kokiri` |
| --- | --- | --- | --- |
| draws that copied nothing | 96.2 % | 95.8 % | 95.0 % |
| copying, ms a second | 49 → 10 | 63 → 13 | 46 → 10 |
| the same, mean of the eight busiest seconds | 67 → 15 | 72 → 15 | 88 → 15 |
| GL calls, ms a second | 139 → 136 | 187 → 180 | 140 → 135 |
| render thread busy, ms a second | 346 → 304 | 419 → 354 | 328 → 282 |
| the same, mean of the eight busiest seconds | 509 → 443 | 495 → 421 | 559 → 468 |
| its busiest second | 662 → 560 | 515 → 443 | 607 → 501 |
| top pictures late | 5 → 5 | 0 → 0 | 3 → 2 |
| silence | 0 → 0 | 0 → 0 | 0 → 0 |

So the render thread does 12 to 16 % less. At 30 pictures a player sees no difference: the three replays
were on time before. The app's RSS stayed the same (`boss` 92.7 and 92.8 MB); the table takes 1.2 MB at
most.

The pictures are the same: `tools/replay-same.sh` against main gives SAME for all 47462 frames of the
three recordings. With the Plus's settings (2x, the 2D layer, separable programs) 2 to 4 frames of some
runs differ on the host's Radeon, never the same ones. `main` differs from itself there in the same way,
so that is not this change.

On the RG DS, the developer app at its defaults (2x, 30 pictures), one build, `--ei lever 4120` (every
draw copies) against `--ei lever 24`, the night of 2026-12-19, seconds 20 to the end:

| | `hyrule`, copying | `hyrule`, two runs | `boss`, copying | `boss` |
| --- | --- | --- | --- | --- |
| copying, ms a second | 38 | 14, 14 | 30 | 11 |
| render thread busy, ms a second | 465 | 438, 438 | 411 | 388 |
| the same, mean of the eight busiest seconds | 554 | 521, 527 | 567 | 536 |
| top pictures on time | 99.63 % | 99.67, 99.67 % | 99.56 % | 99.61 % |
| silence | 1 ms | 13, 3 ms | 8 ms | 16 ms |

That is 5 to 7 % less for the render thread. The copy costs less there to begin with, and the present and
the swap take a larger share than on the Plus. Both panels captured after the last frame are equal byte
for byte between the two paths, in both scenes. The silence falls at the loads, as in the runs of `main`
of 2026-12-17 (11 to 40 ms in `boss`, 12 and 15 ms in `hyrule`).

At 60 pictures the RG DS puts most of the time it saves into more pictures in between. `boss`, two
replays each in the order new, old, new, old, seconds 20 to the end:

| | copying | kept |
| --- | --- | --- |
| top pictures a second | 49.5, 51.4 | 52.3, 52.4 |
| top pictures on time | 99.31, 99.27 % | 99.45, 99.46 % |
| render thread busy, ms a second | 627, 645 | 615, 616 |
| silence, nearly all in the lightning | 0.15, 0.28 s | 0.39, 0.31 s |

A replay of another build without the change lost 0.26 s of sound. So the lightning breaks the sound at
60 with and without it. ASSUMPTION: the small difference is chance, or comes from the additional pictures
in between: the guest leaves them out by the render thread's CPU share (`runtime/hle/interp.cpp`), and
that share is lower now. More silence with the change at 30 pictures as well would prove it wrong.

The gain from keeping vertex data has not been measured on the RG DDS or at 60 pictures on the
Plus. The following comparison keeps the cache on for both runs.

### Sound during the lightning at 60 pictures on the Plus

On 2026-12-21 the Plus replayed `20261213-170701-boss` with the pictures in between enabled.
In a trace starting from guest frame 10500, the step at frame 11405 took 45.7 ms. The next
four took 47–51 ms each against a budget of 33.3 ms. The guest used 36–39 ms of CPU per step.
At the start of those five steps the audio ring held 14, 10, 9, 4 and 0 unread blocks. Only
one or two frame slots were occupied and the render thread's four-step CPU share was 56–78 %.
The previous rule allowed all five extra draws. It first saw 90 % at frame 11415.

With the Plus's normal target of 16 blocks, `interp_begin` now leaves out the extra draw when
ten or fewer remain during playback. Ten blocks of 160 stereo samples at 32728 Hz give about
49 ms to recover. The same eight clear steps as for the frame queue allow the extra picture
back. This changes neither buffer size nor the game's clock. The check is off without an
audio consumer, while the DSP sleeps, at a target of eight and during the temporary
refill to 32. [RG DS Vulkan at 60 FPS](07-audio.md#lightning-on-the-rg-ds) also uses
the 16-block target. For A/B these runs used bit 13 to disable the check (`--lever 9272` versus
`1080`). To repeat that comparison after the change below, use `9272` versus `17464`.

Measured on `243273c` with the display clock reset on a new guest, a Clang player build,
`--profile 1 --profile-off 1 --warmup 30 --measure 185`, one replay from boot each. Neither
run throttled. Silence is the count of missing output frames at 48000 Hz inside the window.

| `boss` | Previous rule | With the audio check |
| --- | ---: | ---: |
| Silence | 610.2 ms | 0 ms |
| Top pictures late, whole window | 67 | 31 |
| Top pictures late, seconds 157–163 | 40 | 4 |
| Slowest second there, guest VBlanks/s | 43.3 | 59.8 |
| Longest frame interval there | 39.4 ms | 44.8 ms |
| Mean pictures/s, whole window | 54.46 | 53.89 |
| Steps with an extra picture, whole run | 82.3 % | 80.5 % |

With the same guest binary and the state at frame 10500, six seconds to warm up and 20 s
measured, the order was on, off, off, on, on. Each run used the original input script.

| Audio check | Silence, ms | Late top pictures | Longest frame interval, ms |
| --- | --- | --- | --- |
| Off | 105.9, 33.9 | 11, 8 | 34.8, 38.9 |
| On | 0, 0, 0 | 5, 3, 4 | 44.3, 42.0, 43.0 |

For a second fight the Plus ran the regular BananaOS build of the same tree with the same
guest, once per setting, from boot. The input was `20261219-154903-card-played`, measured
for 240 s after 30 s warm-up. The four bursts account for all missing sound in the window.
The rows group one-second windows by the midpoint of their guest frame range.

| Guest frames | Silence off → on, ms | Late top pictures off → on | Longest frame interval off → on, ms |
| --- | ---: | ---: | ---: |
| 10200–10700 | 229.4 → 0 | 18 → 1 | 34.0 → 44.9 |
| 11700–12200 | 154.3 → 0 | 13 → 3 | 34.1 → 34.5 |
| 14100–14600 | 43.3 → 0 | 7 → 4 | 90.1 → 81.1 |
| 15350–15900 | 862.5 → 0 | 54 → 1 | 33.9 → 43.1 |

Over the 240 s, silence fell from 61900 output frames (1290 ms) to zero, late top pictures
from 123 to 38, and mean pictures/s from 50.92 to 50.30. The CPU throttled in one five-second
sample with the check off and seven with it on, down to 1800 and 1416 MHz respectively.
The second run started warmer. The gain is in keeping game time and sound together. Some
intervals still exceed two refreshes and the picture rate still changes during the fight.
At frame 14347 with the check on, the interval included 21.3 ms of command parsing and 52.6 ms
of drawing. The long interval there remains open.

### Extra pictures during the lightning on the Plus

The maintainer's 60 Hz recording `20261221-014917` has four lightning attacks. At the first
one the app often held three frame slots with 13–14 audio blocks still unread. A full
queue held off extra pictures until the eighth clear step. Ignoring the queue whenever
sound was available raised the mean over 85 s from 43.8–47.4 to 52.3–54.4 pictures/s in
two trials each. Intervals of three or more refreshes on the top screen went from 2 and 6
to 7 and 7. Most of the gain was between attacks. The runs differed in thermal throttling.

The guest still counts a full queue against the eight clear steps. During recovery it can
draw an extra picture on even steps when the Plus has 11–16 blocks in reserve and the
render thread is below the CPU limit. Low sound or a busy render thread still cancels it
immediately. A cut, a missing camera or a late game step still gets just the game's own
picture. The default 30 Hz mode never enters this check.

On 2026-12-21 the Plus replayed the same input from a state at frame 9300, with 4 s of
warm-up and 85 s measured. The comparison uses `--lever 17464` for the previous rule and
`1080` for alternate draws during recovery. Both keep the low-audio check. The app ran
with profiling and without GPU timer queries or guest stage timings (equivalent to
`--profile 1 --profile-off 5`). A test build kept the top panel's guest frame number and
actual flip time in memory and wrote them out at the end.

Each attack covers 180 guest VBlanks, starting at 9775, 11375, 12445 and 14035.
Each interval belongs to the guest frame shown at its end. Rate is the number of new
top pictures divided by the duration of their intervals. The slowest second counts new
pictures in a sliding window of 60 panel refreshes. A gap of at least three refreshes
holds a picture for at least 50 ms, even if the next one meets its scheduled refresh.

The table gives two pairs with complete timestamps for all four attacks, in run order.
The first pair used the app's log ring. Its timestamps cover the attacks, though the ring
dropped some lines at shutdown. The second pair wrote the timestamps directly after the
measurement. We excluded an earlier pair with missing timestamps during the fourth attack.

| Rule | Pictures/s at attacks 1, 2, 3, 4 | Mean | Slowest second | Gaps ≥50 ms | Longest gap |
| --- | --- | ---: | ---: | ---: | ---: |
| Alternate | 40.9, 41.1, 40.9, 43.0 | 41.5 | 37 | 3 | 50 ms |
| Previous | 34.5, 38.0, 39.3, 35.3 | 36.8 | 33 | 4 | 67 ms |
| Alternate | 43.2, 43.1, 40.5, 41.4 | 42.1 | 38 | 1 | 50 ms |
| Previous | 34.5, 33.8, 35.3, 35.2 | 34.7 | 32 | 5 | 83 ms |

Over both pairs the mean of the eight attack rates rose from 35.8 to 41.8 pictures/s.
The Plus throttled in 16 of 45 and 18 of 47 samples with alternate draws, against 1 of 45
and 8 of 46 with the previous rule. Samples were two seconds apart. In the second pair
the whole 85 s averaged 47.29 versus 43.26 pictures/s with zero underruns, zero silence
and zero ALSA xruns in both runs. The first pair's audio windows also show no loss.
The counters for the whole process include silence as the saved state starts up.

The regular Plus player then ran the same recording from boot with the packaged guest.
After the first 10 s, all 238 measured seconds had zero underruns, zero silence and zero
ALSA xruns. The seven underruns already counted by second 10 (3244 silent output frames,
67.6 ms) were unchanged at exit, as in the earlier replay. The full window averaged
52.95 pictures/s and had 34 intervals of at least three refreshes, including loads. The
earlier replay averaged 53.20 and had 28 such intervals. Guest stage timing and thermal
throttling differed between those runs. Only the paired attack windows above compare
the two recovery rules under the same profiling settings.

### Reusing command lists during the lightning on the Plus

The Plus replayed the maintainer's recording `20261221-024458` from the saved state at
the start of frame 9001. The four attack windows start at 9896, 11570, 14509 and 16065, one
second before each Y press. Each covers 180 guest VBlanks. The top panel timestamps,
slowest second and gaps use the method above.

One prototype kept the preceding large command list as a template. For an equally long
list on the next VBlank it sent only the changed 64-byte blocks when that saved space.
By frame 9953 it had saved 77,531,896 bytes on 241 matching lists with 88,696,816
payload bytes. This excludes the updates to the linear heap. The first
attack ran at 42.3 pictures/s against 42.7 and 43.1 in two controls. The game still
had to generate the second list to determine which commands changed.

Another prototype read each list directly from the renderer's copy of the linear heap.
It sent whole dirty pages recently used for large lists and skipped a repeated flush
payload when every page of the known buffer was still write-protected and clean. It also
avoided redundant GL bindings within a command sequence. These were replay experiments.

The short trials used 4 s of warm-up and 16 s of measurement with the profiling settings
above. Allowing extra pictures on two of every three recovery steps, subject to the same
audio and CPU limits, gave 42.1 pictures/s at the first flash without this prototype
and 47.0 with it. Allowing one on every eligible step dropped the latter to 43.4 despite
raising the 16 s mean from 49.5 to 53.2.

Two separate image checks compared each prototype with the original at frames 9900–10079.
Forcing the same 90 extra pictures in all three runs made it possible to compare the
same poses. All 180 RGB images per panel matched by SHA-256, before the FPS overlay.
Reading both panels back stalls the renderer, so those runs tell us nothing about timing
or audio. This comparison covers the first attack only.

A separate replay across all four attacks kept a second copy of every referenced list.
The renderer compared each reference with the submitted bytes before executing it.
All 29,472 references counted through frame 16800 matched. This checks only the commands.
A general implementation would also have to account for
writes by the GPU to the same memory between the guest's updates.

The longer trials measured 126 s each after 4 s of warm-up. The controls used the
current guest. The second trial changed only the recovery rule to two steps in three.
The combined trials used that rule and the prototype that reads lists from the heap.
Each retained the low-audio check. The table counts gaps of at least 50 ms during the
four attacks, excluding the rest of the 126 s.

| Trial | Pictures/s at attacks 1, 2, 3, 4 | Mean | Slowest second | Gaps | Whole 126 s, pictures/s |
| --- | --- | ---: | ---: | ---: | ---: |
| Control | 44.8, 45.0, 44.0, 44.3 | 44.5 | 42 | 0 | 46.36 |
| Recovery only | 42.3, 44.3, 41.8, 42.0 | 42.6 | 38 | 1 | 50.74 |
| Combined | 46.7, 47.7, 46.7, 41.3 | 45.6 | 40 | 0 | 50.70 |
| Combined | 46.0, 46.3, 46.0, 45.7 | 46.0 | 42 | 0 | 49.26 |
| Control | 39.2, 45.5, 44.6, 42.2 | 42.9 | 36 | 0 | 46.59 |

Across the eight attacks per variant, the controls averaged 43.7 pictures/s and
the combined trials 45.8. The last control showed thermal throttling in 10 of 67
samples, all near the end starting at 111 s of process time. The other four trials
in the table showed none. The first pair alone gained 1.1 pictures/s and lost two
in the slowest second. The fourth attack varied by over four pictures/s between
the two combined runs. None of these trials sustained 60 pictures/s in the lightning.

During the 252 s measured in the combined trials, the audio counters recorded zero
underruns, silent frames or ALSA xruns. The process totals include 183 and 192 ms of
silence as the saved state starts, before the measurement. The only top interval of
three refreshes across both 126 s windows ended at frame 15915, before the fourth
attack. Frames 16214–16393, which include the uneven sequence after that attack in an
earlier replay of the current guest, averaged 48.3 and 49.6 pictures/s in the two
combined trials. Neither had a gap of three refreshes there.

### The program cache

A GLES program links slowly on the Mali driver. A fragment program takes about 30 ms, and the one
vertex program takes 7.1 s. So the app links every program it will need at the first start, on
four threads. It derives the list from the RomFS and keeps the driver's program binaries in its
own cache.

| Measurement (2026-12-06) | Time |
| --- | --- |
| first start: list and 1037-1051 links on 4 threads | 17.9-18.7 s |
| second start | 167 ms |
| links during the maintainer's 10-minute play after that | none |

## Changes that failed

### 60 fps: dropped

The game has a frame divider in its own code, a constant. Its world steps once per drawn
picture. We set the divider to 1, and the game drew every VBlank, with each picture
pixel-identical, but the game then ran at double speed. A real 60 fps would need the renderer
to make the pictures in between: draw matching, matrix blending and one more picture of latency.
That is a large new class of errors. The maintainer chose 30 fps at 2x instead.

Since 2026-12-17 a prototype makes the pictures in between in the guest instead
(`--lever 1024`, [Native execution](04-native-execution.md#picture-in-between-lever)): the game's own
draw runs a second time with blended matrices. It is for a device with room to spare, not for the
two above. Its cost over the boss recording on the host, without and with the lever. The guest is
the 64-bit one under QEMU, so its times compare with each other and not with a device's:

| | without | with |
| --- | --- | --- |
| draws, all 13184 frames | 788 200 | 1 499 112 (110 more per picture in between) |
| draws, frames 10000-12000 (the fight) | 221 828 | 434 719 (213 more per picture in between) |
| guest CPU time, no recording (2 runs) | 61 and 64 s | 79 and 75 s |
| guest time per frame, frames 10001-12000, recording | 8.8 ms | 12.1 ms (6.6 ms per picture in between) |
| frame record, frames 10001-12000 | 449 KB | 855 KB |
| replay's draw time | 6.0 s | 11.2 s |

The render thread's work nearly doubles.

On the RG DDS (2026-12-17, one build, the played recording `recordings/20261217-001428` replayed,
301 s window from guest frame 1209, lever 0 against 1024, two runs with the lever; `main` before
the app knew the lever gave 29.92 fps and 99.50 % on time in the same replay):

| | without | with (two runs) |
| --- | --- | --- |
| pictures a second, mean | 29.91 | 59.49 and 59.50 |
| frame time p50 / p95 / max | 33.9 / 40.5 / 128 ms | 16.6 / 21.2 / 123 and 16.6 / 21.8 / 131 ms |
| top pictures on time (against the guest's VBlanks) | 99.44 % | 99.58 and 99.68 % |
| top intervals of 4 or more refreshes | 21 | 13 and 16 |
| draws a guest frame | 75.4 | 145.6 |
| render thread's work a frame, without the display, p50 / p95 | 1.0 / 13.7 ms | 3.8 / 8.4 and 3.8 / 8.2 ms |
| GPU time a frame (timer queries) | 0.57 ms | 1.04 and 1.02 ms |
| silence | none | none |
| RSS app / guest | 364 / 103 MB | 362-366 / 103 MB |

The guest's own time a frame (its MEASURE lines, frames 10001-19200) was 5.17 ms without and 4.90
and 4.93 ms with the lever: the 6.6 ms a picture in between of the host did not show there, and why
is not known.

On the RG DS Plus (2026-12-17, the build of `main` d9c7335, the recordings `hyrule` and `boss`
replayed with `--profile 1 --profile-off 1` and the acceptance's windows, `--lever 56` against
`1080`, on battery, never throttled, 1992 MHz):

| | hyrule 56 | hyrule 1080 | boss 1080 | boss 56 |
| --- | --- | --- | --- | --- |
| top pictures on time | 99.97 % | 99.12 % | 93.49 % | 99.65 % |
| top pictures 2 or more refreshes late | 0 | 1 | 61 | 3 |
| guest VBlanks a second | 60.00 | 59.94 | 57.12 | 60.00 |
| lowest speed, 10-second windows | 100 % | 99 % | 75 % | 100 % |
| silence (audio frames) | 4001 | 13018 | 426930 | 4001 |
| `perf: LOAD` guest / app | 6.8 / 14.3 ms | 10.5 / 16.5 ms | 9.2 / 17.9 ms | 5.8 / 14.3 ms |

In the worst second of `boss` with the lever the app was busy 1012 ms (681 ms drawing) and the
guest 863 ms. The guest counted 0 late steps: it waited for free frame slots, so its VBlanks
slowed with the app and every step looked on time. The render thread is the limit on the Plus.

Since then the step also asks how many published frames the app has not read, and leaves the
picture in between out while that queue is full (3 frames), and for the 8 steps after
(`runtime/hle/interp.cpp`, the app's load). The same replays with `--lever 1080`, one each, with
the threshold and the wait tried:

| | none | backlog 2, 8 steps | backlog 3, 8 steps (taken) | backlog 2, 2 steps |
| --- | --- | --- | --- | --- |
| hyrule: steps with a picture in between | 99 % | 38 % | 92 % | 40 % |
| hyrule: top pictures on time | 99.12 % | 99.90 % | 99.29 % | 99.69 % |
| boss: steps with a picture in between | 98 % | 47 % | 74 % | 60 % |
| boss: top pictures on time | 93.49 % | 99.69 % | 97.14 % | 97.50 % |
| boss: 2 or more refreshes late | 61 | 3 | 18 | 3 |
| boss: guest VBlanks a second | 57.12 | 60.00 | 59.93 | 60.00 |
| boss: silence (audio frames) | 426930 | 4001 | 14136 | 4001 |

With the pictures in between a backlog of 2 is the normal state, so 2 leaves out most of them in a
scene that keeps time. 3 keeps them where the Plus has room and catches the boss fight's loss of
speed, but not all of its late pictures. Two replays of the same build (backlog 2, 8 steps) showed
6972 and 8062 top pictures in `hyrule`, so one replay each is a coarse comparison.

A sooner sign than the full queue: the app writes its render thread's CPU time to the boundary
(`app_busy_us`, layout 11) after each frame, and the guest leaves the picture in between out while
that thread used 90 % or more of the last four steps. A share of wall time did not work: the
render thread waits in its swap for a buffer the display still holds, and that share put 1739 of
`hyrule`'s 6882 steps at 90 % or more in a replay that kept time, leaving 13 % of them blended.
With the pictures one refresh apart the app also no longer presents a screen whose picture has not
changed: the bottom screen in about 3000 to 3500 frames of a replay, about 0.6 ms each. The same
build twice, `--lever 1080`:

| | queue only | CPU share and queue, run 1 | run 2 |
| --- | --- | --- | --- |
| hyrule: steps with a picture in between | 92 % | 69 % | 74 % |
| hyrule: top pictures on time | 99.29 % | 99.70 % | 99.69 % |
| boss: steps with a picture in between | 74 % | 69 % | 70 % |
| boss: top pictures on time | 97.14 % | 97.64 % | 97.57 % |
| boss: 2 or more refreshes late | 18 | 7 | 7 |
| boss: silence (audio frames over the run; in the window) | 14136 | 4001; 0 | 4001; 0 |

The boss fight's CPU share sat mostly at 40 to 70 %, so its remaining late pictures are not the
render thread's CPU. The GPU is not it either on the average: with Panfrost's profiling switched
on for two replays (`/sys/bus/platform/devices/fde60000.gpu/profiling`, back to 0 after), the
engines' times in the app's `fdinfo` gave the fragment engine 40-58 % of each 10 seconds with the
lever and 25-43 % without, the vertex-tiler 13-33 % and 7-20 %. The late pictures' causes (the
LATE lines) were the flip (46 and 40 %) and the queue margin (37 and 41 %), not the render (5 and
7 %): at one refresh apart the present path's margins are what is left. The GL timer queries are
no help on the Plus: they read 0.01 ms a frame, and with them on even `--lever 56` fell to 93.37 %
on time.

#### The present path at one refresh apart (2026-12-18)

The on-time share above hides pictures the app throws away: the picture after one left out is due
that much later and counts as on time. A trace of every top picture on the Plus (frame, publish,
queue, refresh queued for, refresh shown; `--lever 1080`, the windows above, on battery) showed
how many of the game's steps reached the panel at their own distance, with no picture left out
between them. `main` (f4e7b2d, which also has the [cheaper draws](../open-points-history.md#9-sound-during-the-fight))
against the changes below, two replays each (one of `hyrule` before):

| | before | after |
| --- | --- | --- |
| boss: steps shown at their distance | 92.18 and 97.06 % | 99.52 and 99.54 % |
| boss: shown pictures with others left out before them | 658 and 268 | 9 and 11 |
| boss: top pictures on time, as counted above | 98.99 and 99.33 % | 99.54 and 99.55 % |
| boss: 2 or more refreshes late | 2 and 1 | 4 and 5 |
| boss: steps with a picture in between | 75 and 78 % | 69 and 69 % |
| boss: silence in the window (audio frames) | 1627 and 741 | 6107 and 3750 |
| hyrule: steps shown at their distance | 96.31 % | 99.53 and 99.57 % |
| hyrule: shown pictures with others left out before them | 299 | 9 and 5 |
| hyrule: top pictures on time, as counted above | 99.55 % | 99.60 and 99.60 % |
| hyrule: steps with a picture in between | 50 % | 38 and 40 % |
| hyrule: silence in the window (audio frames) | 1003 | 2390 and 1451 |

What changed (`app/jni/app.cpp`, `app/jni/ontime.h`):

- A new picture is no longer left out because two newer frames are published, as long as it still
  reaches its refresh (`skip_present`, `DisplayClock::in_time`). One refresh apart that backlog is
  the normal state.
- A distance of 4 VBlanks made by pictures left out is no longer taken for a load pause
  (`vblank_spacing`); the picture after it came a refresh early. This one also holds at 30.
- The cadence goes forward again when a picture takes more than 4.5 refreshes from the guest's
  publish to the panel (`ontime::Lag`). Without it the first change alone let that time grow to
  92-106 ms (p95), and the guest waited for free slots: 61 % of `boss`'s steps and 32 % of
  `hyrule`'s had a picture in between, with 7077 and 8443 audio frames of silence in `boss`. With
  a limit and no rest after a move the bottom screen of one `boss` replay went back and forth, 174
  uneven steps against 49 to 61.

The price is fewer pictures in between and a little more silence. `boss` loses its sound in one
place, seconds 160 to 162: a frame there takes the app 23 to 28 ms, too long for one refresh, and
`main` lost some there too. A higher bar for the pictures in between to come back (60 % of the
render thread instead of 90 %) was tried in two replays each and gave nothing beyond the spread
(`boss` 99.15 and 99.61 %, 3270 frames of silence in both), so it is not in.

With `--lever 56` (30 pictures) the same build had `boss` at 99.69 % and `hyrule` at 99.92 % on time,
2 and 0 pictures 2 or more late, and no silence in the window (one replay each).

On the RG DDS (the recording `20261217-001428`, a 301 s window, one replay each, the app of
2026-12-17 first): 99.47 and 99.59 % of the top pictures on time, 31 and 12 pictures left out for a
newer one over the run, 18218 and 0 audio frames of silence. The first run had one frame of 322 ms
that the second did not, so its silence may be that frame's and not the old code's.

Its bottom screen has a new picture every second VBlank. Queued one refresh after the last, each went
to the first refresh it could reach, and 83.18 % were on time (762 late, 749 early of 8983). Queued
by its distance in guest VBlanks, as on the Plus (`queue_spacing`), the same replay gave 99.47 and
99.53 % (35 and 33 late), and the top 99.79 % both times, with no silence.

#### The RG DS at 60 (2026-12-20)

The maintainer played `main` (37f03dc) there with the 100 % save and 60 pictures for 5 minutes: sound and
picture stuttered, no picture error. The recording of that run, replayed (`--ei profile 1`, one replay each,
seconds 20 to the end; the played run itself lost 1.90 s of sound):

| | 60, vertex data kept | 60, copying | 30, vertex data kept |
| --- | --- | --- | --- |
| silence | 3.56 s | 2.20 s | 0.05 s |
| top pictures on time | 97.42 % | 97.74 % | 99.17 % |
| top pictures late | 275 | 205 | 39 |
| render thread busy, ms a second | 643 | 644 | 436 |
| the same, mean of the eight busiest seconds | 827 | 837 | 708 |
| steps with a picture in between | 63 % | 54 % | none |

So the pictures in between are the cause. From second 160 on the scene has 8000 to 17000 draws a second with
them, and the game falls to 45 to 58 VBlanks a second. Two threads are at their limit there: the render thread
at 70 to 84 % CPU with the rest of its second blocked, and in the worst 100 frames the guest, whose own work
takes 17 to 20 ms a VBlank against 13 to 15 ms at 30. The clock stayed at 1992 MHz, at 71 °C or less. Nothing
points to the GPU, but its time was not recorded.

The rule that leaves pictures in between out comes too late there. The render thread never had 90 % CPU over
a second, and four of five times the rule acts the frame queue is already full. The table does not show that
keeping the vertex data costs sound: the played run kept it too and lost less than the replay that copies.

### Dynamic resolution: out

The plan had dynamic resolution from the start (1.6x to 1.0x with hysteresis). We took it out
before building it. The slow seconds we measured cost CPU time in the render thread and in the
guest process. A lower resolution does not buy that back, and the GPU is under half busy at 2x.
It comes back only if a scene's cost turns out to be the GPU's.

### Panel-size rendering as the default

Rendering at the panels' own size (`native 1`) doubled the GPU's busy time and left the CPU's
time unchanged. On the display, 85-117 pictures a run then came one refresh late, and the gate
failed in 3 of 9 runs. The later 2x setting with a larger present queue margin passed, so
`native 1` stays a setting.

### A higher resolution on the RG DS Plus

The Plus has two 1024x768 panels. The default draws the top's 800x480 and the bottom's 640x480 on
the whole panels, scaled by 1.28 x 1.6 and by 1.6. On 2026-12-14 we replayed the played boss
fight (`build/plus-runs/20261213-170701-boss`, 150 s warm-up, 65 s measured) with the screens
rendered larger (`--native 1 --render`). "Late" counts the top's pictures shown after the guest's
VBlank they belong to, of about 1900.

| Top | Bottom | Pictures a second, mean | Late |
| --- | --- | --- | --- |
| 800x480 (default, three runs) | 640x480 | 29.71, 29.86, 29.87 | 36, 35, 32 |
| 720x540 | 640x480 | 29.67 | 134 |
| 1024x480 (two runs) | 640x480 | 29.03, 29.45 | 100, 153 |
| 1024x576 (two runs) | 640x480 | 28.81, 28.30 | 111, 142 |
| 800x480 | 1024x768 | 28.00 | 168 |
| 1024x768 | 640x480 | 25.51 | 383 |
| 1024x768 | 1024x768 | 23.59 | 680 |

Every larger size shows more late pictures; the panels' own size on both loses six pictures a
second. The CPU's frame work stayed at 12.1-13.3 ms (p50), so the cost is the GPU's. The default
stays. 720x540 holds about the top's pixel count and still came late more often; we have not
found out why (it runs the `native 1` path, not the 2x one).

The same day we tried a smoother upscale of the default's pictures (`--smooth 1`, the area mean
of `app/jni/blit.h`). "Late" is again the top's.

| Upscale | Boss: pictures a second, late | Hyrule Field: pictures a second, late of about 5680 |
| --- | --- | --- |
| nearest (default) | 29.75, 29.79; 93, 41 | 29.93; 8 |
| area mean, four fetches a pixel | 27.06, 27.73; 240, 252 | not run |
| area mean, one linear fetch | 29.36, 29.62; 40, 58 | 29.93; 24 |

The one-fetch filter holds the rate within what two runs of the default differ by, but on Hyrule
Field 118 pictures came a refresh early and 120 a refresh late against 32 and 35. It was a
setting in the in-game menu for a day. The maintainer played the fight against Ganondorf with it
on 2026-12-14 and the sound crackled; the replay of that run counted 1418 ms of silence with the
filter and 536 ms without ([Audio](07-audio.md)). The menu's entry is gone; `--smooth 1` stays
for replays.

### ETC1 textures

ETC1 and ETC1A4 are 58 % of the texture formats up to the title screen. Three ways to upload
them faster:

| Way | Result |
| --- | --- |
| decode a block once (kept) | 4.3 times faster decode |
| upload as compressed ETC2, then a compute pass to the flipped RGBA8 | identical pictures, but slower on the Mali: a dispatch costs about 0.5 ms; not merged |
| sample the compressed texture directly, with the t axis mirrored | dropped: the pictures would not be identical, and the rule then had no "equivalent" tier |

A decode ahead on a worker thread followed. Together these texture changes gained about 0.3
points of the on-time share, because most late pictures sat in the transition seconds.

### Textures made ahead on two threads

On the RG DS Plus the late pictures of the Ganondorf fight fall on the same guest frames in every
replay, and several of those frames bring a burst of new textures. Two ways to make a burst cheaper
were examined on 2026-12-18.

**A cache by content** was not built. On the host, the recording's misses of the texture cache were
counted by the content of their source bytes, format, size and levels (texels of every level):

| Frame | Textures | Texels | Decoded before and dropped by a write | Held at another address | Frames from drop to decode (median) |
| --- | --- | --- | --- | --- | --- |
| the fight, 18001 frames | 723 | 11997 K | 14.5 % | 4.4 % | 17 |
| 2908 | 35 | 338 K | 25.0 % | 1.3 % | 17 |
| 3558 (`boss`: 5108) | 41 | 843 K | 0.0 % | 16.2 % | 2956 |
| 4013 | 41 | 456 K | 23.9 % | 1.8 % | 17 |
| 6505 | 58 | 1053 K | 36.5 % | 4.9 % | 17 |

Most of a burst is new. In 3558 and 5108 the source bytes also arrive in the frame that draws with
them, so no earlier frame can prepare them.

**Two threads that decode and upload ahead of the draw** were built and taken out. Before a frame
ran, its command lists were read for the texture units' registers and the draws; each texture the
cache did not hold went to a thread with a GL context in the render thread's share group. A draw
took the result only when the bytes decoded were the memory's. The reading found all 723 textures of
the fight and all 759 of `boss`, and `tools/replay-same.sh` gave SAME for both recordings. One build
on the Plus, the fight three runs each in turn, `boss` one each:

| | at the draw | ahead |
| --- | --- | --- |
| render thread's texture time, frame 3558 | 16.2, 16.4, 16.9 ms | 8.6, 7.1, 10.6 ms |
| frame 6505 | 18.0, 17.8, 18.3 ms | 6.8, 7.0, 6.5 ms |
| frame 5108 of `boss` | 16.5 ms | 11.4 ms |
| longest frame of a run in the fight | 35.2, 35.2, 36.1 ms | 27.8, 27.0, 27.2 ms |
| parse, mean a frame | 0.89-0.91 ms | 1.07-1.08 ms |
| top pictures late in the fight (by 2 or more refreshes) | 8 (0), 7 (0), 8 (0) | 6 (1), 7 (1), 6 (0) |
| of them at 3558 or 3559 | 1, 0, 1 | 1, 1, 0 |
| at 6505 or 6506 | 1, 1, 1 | 1 (by 2), 1 (by 2), 0 |
| top pictures late in `boss`; at 5109 | 10; 0 | 12; 1 |
| lowest MemAvailable in the fight | 470, 472, 468 MB | 466, 469, 464 MB |
| RSS of the app, highest | 88, 87, 88 MB | 94, 94, 95 MB |
| silence | none | none |

The frames became 6 to 9 ms shorter and their pictures came late all the same. Two things kept the
gain small. With two threads the uploads took about twice as long as on the render thread alone
(frame 3558: 20-23 ms against 9.4). And a `glDeleteTextures` in the parse met the threads' uploads:
deleting between the frames instead took the parse of 3558 from 11.2 to 4.3 ms (one short run each).

**What makes those pictures late.** Fourteen of the 23 late top pictures of the three runs without
the threads have the cause `margin` in their `LATE` line. Ten of these were handed over 4 to 11 ms
before the refresh they were due at: the app asks for 11 ms (`queue_margin`, `app/jni/app.cpp`) and
so gave them the next one. Frames with 2 to 5 ms of work, such as 4233 and 4298, are late in the
same way. The next section tries a smaller margin; what put the cadence there is in "The cadence over a
load pause".

### A smaller queue margin on the RG DS Plus

The 11 ms of `queue_margin` were measured on the RG DS, for Android's compositor; the Plus has none.
So smaller values were tried there on 2026-12-18, in two forms: for every picture, and only for a
picture that would otherwise miss the refresh it is due at, the cadence still starting at 11 ms. One
short run each of the fight against Ganondorf (105 s from second 10):

| Margin | Late, top and bottom | Shown later than queued, top and bottom |
| --- | --- | --- |
| 11 ms | 8, 8 | 0, 0 |
| 6 ms | 8, 9 | 2, 3 |
| 3 ms | 14, 14 | 9, 10 |
| 11 ms, 6 for a picture due | 9, 11 | 2, 5 |
| 11 ms, 3 for a picture due | 10, 10 | 4, 4 |
| 11 ms, 1 for a picture due | 9, 9 | 7, 7 |

Then the long runs, with a fence behind each picture that says when the GPU is done with it:

| Run | 11 ms: late, top and bottom | 1 ms for a picture due |
| --- | --- | --- |
| the fight, two runs each | 8, 9 and 8, 9 | 8, 26 and 8, 7 |
| `boss`, one each | 10, 10 | 18, 13 |

No value was better, and the change was taken out. The GPU is what holds these pictures up. It is
done with the top picture 8 to 15 ms after the swap (the median of each 1000 pictures), 10 to 18 ms
at the 95th percentile. From second 30 on, the smaller margin kept 153 pictures at the refresh they
were due at. The GPU was done before that vblank with 104 of them, and 3 of those came late; with the
other 49 it was not, and 34 came late. In the fight's 3559 the GPU needs 14 to 15 ms after the swap, and the swap
came 4.5 ms before the vblank. The light frames (4233, 4298) are shown in time with a smaller
margin, but the cadence then stays close to the vblank and a later picture misses instead.

So a smaller margin is no way out. What put the cadence so close to the margin was the load pause
before the burst: "The cadence over a load pause".

### The GPU's work submitted earlier

The renderer lists a top screen's draws and makes their GL calls at the transfer, so the GPU starts
late. On 2026-12-18 and 2026-12-19 the list was instead issued every N draws with a `glFlush`.

In short runs of the fight (105 s, one each) the GPU was done 7.2 ms after the swap with N = 32 instead of
10.3 (the median of the first 1000 pictures), and the render thread's draw stage rose from 3.08 to
3.72 ms a frame, with N = 16 to 4.38. The late top pictures stayed: 8 and 8 without, 9, 7 and 10 with
N = 64, 32 and 16.

The long runs, all with the cadence kept over load pauses:

| | at the transfer | every 32 draws |
| --- | --- | --- |
| the fight, three runs each: late top pictures (by 2 or more refreshes) | 2 (0), 3 (0), 2 (0) | 36 (0), 40 (0), 66 (1) |
| draw stage, mean a frame | 4.23-4.35 ms | 6.29-6.45 ms |
| silence, output frames | 0, 0, 0 | 13187, 17380, 39940 |
| `boss`, one each: late top pictures | 6 (1) | 15 (1) |

Shorter lists join fewer draws: the instances of a run took 78282 and 78390 calls (two of the runs read)
instead of 37292, and a GL draw took 49 and 51 us instead of 34. Most of the late pictures are in the
seconds with the most draws, the lightning; at its start (second 208) the draw stage took 795 ms
instead of 412. The pictures are not the same either: 372 of the recording's 18001
frames differ from today's. Taken out.

### The performance hint

Android's `APerformanceHint` can tell the system how much work a thread has, so that the
governor lowers the clocks. We tried it for battery life, not for speed. The session was created
and accepted on the RG DS, with 3311-3313 reports a run. The CPU stayed 100 % of the time at
1992 MHz and the GPU at 800 MHz, with and without it (2026-12-09). The device's governor holds the
top clock while the game runs. We killed the change.

### Levers without a named cause

During the gate work we screened five changes of the render thread in a row, each without a
named cause in the late pictures. None moved the share. The lesson is rule 7 above: split the
failures by where they sit first.

## Heat, power and battery

The device's CPU governor is `performance`: all four cores stay at 1992 MHz at rest and under
the game. The GPU stays at 800 MHz. The SoC's first passive trip point is 75.0 °C; the GPU
sensor has only a critical trip at 115.0 °C.

| Run | Max temperature | Throttled |
| --- | --- | --- |
| 20 minutes, title, 1x (2026-12-02) | GPU 63.9 °C, SoC 65.0 °C | no, Thermal Status 0 |
| Ganondorf fight, 2x, 3 runs (2026-12-08) | GPU 67.5-68.1 °C | no |

A scene at the default drew about 2.8-3.2 W on average from the battery (2026-12-08 and
2026-12-09). On the
PC's USB port the device still discharged, about 0.7 A during a scene. For long series of runs
we use a wall charger and adb over WLAN.

### The RG DS Plus

The numbers above are the RG DS's. BananaOS on the Plus has two thermal zones, `cpu-thermal`
and `gpu-thermal`, both `step_wise` with trip points at 70, 75 and 95 °C (read from
`/sys/class/thermal` on 2026-12-14). At 70 °C it lowers the CPU's clock from 1992 MHz in steps;
we saw 1800, 1608, 1416 and 1104 MHz. The GPU stayed at 800 MHz. The device cooled from 70 to
49 °C in about two minutes after a run.

The replay of the fight against Ganondorf (300 s, 2x) ends at 66-70 °C, so it sits at the trip
point. `play.sh replay` logs the temperature and the clock every 10 seconds in `mem.txt`. Of
twelve replays in the night of 2026-12-14 with nothing else measuring, eight kept 1992 MHz in
at least six of the seven samples of seconds 225-300, and four were throttled in six or seven of them, down
to a mean of 1509-1690 MHz. Two of the four started without a pause to cool; the other two
started at 54 °C. [Audio](07-audio.md) has what throttling costs the sound.

The acceptance chain of 2026-12-15 (26.6 minutes of `kokiri`, `hyrule` and `boss` twice, on the
charger) rose from 55.0 to at most 64.4 °C and was never throttled. The same chain on battery rose
from 45.6 to 63.9 °C, at 20.9 °C in the room.

A player reaches the fight against Ganondorf after a long session, not from a start at 55 °C,
and the chain does not hold that fight. So on 2026-12-18 the fight's replay ran four times without
a pause, 20.4 minutes, with nothing else measuring: the build with several held draws, on the
charger with the battery full, the first start at 50 °C; nobody read the room's temperature. The CPU
sensor's highest value in the four replays was 66.9, 67.5, 68.8 and 68.8 °C, the GPU sensor's at
most 67.5 °C. Nothing was throttled, no replay had silence, and each had 7 or 8 top pictures a
refresh late. So twenty minutes of the heaviest scene we have end 1.2 °C under the first trip
point. A warmer room than that night's would reach it. What a real session of hours does is still
not measured; this is the worst case we can replay.

**When it throttles all the same.** The thermal steps cap the CPU's clock. The same replay with
the clock capped by hand from its start (`scaling_max_freq`; BananaOS puts it back when the game
ends), one run each, the path before (`--lever 120`) against several held draws (2026-12-18):

| Cap | Path | Silence in the 270 s | Top pictures late (by 2 or more) | Fewest guest VBlanks in a second |
| --- | --- | --- | --- | --- |
| 1416 MHz | one held draw | 1.09 s (0.40 %) | 100 (1) | 51.1 |
| 1416 MHz | several | none | 23 (1) | 57.8 |
| 1104 MHz | one held draw | 5.42 s (2.01 %) | 385 (21) | 43.4 |
| 1104 MHz | several | 1.49 s (0.55 %) | 125 (4) | 48.8 |

1416 MHz is the third step down. The game now keeps its sound there; at 1104 MHz it does not.

**The GPU's clock on demand: dropped.** BananaOS gives the shelf the profile `performance`, the
CPU at 1992 MHz and the GPU at 800 MHz, both fixed. The GPU's jobs take under half of a second
("The lightning on the RG DS Plus"), so we tried its profile `superdrastic` for the same chain: the
CPU fixed, the GPU `simple_ondemand` (`banana-perf superdrastic` a few seconds after each start; the
menu sets its own profile again when the game ends). The governor held 800 MHz most of the time,
about 760 MHz on average over the samples of `mem.txt`. The CPU
sensor's highest value in the four replays was 67.5, 68.1, 66.2 and 65.0 °C, which is no clear
gain: the room may have cooled over the 45 minutes. The pictures were worse: 13, 10, 12 and 14 late
in a replay, 3 or 4 of them by 2 or more refreshes, against 7 or 8 and none. The profile stays.

The battery is 4247 mAh (`charge_full_design`). In the chain on battery the game drew 3.55 W on
average, 815-892 mA a replay (2026-12-15, brightness 499 of 1666, WLAN on for SSH). `current_avg`
is in µA and negative while the battery discharges: `charge_now` fell by 389 mAh over the chain,
which is the same current. The played run of the same day had both panels at full brightness
(1666) and drew 5.46 W on average, 89 to 70 % in 34 minutes: about 3 hours from a full battery.

**Measuring heats the device.** Panfrost's job times (`profiling` in the GPU's sysfs folder,
read from each DRM client's fdinfo once a second over SSH) throttled the CPU in most runs:
of fifteen replays with it on, thirteen were throttled in at least four of the seven samples.
Its job times also count the time a job waits, so their sum per second is no measure of how
busy the GPU is. For a number that is to stand for the player's device, run the replay plain
and read `mem.txt` for the clock; switch `profiling` back to 0 after a run that used it.

## Sources

- `docs/device-rgds.md`: governor, frequencies, thermal trip points
- `tools/device-measure.sh`: the measured device run
- `tools/perf-attribute.py`: the `perf: LOAD`, `perf: SLOW` and `perf: END` lines, silence and underrun counts
- `runtime/pica/replay/pipeline.h`, `runtime/pica/replay/shaderlist.h`: repeats, held draws, the program list linked before play
