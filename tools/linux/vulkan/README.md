# RG DS Plus Vulkan experiment

For the design and a reproducible testing sequence, start with
[Vulkan on a small Linux handheld](../../../docs/architecture/12-vulkan.md).
This file is the experiment log. Earlier trials use different worker counts,
shader specializations and recording-specific resource lists.

| Task | Where to start |
| --- | --- |
| Build a player | [Free play](#free-play-on-the-plus) and [ROM catalogue](#rom-recipe-experiment-on-the-plus-2026-12-22) |
| Compare cold and warm starts | [Retained configuration and eight replays](#shorter-cold-preparation-on-the-plus) |
| Check a new driver | [Synthetic panels](#rg-ds-plus-panel-experiment) and [indexed draws](#indexed-draw-diagnosis-on-the-plus-2026-12-21) |
| Trace a shared image | [DMA-BUF handoff](#dma-buf-handoff-on-the-plus) and [direct rendering](#rendering-directly-to-the-shared-images-on-the-plus-2026-12-21) |
| Diagnose a missed refresh | [Recording ahead](#recording-while-the-gpu-runs-on-the-plus), [audio reserve](#pacing-the-guest-renderer-and-audio-on-the-plus) and [guest work](#guest-work-before-the-next-dsp-write-on-the-plus) |

The current performance target is 98–99% of 60 FPS on average
(58.8–59.4 upper FPS) in the full recorded Ganondorf encounter.
The two list trials in [the full comparison](#full-encounter-with-the-same-build)
delivered 59.89 and 59.88 FPS with no logged audio loss. This meets
the target for this recording. The worst seconds had 54 and 52 new
pictures. Both screens use Vulkan for rendering and transfers, with
GLES for the final scale and blit. The fixed benchmark's catalogue only covers the
recording. The separate free play build below starts with empty
resource tables and has its own performance characteristics.

## Free play on the Plus

The [regular Linux build](../../../docs/toolchain.md#linux-on-the-rg-ds-plus)
now ships Vulkan for the USA build. It [prepares the material catalogue](#release-preparation-on-the-plus)
on the handheld. Use the usual CCI entry. The separate
`Okarina-Vulkan` launcher below keeps its own save directory and
starts from boot with live controls, both panels at 2x, the normal
menu and ALSA. It requests adaptive 60 FPS. Hold HOME for 1.5 s to
return to BananaOS. Both launchers support menu slots and quick states.
See [Vulkan panels](../../../docs/savestate.md#vulkan-panels-on-the-rg-ds-plus).

This experiment needs the installed USA Rev 1 game, one CCI on the
shelf and a working private PanVK directory for this BananaOS build.
Keep the system libraries unchanged. From the repository root, set
CC, CXX and GAME_LDFLAGS for the Linux ARM64 target as for the fixed
player. Add glslang development files and SPIRV-Tools to the target
sysroot (tested with Debian arm64 glslang 15.1.0 and glibc 2.41).
The host needs glslangValidator and the guest's Android NDK.

```sh
BOSS_GAME=1 sh tools/build-guest.sh build/vk/play
PLUS_VULKAN=1 TUNE_PLUS=1 bash tools/linux/vulkan/game-build.sh
sh tools/linux/vulkan/install-play.sh /path/to/private-panvk
```

Omit the final argument to reuse the private library directory on
the device from the earlier Vulkan trials. The installer copies the
game's save and settings on first installation. Subsequent installs
preserve the independent copy. No saves are synced back. The root
is `/data/okarina/replay/vulkan-play`. The launcher keeps the two
latest logs in `player/app.log` and `player/previous.log`. Automated
launches use `play.sh --test` with a separate `test/` files directory.

See [cache controls](#cache-controls) for the snapshot identity and worker
settings. The commands above build without a list. For embedded fragment
stages and four-worker preparation use the [ROM build](#rom-recipe-experiment-on-the-plus-2026-12-22).

The live renderer translates each new pair from guest state, compiles
missing stages to SPIR-V on the Plus and builds missing pipelines on demand.
Texture writes invalidate decoded mip chains. When a cache fills, the
renderer drains outstanding work before recycling the storage and any
recorded bindings. The title uses multiple transfers per record,
cropped outputs, smaller viewports and constant blend factors. Each
display address retains its own crop until the next transfer to it.
The final rotation, scale and overlays use GLES. PanVK warns that
this driver is non-conformant. New shader combinations can stall the
first visit and cause audible gaps. [GX TextureCopy](#gx-4-colour-readback-on-the-plus)
resolves pending and retained colour bytes on demand. The final
`Vulkan: colour reads` line counts private pass renders and panel reads
separately. Run `sh tests/run.sh tools` for the synthetic byte checks.
Depth and general attachment sampling remain open.

### Release preparation on the Plus

On 2026-12-23 the regular package started generating jobs from the player's
own files. The [device path](../../../docs/architecture/12-vulkan.md#preparation-in-the-linux-package)
uses the same ranking as the offline generator. The USA ROM check
`tests/rom/checks/vulkan-catalog.sh` compares every ordered pipeline key.
The release embeds neither the catalogue nor game-specific SPIR-V.

On the Plus, unpack each package in a fresh replay directory, import the
same USA Rev 1 image, copy the initial save and play.input from
`20261213-165552-kokiri` and launch through BananaOS. Use
`--input play.input --frames 1800 --profile 1 --measure 60`. Leave
settings at default for 30 FPS. Use `fps=60` in the isolated settings
for the adaptive runs. The cold runs each started without vulkan.bin or
a Mesa cache in their files directory. The warm run reused both. The
preparation timer excludes import. The maximum is from MEASURE interval
and includes transitions. Silence counts samples inserted at 48 kHz.

| Package and cache | Preparation | Longest interval | Underruns | Silence | Guest timeouts |
| --- | ---: | ---: | ---: | ---: | ---: |
| 8e812d9, 30 cold | none | 4197.5 ms | 1208 | 11993.5 ms | 6 |
| Prepared, 30 cold | 176.076 s | 172.5 ms | 4 | 38.4 ms | 0 |
| Prepared, 30 warm | 5.152 s | 132.7 ms | 0 | 0 | 0 |
| Prepared, adaptive 60 cold | 181.123 s | 125.0 ms | 0 | 0 | 0 |
| 8e812d9, adaptive 60 cold | none | 4301.5 ms | 1212 | 12053.5 ms | 6 |

The rows give run order. All prepared runs used the same executable.
At adaptive 60 the mean in MEASURE interval went from 42.07 to 58.46 FPS.
Both runs delivered 6136 audio blocks. With preparation the upper
pictures at 50 and 968 were five and three refreshes late respectively.

At 30 FPS the cold player saved 1,074 stages before play. It learned
23 pipelines by exit. On restart 21 promoted transient jobs and two
added new jobs. The four underruns all occurred in the window containing
guest frame 945. The guest published that frame late. Its top picture
was seven refreshes late, with 1.8 ms parse and 0.3 ms draw. The same
delay did not recur on the warm run. Frame 50 was still three refreshes
late on both runs. These short tests cover startup and the first menus.

### Full release replays with one cache

On 2026-12-23 the Plus ran the packaged player from the tree committed
as 649e12e (package 2e159aea8345). Each row started at boot with its
own recording and initial save. Only Kokiri started without the Mesa
cache and vulkan.bin. Every subsequent row used the accumulated caches
in the order shown. Keep this distinction when comparing the earlier
independent seeds. The player ran through BananaOS at 2× with fps=60,
VK_PLAY_TRACE=1, --profile 1 --profile-off 15 --measure 2600 and the
last frame index set to the recording's frame count minus one.
Local logs and CSV files are under build/plus-runs/vkref649.

Rates use the first and last KMS flip per panel, including transitions.
Long intervals exceed 50.5 ms. Silence counts inserted samples at
48 kHz. Available memory and thermal zone 0 were sampled about once a
second, including preparation.

| Input | Records | Prep s | FPS top / bottom | Long top / bottom | Max top ms | Silence ms | Min available MiB | Peak °C |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Kokiri | 20172 | 179.62 | 59.291 / 29.876 | 23 / 23 | 316.68 | 376.85 | 326.2 | 66.88 |
| Hyrule | 14103 | 7.41 | 59.156 / 29.880 | 20 / 19 | 133.34 | 39.88 | 426.4 | 61.11 |
| Ganondorf | 13184 | 5.06 | 57.303 / 29.822 | 24 / 24 | 133.34 | 0 | 387.1 | 63.33 |
| Menu and songs | 21591 | 5.05 | 57.152 / 29.894 | 25 / 26 | 133.34 | 0 | 408.1 | 65.00 |
| 20261222-020004 | 15392 | 5.17 | 56.138 / 29.828 | 31 / 33 | 116.72 | 0 | 423.7 | 66.88 |
| 20261221-232353 | 14956 | 5.19 | 57.378 / 29.843 | 26 / 28 | 116.68 | 0 | 421.2 | 66.25 |
| 20261221-232821 | 16907 | 5.15 | 55.358 / 29.856 | 27 / 28 | 116.69 | 0 | 424.9 | 67.50 |
| Boss Rush | 123399 | 5.07 | 58.847 / 29.935 | 65 / 67 | 166.72 | 10.40 | 409.7 | 68.75 |
| Ending | 117590 | 5.07 | 58.559 / 29.872 | 144 / 138 | 950.04 | 1564.42 | 365.0 | 69.38 |

All 357294 records completed. Every run ended with END ok, zero guest
and app queue timeouts, zero audio timeouts, no dropped audio blocks
and no ALSA xruns. No sample showed cooling_device0 active. The upper
rate over 5955.87 seconds of flip intervals was 58.287 FPS. These logs
do not establish visual correctness or cover a cold start on every route.

- Kokiri inserted silence in three windows. Records 2901–2949 included a
  231.7 ms pipeline call and 150.5 ms of silence. Records 4585–4638 had
  148.0 ms of silence with no pipeline creation. Hyrule's loss was at
  790–850. The first eight runs had no live shader stage miss.
- Ganondorf recorded 404 steps behind and 375 low audio signals without
  CPU or queue pressure. The 232821 recording had 1097 and 1006. Check
  the adaptive decisions separately from shader coverage.
- The ending logged 494 prefix reads. The windows overlapping the sepia
  sequence (90732–91723) contained 707.75 ms of silence without a pipeline
  build. The two windows at 100633–100741 contained 831.54 ms. The sole
  live stage miss took 576.06 ms to compile followed by 6.55 ms of SPIR-V
  generation and 375.27 ms of pipeline creation. The remaining 25.13 ms
  of silence fell in 77970–78028.
- The final snapshot held 250 learned variants. 245 were transient
  catalogue jobs. Four used known shaders and unpredicted fixed states
  or layouts. The remaining fragment source matched the previous ending
  snapshot byte for byte. It differs from catalogue key 76ddc33f74bb651f
  by inversion of the RGB operand of texture 0. Check that variant on
  a fresh cache before attributing the entire stall to compilation.

### Adaptive poses and audio reserve

On 2026-12-23 the Plus restored the guest, renderer, save and recorded
input of 20261221-232821 at 11601. End at 13600, with the same 2× player
and KMS trace as above. Local evidence is in build/plus-runs/pace649.
Count completed flips after restore. The END counters include the
records before the restore.

Increasing the fill target alone did not help. At 22, 24 and 26 blocks,
then in reverse order, upper FPS averaged 51.83, 51.20 and 51.34 per
setting. No run inserted silence. Moving the publication threshold from
14 to 18 gave 51.20 FPS. The rolling budget and guarded nine-block
minimum gave 51.47 and 51.05. Keep the 22-block target, 40 ms ALSA buffer
and 14-block publication threshold.

In a second experiment, vary only the minimum reserve for an optional
pose. Use a diagnostic guest retaining STEP samples until exit. Run
11, 14, 16, 16, 14 and 11 in that order. FPS and longest upper interval
cover the whole continuation. Sample unread blocks before each decision
from 11901 onwards, 850 samples per trial after five seconds of recovery.
Count all decisions, including those with a full queue.

| Minimum | Upper FPS | Longest ms | Mean unread | Fifth percentile | Below 11 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 11 | 51.44 / 51.98 | 66.7 / 50.0 | 11.30 / 11.48 | 8 / 8 | 253 / 232 |
| 14 | 51.53 / 50.60 | 50.0 / 33.5 | 14.40 / 14.15 | 12 / 11 | 7 / 8 |
| 16 | 51.91 / 51.91 | 33.5 / 33.4 | 16.36 / 16.39 | 14 / 14 | 1 / 1 |

No trial inserted silence or logged an xrun or queue timeout. At 16
blocks the fifth percentile gained about 29 ms of audio. The reserve
can absorb a longer delay before the next DSP write. The short trials
do not establish a sustained FPS gain or measure speaker latency.

### Kokiri layout variants

Match the learned state, shader pair and vertex layout against the
ordered catalogue. The old snapshot learned 15 jobs with another layout
already resident, including four in Kokiri. The 231.7 ms call near 2948
was job 1360, the unpacked partner of job 480 (zero based). Keep both
when the second job already has a slot. The cold run kpair kept 884
handles in 642 slots and warmed 2760 transient jobs. Preparation took
185.50 s against 179.62 s. Minimum available RAM was 336.9 MiB against
326.2 MiB. These are single runs with different system cache histories.

With just that change, the full cold replay learned 38 variants instead
of 42. None was the other layout of a resident state. The longest upper
interval fell from 316.7 to 116.7 ms and inserted silence from 376.85 ms
to zero. Upper FPS stayed at 59.29 with 23 intervals above 50.5 ms.
The app interval around 2948 fell from 326.3 to 86.1 ms. The windows
near 945 and 4641 also improved without a comparable pipeline call.
Only the shader caches were reset. File cache effects remain possible.

The warm trace showed another cost at 4641. The guest had published
the record 0.06 ms before the app received it. Parsing took 7.2 ms
and drawing 59.5 ms. There were 29 texture decodes, 16 uploads and
no pipeline creation between receipt and display. A growing vector
could copy all prior texture pixels on that path. Reserve the existing
64 MiB limit as address space before the first insert. This leaves
the eviction threshold and byte comparisons unchanged.

Replay from boot to 4920 with --profile-off 5 to keep LATE timings.
With warm shader caches, the draw time at 4641 fell from 64.5 ms
(kctl) to 24.3 ms (pctl), and receipt to display from 77.7 to 45.6 ms.
Draw times at 50, 968 and 2948 went from 57.8, 35.9 and 40.0 ms to
52.3, 35.2 and 39.0 ms. The full cold pfull run with the original
eleven-block guard took 26.3 ms to draw at 4641. It reached 59.48 upper
FPS with 19 long upper intervals and no inserted silence. The first
scene still had a 133.3 ms gap.

### Combined Plus check

The Vulkan binaries in local package 36d8e5a901cd ran in an isolated
replay folder with the same tracing flags as 649e12e. Start empty at
Kokiri and share caches down the table. The other routes started with
different learned sets than in the nine-route run. Each row covers
one complete replay. Small differences in rates can be run variation.

| Route | Prep s | Upper FPS before / after | Lower FPS | Long upper before / after | Max upper ms before / after | Silence ms before / after |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Kokiri | 187.70 | 59.291 / 59.412 | 29.900 | 23 / 22 | 316.68 / 166.67 | 376.85 / 26.19 |
| 20261221-232821 | 5.11 | 55.358 / 55.149 | 29.871 | 27 / 27 | 116.69 / 116.76 | 0 / 0 |
| Ganondorf | 6.00 | 57.303 / 57.608 | 29.835 | 24 / 27 | 133.34 / 116.69 | 0 / 0 |

All three completed without queue or audio timeouts, dropped blocks
or ALSA xruns. The original three Kokiri windows now had zero inserted
silence and app intervals of 89.4, 96.7 and 84.4 ms. The three
underruns were at 19658–19715. Two consecutive fence samples were
165.2 ms apart and took under 0.03 ms each. No pipeline was built
there. The gap between samples alone does not identify the cause.

A full warm repeat with --profile-off 5 reached 59.392 upper FPS with
23 long intervals, a 116.7 ms maximum and no inserted silence. The
19656–19715 window still had a 110.1 ms app interval. Both panels
missed the requested refresh despite timely queueing. The LATE trace
classified upper frame 19674 (five refreshes late) and lower frame
19673 (six late) as flip delays. Upper parse and draw took 5.03 and
0.87 ms. Check submission fences, KMS commit and event times together
before assigning the delay to the GPU or display driver.

### Kokiri at the save

On 2026-12-23 the Plus reproduced the pause with the combined player
(`496f1d8`) and `VK_PLAY_TRACE=1`. Restore [a Vulkan state](../../../docs/savestate.md#replaying-recorded-input-from-a-savestate-on-the-plus)
at 19120 of `20261213-165552-kokiri` and run through 20171. The guest
opens save01.bin at 19675, about nine seconds after restore. Keep
Vulkan 2×, adaptive 60 FPS, the 22-block target and 16-block minimum,
`--profile 1 --profile-off 5 --measure 2600` and a fresh copy of the
state's save files per trial. Local evidence is in `build/plus-runs/flip19674`.

The diagnostic build buffered additional timestamps in memory until
exit. In `ram2` the previous upper flip (ID 531) reached the handler
0.059 ms after its KMS timestamp. The handler then spent **91.133 ms**
in the synchronous write of that flip's trace line while holding the
lock for both panels. The surrounding Vulkan fence waits took 0.025
and 0.020 ms. The next two pictures were already waiting in the app.
Times below are monotonic milliseconds relative to flip 531.

| Panel and queued ID | Ready | Submit due | Page flip call | KMS timestamp | Handler entry |
| --- | ---: | ---: | ---: | ---: | ---: |
| Upper 532 | −7.604 | 8.328 | 91.232–91.322 | 100.018 | 100.179 |
| Lower 274 | −6.963 | 21.138 | 91.329–91.350 | 96.134 | 96.182 |

Both submissions missed their deadlines before entering the driver.
The app now queues `VK_FLIP` and live `VK_COST` lines in the existing
log ring. The preparation workers still write directly before the
preparation marker. The trace format, rendering, KMS scheduling and
audio settings are unchanged. Without tracing the original player
had a 17.0 ms maximum app interval at the save in `plain1`.

The table gives whole short replay rates and counts of intervals
over 50.5 ms, then the worst KMS intervals and inserted silence in
the second containing 19674. Each pair is upper / lower. The first
row reproduced the fault before the A, B, B, A comparison.

| Run | Trace writer | FPS | Long intervals | Save max ms | Silence ms |
| --- | --- | ---: | ---: | ---: | ---: |
| baseline | caller | 57.722 / 29.686 | 3 / 3 | 200.01 / 200.01 | 81.56 |
| a1 | caller | 58.796 / 29.828 | 2 / 2 | 16.74 / 33.43 | 0 |
| b1 | log thread | 58.910 / 29.856 | 2 / 2 | 16.72 / 33.40 | 0 |
| b2 | log thread | 58.854 / 29.856 | 2 / 2 | 16.74 / 33.40 | 0 |
| a2 | caller | 57.833 / 29.714 | 3 / 3 | 166.69 / 183.34 | 66.23 |

The one-second windows began at 19667–19669 and ended at 19722–19729.
Both following seconds stayed below 17 ms upper and 34 ms lower in
all five runs. The other two long intervals on each panel fell in
second six, before the save. Each binary restored its own warmed
snapshot (72 learned pipelines in A, 11 in B) with a shared warm
Mesa cache. Neither built a pipeline during these short replays.
The CPU limit stayed at 1992 MHz, peak temperature was 57.22 °C and
neither cooling device activated. All 1052 records ran in each trial
with consecutive flip IDs, no log drops, queue timeouts or ALSA xruns.

For confirmation, compare `pace649/finalk` with `flip19674/fullcold`
from boot, both caches empty, `--profile-off 15` and tracing on. Each
processed 20172 records and built 38 pipelines during play, none in
the save window. The windows cover 19658–19715 and 19666–19727.

| Cold run | FPS | Long intervals | Route max ms | Save max ms | Silence ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Caller | 59.412 / 29.900 | 22 / 23 | 166.674 / 183.315 | 166.674 / 183.315 | 26.19 |
| Log thread | 59.392 / 29.906 | 22 / 25 | 116.645 / 116.687 | 16.705 / 33.373 | 0 |

The save window now had 60 upper and 30 lower pictures on time.
The new run had one more long lower interval in each cluster near
11195, 19055 and 19424, and one more upper interval near 19424.
One cold run per build cannot establish a change in overall rate or
in those clusters. In `fullcold` the CPU throttled during the 180.17 s
preparation and returned to a 1992 MHz limit before play. The earlier
run has no matching temperature log. Neither run lost trace lines,
timed out, dropped audio blocks or reported an ALSA xrun.

### Savestates on the Plus, 2026-12-23

Replay `20261213-165552-kokiri` with `VK_CHECK_IMAGES=1`, no guest
profiling, and use the stick-click chords to save and rewind. This
diagnostic reads and hashes both selected images before presentation on
every record. It makes realtime audio and timing comparisons invalid.

| Setting | Repeated guest frames | Upper hashes equal | Lower hashes equal |
| --- | --- | ---: | ---: |
| 30 FPS, lever 56 | 268–468 | 201/201 | 201/201 |
| Adaptive 60 FPS, lever 1080 | 269–458 | 183/190 | 190/190 |
| All eligible intermediate poses, lever 1080 | 266–430 | 163/165 | 165/165 |

At adaptive 60 the upper hashes differed at 273–279. The first four
and every frame from 280 matched. With 90 ones in `BOSS_PATTERN`,
the first restored picture matched, 267 repeated 266 and 268 showed
the original 267. Every frame from 269 matched. A fresh guest starts
without the previous camera and model history. `interp_begin` in
`runtime/hle/interp.cpp` needs a previous camera to blend a pose even
when the pattern asks for one. The adaptive path also depends on live
queue and sound levels. Compare at 30 FPS to exclude these decisions.

With hashing off, the packaged player saved at 514 and refused a copy
missing the last 200 bytes of renderer.bin. It continued and loaded the
intact state twice. After the second load, 5069 of 5069 audio blocks
reached the sink with zero underruns through frame 2000. The initial
cold run logged 304 underruns. The title menu saved slot 1 with a
480×360 preview at 174 and loaded it from 1085. A fresh process also
opened that slot. A GLES quick state saved at 262 loaded into Vulkan
and reached 1050 with zero underruns. Use a state saved without a script
for a standalone launch. A scripted state can require its input anchors.

Two starts of the final Linux package in the isolated test directory
loaded slot 1 at 174 and ended at 720. Both delivered 1861/1861 audio
blocks. The first learned 30 shaders and logged 107 underruns (50719
silent frames). The repeat with the same cache logged zero underruns.

### GX 4 colour readback on the Plus

The unchanged Free Play binary at 9d26d56 stopped at record 90765 of
`20261219-154903-card-played` with `GX TextureCopy reading a pending
Vulkan colour attachment`. At frame 91200 the guest capture from boot
shows source 0x182447C0, destination 0x183E3300, 0xBB800 bytes,
dimensions 0x3C0 and 0x004003C0, flags 0xC. The 480×400 copy starts
112 rows into a 512×512 RGBA8 texture at 0x183AB300. The next draw
uses that texture and a 480×400 viewport. DisplayTransfer then selects
the output. Applying a panel crop to the copy would discard guest pixels.

**Synthetic checks.** The host fixture checks Morton order, row reversal,
centre samples, alpha, partial reads, unequal gaps, split ranges and the
decoded texture against `pica::texture_decode`. A separate instrumented
721-record Kokiri boot on PanVK forced a partial read and a repeat just
before DisplayTransfer. It then forced a second resolution via the
completed direct panel and compared the full tiled bytes. All 60 pairs
matched (30 lower, 28 upper and two cropped upper, 32,256,000 bytes).
These probes are artificial. They are excluded from the timings.

**Ending diagnostics.** Both candidates reached END ok with 117590
records from boot, using the corresponding Kokiri caches and
`--shot 91200`. The first read the coherent upload mapping. The second
uses a dedicated host-cached mapping, processes rows in eight-pixel
groups and rejects changed texture centres before the full comparison.
The two screenshots were byte-identical on both panels between builds.
The first run logged 466 prefix reads, the second 495. Neither needed a
retained panel read. These counts describe the actual rendering work
in each run. They are not counts of unique guest animation steps.

For complete one-second WINDOW entries inside 90766–91690, the mean
guest VBlank rate went from 30.91 (28 windows, 14.023 s silence) to
56.33 (16 windows, 0.938 s silence). Both include screenshot stalls.
The optimized run still underruns away from the shot. Later, around
frame 100678, both runs recorded one guest timeout. The second logged
a stage miss, 103.6 and 641.3 ms of compilation, 41.1 ms of SPIR-V
work and a 422.4 ms pipeline in that interval. Treat this separately
from the colour reads.

**Timing without screenshots.** Same eight inputs and saves as the
static Free Play build, PanVK, 2×, ALSA, four workers and
`VK_PLAY_TRACE=1`. Each replay ran from boot. Kokiri and Boss Rush
started empty. Ganondorf inherited a copy of Boss Rush's caches and
the others copies of Kokiri's. Boss Rush used `--frames 123398
--profile 1 --profile-off 15 --measure 2600`. Entries are reference
to candidate. Long intervals exceed 50.5 ms, upper/lower.

| Route | Records | Upper FPS | Lower FPS | Long intervals | Candidate silence (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Kokiri | 20172 | 59.475 → 59.439 | 29.907 → 29.903 | 21/20 → 23/22 | 42.125 |
| Boss Rush | 123399 | 58.787 → 58.685 | 29.932 → 29.935 | 70/70 → 66/67 | 72.146 |
| Hyrule | 14103 | 59.079 → 58.969 | 29.884 → 29.878 | 19/18 → 20/20 | 69.250 |
| Ganondorf | 13184 | 57.304 → 57.695 | 29.817 → 29.824 | 29/24 → 26/24 | 0 |
| Menu/songs | 21591 | 57.135 → 57.119 | 29.884 → 29.874 | 30/30 → 32/31 | 17.312 |
| First | 15392 | 56.438 → 55.677 | 29.834 → 29.804 | 34/31 → 31/32 | 181.021 |
| Old 1 | 14956 | 57.603 → 57.434 | 29.849 → 29.837 | 28/27 → 27/30 | 0 |
| Old 2 | 16907 | 55.788 → 55.951 | 29.845 → 29.841 | 30/33 → 35/33 | 0 |

All 239704 records completed with zero timeouts, colour reads or live
stage misses. The eight saved shader payloads matched after the 68-byte
headers. Both builds created 367 pipelines live (716.0 → 815.5 ms total,
7.673 → 125.495 ms worst). The longest pipeline was in Boss Rush at
100507–100563. The longest panel interval was 300 ms in First. Audio
went from 33 underruns (185.792 ms, all Boss Rush) to 46 (381.854 ms).
Minimum available memory went from 320704 to 311952 KiB, peak zone 0
from 71.1 to 72.2 °C. Warm preparation took 3.314–3.335 s, Boss Rush
161.697 s cold. Kokiri's 224.494 s preparation overlapped deletion
of previous test files on the same storage.

**Repeat runs.** Kokiri cold without concurrent file removal prepared in
164.032 s, then ran at 59.418/29.900 FPS with 94.729 ms silence near
the start, at different frames from the first run. Boss Rush prepared in
162.355 s and reached 58.890/29.935 FPS with 34.229 ms silence. Its
slowest live pipeline took 3.988 ms. First reached 55.912/29.837 FPS
with no silence and maxima of 116.67/133.36 ms. The 300 ms interval
and the 125 ms pipeline did not recur. All three finished with matching
shader payloads, zero reads, stage misses and timeouts. The figures
support similar throughput. They do not establish equal audio continuity.

**Bytes and displayed pixels.** A separate diagnostic build saved the
tiled source and output immediately after GX 4 at 91199 and 91200.
For the GLES control it forced the existing CPU path by syncing the
source first. On each Plus run all 768000 source bytes matched the
copied payload. All 50176 bytes between rows matched across backends.
In each frame, of the 768000 source bytes compared between Vulkan and
GLES on the Plus, 9966 differed by one (including five alpha values).
Only one pixel had a larger difference (RGB deltas 50, 50 and 55).
These differences already exist before the copy.

A host GLES replay from boot and a forced CPU copy from the host GLES
renderer state saved after 91180 produced identical upper images at
91200. Replaying records 91181–91204 from that state on the Plus with
standalone Panfrost GLES and sampling the 800×480 and 640×480 images
nearest to 1024×768 gave the same framing as Vulkan. At 91200 the lower
panel matched exactly. On the upper panel 152 of 786432 pixels differed
by more than two RGB levels, maximum 51, mean absolute channel error
0.0304 on a 0–255 scale.

The in-player GLES control from boot with both DUAL_SCREEN and
DIRECT_PANEL unset showed a different framing, close to the lower half
stretched vertically. It read all 91701 records but reported END FAIL
with two guest timeouts in the first ten seconds. The 91206-record GLES
byte probe finished END ok and reproduced that framing even with the
CPU copy. The discrepancy remains open downstream of the source read.
Do not infer a Vulkan crop from this control. No Vulkan route used a
renderer state.

### Pipeline preparation on the Plus, 2026-12-22

These are **boot samples**, not sustained gameplay or boss fight results.
Use recording `20261221-232353` from its original save in a new test
directory per run. Stop with `--frames 720` (721 guest records including
frame zero). The input file alone does not stop the player at its last
recorded frame. Keep the BananaOS clock profile, private PanVK libraries,
audio and interpolation settings fixed. For the warm control copy only
the cold run's `test/mesa-cache` before launch. The app sets this path
unless MESA_SHADER_CACHE_DIR is already set.

| Start | Pipeline creation, total ms | Silence at 48 kHz | Underruns | Top / bottom flips per second | Longest top gap |
| --- | ---: | ---: | ---: | ---: | ---: |
| Empty Mesa cache | 17864 | 18.81 s | 1894 | 20.87 / 11.69 | 5117 ms |
| Copied Mesa cache | 62 | 1.89 s | 193 | 46.55 / 26.10 | 900 ms |
| Empty Mesa and explicit empty VkPipelineCache | 17874 | 18.83 s | 1895 | 20.89 / 11.68 | 5133 ms |
| Empty Mesa, prepare before play (prototype) | 17603 | 0 s | 0 | 55.89 / 29.03 | 117 ms |

One run per row. The prototype spent 19.21 s preparing 72 states
(77 layout variants) **before** play. The rate is (completed flips - 1)
divided by elapsed time between first and last valid KMS events on each
panel. It excludes preparation and includes title transitions. A flip
can show an interpolated picture. This trace does not classify the
pictures by origin. Trace logging itself can affect pacing.

The first two runs each created 78 pipelines including the transfer
pipeline. Both had 49 new shader stages and 63 stage hits. Cold / warm
wall time in ms was 5 / 5 for source generation, 2 / 2 for conversion,
1095 / 1104 for glslang including initialization, 408 / 415 for SPIR-V,
26 / 23 for module creation, 35 / 34 for texture decode, 78 / 67 for
upload recording, 21 / 20 for upload queue waits and 43 / 28 for frame
fences. Upload recording includes any flush triggered by a full buffer.
The driver pipeline call explains most of the cold penalty. The explicit
cache reported 2080544 bytes. Reusing its serialized data was not tested.
A persistent SPIR-V cache alone would leave the cold driver cost in place.

For a development capture set `VK_CAPTURE_RECIPES` to a new absolute
file path in an isolated replay directory and `VK_SKIP_PREPARE=1`.
Copy the resulting file under build/ and set `PLAY_RECIPES` to its path
when building with PLUS_VULKAN=1. Use only a trusted capture from the
same game, state layout and renderer revision. The capture contains
game-derived shader text. Keep it, the generated include and the resulting
private binary out of git and distribution. Omit PLAY_RECIPES for the
ordinary build. The generated list stores source pairs and fixed state
including vertex packing. GLES prelink pairs alone lack the latter.
The player compiles current Vulkan GLSL and creates fresh pipelines
through the live cache before starting the guest. Different live sources
or state still take the normal miss path. Mesa owns its driver binaries.
Regenerate the list after changes to translation or state layout.
This is a route-specific warmup for the general renderer. It does not
cover every material. The preparation build uses the Linux message board on the panels before
the first game present. These early parallel trials used two workers.
To repeat that setting today, use VK_PARALLEL_BOOT=1 (set by play.sh)
and VK_BOOT_WORKERS=2. The player joins all workers before starting the
guest. Capture forces serial preparation. Unset VK_PARALLEL_BOOT for
the single-thread control.

Concatenate matching binary captures under build/ for a combined list.
The generator deduplicates by source pair, fixed state and vertex packing.
The five routes below gave 144 distinct sources, 208 fixed states and
228 pipelines. With an empty Mesa cache the combined list took 56.64 s
serially and 35.00 s on two workers. Minimum sampled MemAvailable was
493244 and 422684 KiB respectively, sampled every two seconds after
the launcher's initial five seconds. Both starts through frame 720
ended cleanly without underruns. No board failure was logged. Physical
inspection of the progress text is pending.

Set `VK_PLAY_TRACE=1` for VK_COST (monotonic end ms, operation, elapsed
ms) and VK_FLIP (panel index, vblank ns, queued id). Use WINDOW and
LEDGER for audio, CPU and frame waits. Stage hits compare exact sources.
Pipeline hits count state lookups after the per-material shortcut.
Neither counter reports internal driver hits. VK_PLAY_PIPELINES=1
requests the separate empty pipeline cache experiment.

### Full routes with the combined list on the Plus, 2026-12-22

These measurements use the general free-play renderer, including the
boss row. Each route starts from its own original save and ends at the
input file's final frame count (pass one less to --frames). The baseline
prepares the 77 boot variants, starts with a copy of the Mesa cache from
the boot sample and writes a local capture of every distinct variant
encountered. The comparison uses the combined 228 variants, two workers
and no capture. Its first personal replay starts with an empty Mesa cache.
The other four start with separate copies of that run's Mesa cache.
These full runs compare configurations. They include capture overhead
on the baseline side. Use the boot experiment above for the isolated
driver-cache comparison.

| Route | Guest records | Top before / after | Bottom after | Silence before / after (s) | After underruns | Min available KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 232353 | 14956 | 51.91 / 57.66 | 29.85 | 20.934 / 0 | 0 | 365500 |
| 232821 | 16907 | 50.97 / 55.74 | 29.83 | 19.639 / 0 | 0 | 414588 |
| Kokiri | 20172 | 57.00 / 59.48 | 29.91 | 11.402 / 0.0084 | 1 | 430504 |
| Hyrule | 14103 | 56.00 / 59.34 | 29.89 | 9.352 / 0 | 0 | 443476 |
| Boss | 13184 | 52.43 / 57.76 | 29.82 | 17.814 / 0 | 0 | 391372 |

The displayed rates here approximate new pictures per second from
MEASURE pictures on the display (completed intervals on each panel)
divided by the reported measurement duration rounded to 0.1 s. They
include transitions. They exclude preparation (35.61 s cold, 3.19 to
3.21 s warm). Guest records are not a count of displayed pictures.
The top includes interpolation. The counters do not split out interpolated
pictures. MemAvailable was sampled after five seconds and then every
two seconds on the comparison runs. All five ended cleanly without
guest or app frame timeouts. The Kokiri underrun (402 silence frames)
fell in guest frames 914-976. No new fixed state beyond the initial
208 was reported. This count alone cannot rule out a new layout variant.

In the baseline series Hyrule, Boss and 232821 first failed the guest
quiet timeout at frames 0, 14 and 0 respectively. Retrying after sync
and a 12 s settling interval after staging the files gave the complete
runs above. The cause of the failed starts is unknown. The watchdog
was unchanged. The comparison uses the same settling interval.

Two further passes used the same warm cache seed in separate directories.
All nine reference runs ended with END ok and no frame timeouts. Neither
repeat inserted silence. The highest thermal_zone0 sample across the
six repeats was 63.3 C (Boss, third run). These samples do not isolate
temperature as a cause of rate differences.

| Upper displayed FPS | First | Second | Third |
| --- | ---: | ---: | ---: |
| Kokiri | 59.48 | 59.48 | 59.48 |
| Hyrule | 59.34 | 59.03 | 58.88 |
| Boss | 57.76 | 57.89 | 57.69 |

The 232353 replay still had 27 top intervals of at least four refreshes.
The personal routes and Boss remain below 58.8 FPS. The combined list
uses the routes under test, so this is not a test of coverage on unseen
routes. There is no background substitute for missing pipelines. A new
combination still compiles synchronously before its draw. Visual parity,
power source, long-term thermal stability and manual acceptance remain
open.

### Boot checks on the Plus, 2026-12-21

All checks started the game code from boot. The no-script check used
a copy of the player's save and settings with only a frame limit and
a panel grab. Both displays showed the title sequence at frame 440,
including the Start prompt and the FPS counter. It reached END ok
after 1501 records. This did not test a human button press.

The recording `20261213-170224-hyrule` exercised file selection,
lighting, walking and riding. With a partially warm driver cache,
the longer run reached END ok after 10301 records. The 173.4 s
measurement included startup, scene changes and the frame 6450
panel grab. The top displayed 9993 new pictures (about 57.6 FPS),
the bottom 5120. ALSA reported 113374 inserted frames at 48 kHz
(2.36 s), zero xruns and zero guest audio drops. The renderer
uploaded 297 images and used 332 materials and 97 pipeline states.
The app's sampled VmHWM reached 137016 KiB. No one listened to the
speakers. These figures are for the free play path, with live shader
compilation and no recorded specializations. The fixed fight result
does not predict its speed.

### Boss Rush and local shader snapshots on the Plus, 2026-12-22

Recording `20261222-020428` ends at 123399. Use its original save,
`--frames 123398 --profile 1 --profile-off 15 --measure 2600` and
`VK_PLAY_TRACE=1`. A 600 s measurement cuts this replay short even
with the correct frame limit. The earlier manual run had 36.27 s
of inserted silence and 13 guest timeouts. Its log lacks flip timing.

The full baseline used the 228-variant player and an empty private
Mesa directory. Capture serialized preparation (56.69 s), then wrote
each new variant before pipeline creation. During play the driver
spent 39.014 s in 142 graphics pipeline creations. 105 new stages
took 1.044 s in glslang and 0.726 s generating SPIR-V. The longest
individual compile, SPIR-V, decode, upload, upload wait and fence
samples were 15.3, 16.4, 2.0, 5.6, 12.9 and 32.5 ms respectively.
The longest pipeline call took 402.6 ms. Several ran back to back.

| Burst, seconds from first top flip | Guest record range of enclosing WINDOW lines | Pipeline calls | Driver ms | Silence ms in those windows |
| --- | --- | ---: | ---: | ---: |
| 238.35–240.57 | 14003–14033 | 7 | 2216 | 2179 |
| 316.22–319.55 | 18565–18658 | 10 | 2599 | 2495 |
| 446.71–451.45 | 26145–26313 | 9 | 2610 | 2475 |
| 663.44–666.05 | 38916–38960 | 7 | 2603 | 2619 |
| 700.93–705.31 | 40995–41191 | 5 | 1861 | 1746 |
| 944.22–946.83 | 55456–55465 | 13 | 2602 | 2625 |
| 1685.58–1689.32 | 99349–99399 | 10 | 3728 | 3806 |

These clusters include adjacent effects. Match monotonic VK_COST
end times and durations to VK_FLIP timestamps. Associate audio with
the next WINDOW summary in log order. A long stall extends that
window. Of 36.853 s silence, 36.613 s fell in windows containing
a pipeline call over 30 ms. Including one neighbouring window on
either side leaves 10 ms unexplained around guest records 490–551.
This establishes a timing association without identifying individual
effects by name or assigning a precise guest frame to each underrun.

Concatenating the old and new captures under build/ and deduplicating
gives 340 program/state combinations and 370 variants. The 132 extra
states therefore undercount new pipelines by ten. All 228 original
variants remain. The host shader-list walk over the USA Rev 1 RomFS
and matching code.elf found 11173 material rows and 1078 fragment
programs including code materials. A local comparison of List::glsl
and vertex_glsl against the combined capture matched all 248 fragment
sources and the one vertex source byte for byte. The most frequent
fixed state with packed vertices occurs 104 times. There are 38
distinct fixed states excluding the program and packing. Crossing all
1078 fragments with those states and both layouts would generate
81928 jobs. A local importer can regenerate sources and join a sparse
list of known state/layout associations. Deriving that list from
static materials alone remains open. Live changes still require the
synchronous miss path. Never skip a draw while a job is pending.

#### Cache controls

The launcher hashes the executable (including the translator,
glslang and pipeline layout), guest, code.elf and private PanVK
library. Only the matching build may reuse the private
`$XDG_CACHE_HOME/vulkan.bin` snapshot. The file contains exact
sources, SPIR-V and up to 256 additional pipeline recipes. Only
trusted local files are supported. The CRC detects accidental damage.
The reader limits the file to 16 MiB and checks lengths and indices
before publishing anything. A changed snapshot is flushed, synced
and renamed on normal shutdown. An interrupted session can lose new
discoveries. The preceding snapshot remains usable. A build without
PLAY_RECIPES can learn from scratch. Capture and skip-preparation
runs bypass snapshots. Keep snapshots out of distributions and git.

The following separate boot probes used the old list, the first 1251
records of the same input and fresh copies of the indicated caches.
The snapshot also learned three variants and two stages on the first
run. Times cover preparation. Explicit cache initialization is extra.

| Mesa | Snapshot | Explicit driver cache | Workers | Preparation ms | Min available KiB |
| --- | --- | --- | ---: | ---: | ---: |
| empty | no | empty | 2 | 34945 | 454004 |
| empty | no | restored | 2 | 3314 | 414560 |
| warm | no | none | 2 | 3237 | 477836 |
| warm | yes | none | 2 | 256 | 519880 |
| warm | yes | restored | 2 | 195 | 440252 |
| empty | no | none | 3 | 27880 | 396716 |

The development probe serialized 6097920 bytes with
vkGetPipelineCacheData. Reuse took 30 ms with empty Mesa and 22 ms
with warm Mesa. It avoided cold driver work but offered only about
39 ms net over warm Mesa plus the snapshot in one comparison, with
lower sampled memory headroom. Keep Mesa and omit explicit driver
persistence. Parallel boot now defaults to four workers. Set
VK_BOOT_WORKERS=2 or VK_BOOT_WORKERS=3 for the earlier limits. Workers join before play.

#### Complete runs

All rows use the BananaOS launcher, private test files, the original
save for each input and VK_PLAY_TRACE. Rates are completed KMS flip
intervals divided by first-to-last flip time on each panel. They
include interpolated pictures without separating them from original
pictures. The 30 Hz game logic is unchanged. The baseline uses
capture and serial boot. The new build uses three workers without
capture. These are configuration comparisons, one run per row.
Each warm run copied the cold run's Mesa and shader snapshots.

| Boss Rush, 123399 guest records | Prepare s | Top / bottom FPS | Longest top / bottom ms | Silence s | Underruns | Guest / app timeouts | Min available KiB |
| --- | ---: | --- | --- | ---: | ---: | --- | ---: |
| 228 variants cold | 56.686 | 57.419 / 29.404 | 4000 / 4000 | 36.853 | 3736 | 13 / 0 | 369416 |
| 370 variants cold | 47.373 | 58.865 / 29.930 | 250 / 250 | 0.246 | 37 | 0 / 1 | 348064 |
| 370 variants warm | 0.298 | 58.872 / 29.933 | 167 / 183 | 0.076 | 17 | 0 / 0 | 444020 |

All three ended OK with 1048 uploads and 1098 materials. Top p99
intervals were 33.3 ms in all three. Top intervals over 50.5 ms
fell from 109 to 70 and 68. Peak sampled zone 0 temperatures were
70.0, 67.5 and 65.6 C. The cold app waited 1380 ms for its first
record. The snapshot occupied 2400210 bytes. Neither new run built
any gameplay pipeline or shader after preparation. Both still lost
about 75 ms of sound around records 64078–64198 with repeated
26–28 ms GPU fence waits. The cold run also lost 157 ms near the
start and 14 ms around record 57700. Investigate these separately.

| Warm route | Top FPS | Bottom FPS | Longest top ms | Min available KiB |
| --- | --- | --- | --- | ---: |
| 20261221-232353 | 57.77 | 29.84 | 117 | 417968 |
| 20261221-232821 | 55.98 | 29.85 | 117 | 417372 |
| 20261222-020004 | 56.03 | 29.84 | 117 | 458112 |
| Kokiri | 59.48 / 59.48 / 59.48 | 29.91 / 29.91 / 29.91 | 100 / 100 / 117 | 432508 |
| Hyrule | 59.16 / 59.32 / 59.32 | 29.89 / 29.88 / 29.88 | 117 / 117 / 117 | 448312 |
| Ganondorf | 57.50 / 57.73 / 57.77 | 29.82 / 29.82 / 29.83 | 117 / 117 / 117 | 405764 |

All twelve warm routes ended OK without inserted silence, timeouts
or live compilation. Preparation took 297–323 ms. These measurements
do not establish visual parity, battery behaviour or coverage of
unseen scenes. Manual acceptance remains pending.

#### Manual holdout, 20261222-121725

A separate cold session with the 370-variant build ended cleanly.
The player reported stutters during inventory selection, item use
and songs. The log shows 329 underruns (155371 silent frames at
48 kHz) and zero frame timeouts. It cannot attribute a specific
miss to an action. The snapshot learned 12 variants across 10 new
program/state combinations. All nine additional fragment sources
matched the local material walk exactly. All fixed states occurred
in the earlier list when ignoring program and packing. The local
union now has 382 variants, 350 program/state combinations, 257
fragment sources and one vertex source. The installed player still
embeds 370 variants. Reserve the 12 additions for independent
validation of automatic selection before tuning against them.

### ROM recipe experiment on the Plus, 2026-12-22

Build the two host tools, then generate a private catalogue and a bounded
boot list. No recording, prior import or device is needed. The generator
checks the USA Rev 1 image with romtool and extracts its ELF into a
temporary directory below the output. An optional --code path checks
an existing import for byte equality. The SPIR-V pass uses a C++20 compiler
and glslangValidator. Keep the output and any player built with it under
build/. This is an experiment, not the installed player's preparation list.

```sh
cmake --build build --target romtool shader-list
python3 tools/linux/vulkan/rom-recipes.py "$ROMFILE" build/vk/auto --spirv
python3 tools/linux/vulkan/recipes.py build/vk/auto/boot.bin >build/vk/auto/recipes.inc
python3 tests/tools/rom-recipes-check.py
```

For a single build from the ROM, use the cross environment in Free play
above after building the host tools. This runs the generator inside the
build, with no reference files or imported ELF argument.

```sh
PLAY_ROM="$ROMFILE" PLUS_VULKAN=1 TUNE_PLUS=1 bash tools/linux/vulkan/game-build.sh
```

The embedded recipes and fragment SPIR-V make this executable private.
PLAY_CATALOG can point to an existing catalogue. Both build paths run
recipes.py --precompile with the current converter and glslangValidator.
They ignore any old spirv/ directory. The host needs a C++20 compiler
with function sections and a linker supporting --gc-sections.
To build only the resident prefix for comparison, pass boot.bin as
PLAY_RECIPES to the free play build. Use --limit to lower
the default 768 jobs. Repeat --archive PATH with exact RomFS paths from
archives.json to put their union first within the same limit. This host
experiment does not detect scene changes at runtime.
For validation only, append --reference FILE once per
capture in chronological order. Each group excludes every preceding group.
The generator finishes selection before reading captures. It compares both
GLSL strings byte for byte, the twelve State fields after program, and the
packing bit. A process-local program number is meaningless across runs.
Repeat --snapshot FILE to report learned jobs and missing variants in
a local vulkan.bin. This reads the snapshot after selection and checks
its size, CRC, stage framing and indices. The reported cache identity is
informational. A snapshot can span multiple plays and stops learning at
256 jobs. With --spirv the report also compares exact SPIR-V bytes by
GLSL source, listing vertex counts first and fragment counts second.

sources.bin contains the vertex source then each 16-digit fragment key
immediately followed by its source, all NUL terminated. catalog.json lists
[state, packed, key] in priority order. archives.json maps 963 RomFS paths
to indices in that list (up to 298 per path). origins.json retains every
possible matching model, material and override or code template per key.
An origin is a candidate, not an observed draw. coverage.json includes
the field order, state histograms, missing sources for job selection
(unassigned), hits per tier and individual reference states. GL_ALWAYS
includes disabled depth tests. State cannot distinguish these from an
enabled Always comparison. Packed uses the 36-byte input, unpacked the
128-byte input. Capture counts describe unique variants, not draw frequency.

#### Derivation and boundaries

Ghidra 12.2 headless and the NDK llvm-objdump on our USA Rev 1 ELF
confirmed the following paths. REA had no open target or retained records
for this SHA-256. Its present evidence filter requires a full digest and
its Ghidra provider failed readiness. The older short IDs in shaderlist.cpp
are historical references.

* 0031FF64 resolves the material and mesh chunks at model +0x28 and +0x30.
  004C34AC builds the material, including the blend record. 003F9B5C
  selects six stages through 003146E4. The shader-list observer runs
  before source deduplication so two materials sharing text retain both
  states. The RomFS walk found 11173 materials, zero undecoded, plus
  23 code materials. Of 1078 fragment texts, 816 have one distinct normal
  CMB state, 164 have several and 98 have none. This excludes packing.
* 003FAD68 reads culling at +4 (1 back, 3 disabled in this image).
  00408E24 also reads winding. Renderer settings +0x230 temporarily
  override it. +0x134 selects depth testing, +0x135 writing and +0x136
  the comparison. 00314108 places the write flag at bit 12. 00314098
  disables testing and writing. With settings byte +0xB set, the write
  comes from settings +0x1BA (literal at 003FAF48), alpha testing is
  disabled and an opaque material can blend. Fog is a scene choice.
  ASSUMPTION: normal winding, full colour mask except unknown alpha,
  triangle lists for CMB and both override write values where tested.
  A captured different mode, cull or mask for an identified draw refutes it.
* ASSUMPTION: sklm's mshs entries pair a shape index and material byte.
  shp offsets reach sepd, whose mask at +10 selects active descriptors
  (type at +44, step 28 bytes). Their types predict replay-native.cpp's
  packable decision. All material references resolved. Live fixed values
  and component counts can disprove the prediction. No geometry is
  substituted into the renderer.
* 0033AB60 branches on object fields +0x248 and +0x282 before handing a
  template to 00348F34. 003FB5EC calls 003FB9AC, which binds records
  at +0x28 and fetches colours separately from mutable object data.
  Template +0x1C bit 0x20 chooses triangles over strips at 00313444.
  Bit 2 (mask 0x04) disables culling at 0040FB94. 0040FBC8 selects
  a 36-byte blend record from 004E07E0 using +0x20. 0040FC34 selects
  depth tables at 004E0870 using +0x22, with index 2 disabling depth.
  ASSUMPTION: the unpacked variant of each static template can occur.
  Runtime-built records have no static template address. The bounded
  strip guesses use only code combiners and the first five routes.
  Neither templates nor captures identify individual songs, spells,
  particles or menu actions. Animation-driven changes to fixed state
  remain unverified.

#### Coverage and cost

The first five routes contained 738 records before deduplication. The
normal and override-off-write columns try both layouts (2652 and 3512
jobs). The frozen prediction uses mesh layouts and effect classes (3620
jobs). Its boot list and catalogue were byte-identical across validation.
After opening both holdouts, reading the static template fields above
added 24 jobs. Only the frozen columns test independent prediction.

| Group | Variants | Fragment texts | Normal | Override write off included | Frozen | Later catalogue | Boot |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Five routes | 228 | 143 | 180 | 183 | 224 | 225 | 140 |
| Boss Rush additions | 142 | 126 | 125 | 129 | 139 | 141 | 40 |
| Manual additions | 12 | 11 | 12 | 12 | 12 | 12 | 7 |
| Union | 382 | 257 | 317 | 324 | 375 | 378 | 187 |

The following sizes count each stage used by the group once, including
the common vertex. Extra jobs are absent from this group, not necessarily
unused elsewhere. Generation cost is shared across all three groups.

| Group | GLSL bytes | Host SPIR-V bytes | Catalogue missed / extra | Boot missed / extra |
| --- | ---: | ---: | ---: | ---: |
| Five routes | 291910 | 1131768 | 3 / 3419 | 88 / 628 |
| Boss Rush additions | 256455 | 983576 | 1 / 3503 | 102 / 728 |
| Manual additions | 35565 | 145480 | 0 / 3632 | 5 / 761 |
| Union | 513196 | 1968872 | 4 / 3266 | 195 / 581 |

All groups share one vertex source. The manual group reuses two fragment
texts. The 3644-job catalogue covers 1073 fragment texts and 63 fixed
states. Four observed unpacked jobs remain unexplained. 3266 candidates
were absent from the recordings. The boot list has 581 unobserved jobs
and misses 195 known ones. Archive frequency and preference for common
actors and UI are weak predictors of when a shader first appears.

A generation run without references or SPIR-V peaked at 154796 KiB
on the host (Linux child ru_maxrss). Its boot.bin, catalogue, archive
index and sources matched the scored run byte for byte.
The host took about 2.5 s to generate recipes and 19–21 s for all
1079 SPIR-V stages in eight processes (glslangValidator 16.6.0).
SPIR-V occupied 8303160 bytes. The manual snapshot's 257 fragments
matched exactly. The vertex differed (65212 bytes host, 65228 ARM64),
so keep compiling it on ARM64. Do not mix host files into player caches.
The existing player key covers the executable, guest, driver and game
code. A distributable import cache would also need the host converter
and compiler identity, format version and source checks.

A private headless ARM64 harness on the Plus used the player's
prepare_boot, three workers, make_pipeline, render pass and descriptor
layout with the private PanVK driver. No display, guest, audio or game
resources were active. The 768 jobs share 642 states and 305 stages.
One sample per row. Available memory was sampled once per second.

| Mesa | Stage input | Preparation ms | Minimum available KiB |
| --- | --- | ---: | ---: |
| Empty | Empty | 55167.62 | 712220 |
| Warm | Restored snapshot | 398.78 | too short to sample |
| Empty | 304 host fragments, vertex compiled on Plus | 50023.83 | 705628 |

The two cold snapshots matched for all 305 stages by source and binary
despite different insertion order. The single 5.14 s difference needs
repetition. This measures preparation only. BananaOS declined a direct
launch outside its library. The subsequent replays below used a registered entry.

Keep the existing limits. play-resources.h retains two pipeline handles
per fixed state and program across texture clears. 642 states leave 894
of 1536 slots before learned and live additions. A full catalogue cannot
be resident. MaxDraws also sizes draw arrays, descriptors and two uniform
banks (2 x 1536 x 4352 bytes). The 16 MiB snapshot and 256 learned jobs
are independent bounds. Keep progress reporting through the worker join.
Next test archive-driven admission before scene draws, fence-safe retirement
and synchronous misses. Background work must never skip a draw.

#### Retaining a prefix and warming the remaining pipelines

Use `PLAY_CATALOG=build/vk/auto` instead of PLAY_RECIPES in the
PLUS_VULKAN build to try the whole local catalogue. The two build options
are mutually exclusive. recipes.py verifies that boot.bin is an exact
prefix of catalog.json using both original shader texts from sources.bin.
It still caps the resident list at 768. The experimental input limit of
4096 unique jobs leaves room above the USA Rev 1 catalogue, including
the resident prefix. A malformed or mismatched prefix stops the build.
Do not distribute the resulting include, executable or snapshot.

The render thread prepares shader pairs and assigns cache slots for the
resident prefix and learned variants only. Extra jobs have no slot.
Workers create their pipelines with the normal render pass and destroy
them immediately, before any command buffer can refer to them. The
intended reuse comes from Mesa and the retained stage words. A later
draw still calls the normal synchronous pipeline path on a miss. If the
player learned one of these transient variants last time, its job now
gets a persistent slot and runs once. A capture omits transient work.
There is no background Vulkan work after the preparation barrier.
Each worker owns at most one temporary handle at a time.
This leaves MaxDraws, the learned limit and snapshot limits unchanged.

The first full Kokiri run used boot.bin alone. Of 42 live pipeline
creations, 17 introduced a new fragment source. All 17 took over 16 ms.
All 25 reusing an existing fragment took under 16 ms, including the three
jobs absent even from the full catalogue. The 42 calls took 6096 ms
combined. The app snapshot contained 321 fragment stages, all byte
identical to the PC output when matched by exact GLSL. This is the reason
to test driver warmup separately from retaining pipeline handles.

#### Complete ROM catalogue replays on the Plus

These runs used the BananaOS menu. An isolated launcher restored the
original launcher before executing the test player. SHA-256 checks
confirmed that the installed executable and launcher were unchanged.
Each replay had its own save copy, input, log, Mesa cache and snapshot.
No recording supplied recipes. Both cold Kokiri trials used the same
20172 records, three workers, VK_PLAY_TRACE, the same driver, 2x panels
and the same 768 resident variants. The catalogue also created 2876
temporary pipelines. The two cold catalogue runs started independently
with empty caches and compiled their own SPIR-V on ARM64. The host SPIR-V
was used only for comparison. Each row is one run. Preparation excludes
guest startup. Minimum available memory was sampled every two seconds.
Sampling for the prefix-only control started during preparation.

| Route and cache | Preparation s | Top / bottom FPS | Longest top / bottom ms | Silence s | Underruns | Guest / app timeouts | Min available KiB |
| --- | ---: | --- | --- | ---: | ---: | --- | ---: |
| Kokiri prefix only, cold | 56.110 | 57.813 / 29.401 | 1217 / 1217 | 5.692 | 579 | 1 / 0 | 410924 |
| Kokiri catalogue, cold | 197.180 | 59.475 / 29.906 | 117 / 100 | 0 | 0 | 0 / 0 | 412912 |
| Boss Rush catalogue, cold | 197.586 | 58.884 / 29.931 | 267 / 283 | 0.234 | 35 | 0 / 0 | 361248 |
| Hyrule, warm | 3.604 | 59.339 / 29.884 | 117 / 100 | 0 | 0 | 0 / 0 | 443888 |
| Ganondorf, warm | 3.589 | 57.440 / 29.817 | 117 / 133 | 0 | 0 | 0 / 0 | 381996 |
| 20261222-121725, warm | 3.622 | 57.447 / 29.880 | 100 / 117 | 0 | 0 | 0 / 0 | 420876 |
| 20261222-020004, warm | 3.593 | 56.364 / 29.816 | 150 / 150 | 0.003 | 1 | 0 / 0 | 383428 |
| 20261221-232353, warm | 3.635 | 57.414 / 29.849 | 117 / 133 | 0 | 0 | 0 / 0 | 385416 |
| 20261221-232821, warm | 3.609 | 55.824 / 29.847 | 117 / 117 | 0 | 0 | 0 / 0 | 377588 |

Ganondorf used a copy of the Boss Rush test caches. Each other warm
replay used its own copy of the cold Kokiri test caches. Those copies
included 145 and 42 learned variants respectively. Only three of each
set fell outside the catalogue, so promoting repeated jobs gave 3647
total jobs in each warm run. The warm timings exclude copying the caches.
The 20261222-121725 menu and song replay completed 21591 records with
724 uploads and 753 materials. Seven of the twelve manual additions were
resident. None were learned in Kokiri. The five others appear among
40 newly learned variants, maximum live pipeline cost 1.559 ms. This
compares a replay against a manual session with different starting caches.

Across the eight catalogue runs, all 239704 records completed without
timeouts or shader stage misses during play. The renderer created 367
live pipelines. Six runs had no underruns. Apart from Boss Rush the
only underrun was 148 silent samples around records 9990–10050 of
20261222-020004. Ganondorf and the personal routes remain below the
58.8 FPS target. These measurements do not establish visual accuracy
or coverage of every gameplay path.

The catalogue build translated 1073 fragment sources and one vertex
source during preparation. Every fragment matched the host SPIR-V
byte for byte. Neither cold catalogue run compiled a shader stage in play.
This still leaves pipeline creation on demand. In Kokiri the same 42
calls cost 30.294 ms total, maximum 1.359 ms. In Boss Rush, 145 calls
cost 137.796 ms total, maximum 5.822 ms. Each run included three variants
absent from the catalogue. Those six calls all took less than 0.6 ms.
The 1048 uploads and 1098 materials in Boss Rush agree with the 370-job
reference. This is not a pixel comparison.

All 123399 Boss Rush records completed. Peak sampled temperature was
66.25 C. The top flip interval exceeded 50.5 ms 64 times. No pipeline
creation in play took a whole refresh. Around records 11434–11495 the
app reported 203.5 ms waiting and 6648 silent samples, without a pipeline
creation in that window. The trace does not establish why. Records
57678–57733 lost 1067 samples with fence waits up to 33 ms. Records
64081–64199 lost 3528 samples with repeated 26–28 ms waits, as on the
learned-list build. Total silence was 11243 samples at 48 kHz. The
variation from the previous 370-job cold run is small and the comparison
does not establish an FPS improvement over that player.

#### Shorter cold preparation on the Plus

The ROM build embeds one word array per distinct fragment binary.
The snapshot still indexes stages by exact original source. On a
snapshot miss the player copies the embedded words for that source.
The vertex and any new source encountered in play still use ARM64
glslang. The launcher includes the entire executable in the cache key.
Capture-only builds using PLAY_RECIPES still compile on the device.

The generator emits a permutation with the first job for each binary
ahead of all reuse jobs. This reduces the chances that workers compile
the same shader at the same time. Slot allocation and learned promotions
still use catalogue order. Extra learned jobs follow the permutation.
The host compiles identical converted text once and retains all original
keys for scoring. The 1073 catalogue fragment sources still have 1073
different binaries in this build.

A rejected experiment selected fog in a uniform branch at byte 2756
and cut the number of different fragment modules to 539. With four
workers and embedded fragments, cold Kokiri took 120.204 s in catalogue
order and 77.146 s after reordering. Pipeline calls over 16 ms fell from
868 to 539. Cold Boss Rush took 77.704 s. All eight replays completed
without stage misses, but the upper panel fell from 57.440 to 56.366 FPS
in Ganondorf and from 57.447 to 55.788 in the menu and song replay.
The other personal runs dropped by 0.650–2.059 FPS. Keep the original
fog specializations and draw layout.

The retained build used four workers, embedded fragments, the reordered
queue, and the original vertex and fragment shaders. The executable grew
from 14495544 to 22933248 bytes. Host SPIR-V preparation took 20.99 s
in the scoring run. Both cold runs compiled only the vertex on ARM64.
Each had 1073 pipeline calls over 16 ms during boot. The two cold
preparations saved 43.96 and 41.08 s. The remaining wait is mostly in
the driver. In Boss Rush the four workers spent a combined 609 s in
pipeline creation.

The same isolated launch, input and cache-copy protocol as above gave
the following results. Each row is a single replay. The delta compares
the upper display with the three-worker full catalogue on that route.

| Route | Prep s | Top / bottom FPS | Top delta | Silent ms | Underruns | Max live pipeline ms | Min available KiB |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| Kokiri cold | 153.223 | 59.475 / 29.907 | 0.000 | 0 | 0 | 2.289 | 342860 |
| Boss Rush cold | 156.501 | 58.787 / 29.932 | -0.097 | 185.792 | 33 | 7.673 | 320704 |
| Hyrule warm | 3.328 | 59.079 / 29.884 | -0.260 | 0 | 0 | 3.154 | 422756 |
| Ganondorf warm | 3.359 | 57.304 / 29.817 | -0.136 | 0 | 0 | 3.824 | 376784 |
| 20261222-121725 warm | 3.342 | 57.135 / 29.884 | -0.312 | 0 | 0 | 4.922 | 375964 |
| 20261222-020004 warm | 3.350 | 56.438 / 29.834 | +0.074 | 0 | 0 | 6.627 | 381836 |
| 20261221-232353 warm | 3.331 | 57.603 / 29.849 | +0.189 | 0 | 0 | 4.003 | 379940 |
| 20261221-232821 warm | 3.345 | 55.788 / 29.845 | -0.036 | 0 | 0 | 2.446 | 382244 |

All 239704 records completed with zero guest or app timeouts and zero
stage misses during play. Each snapshot matched its earlier counterpart
byte for byte after the CRC and executable-dependent identity, including
the learned jobs. The four catalogue misses remain. Upload, material,
state and live pipeline counts matched on each route. The 367 live
creations stayed under one refresh, though their total cost in Boss
Rush rose from 137.796 to 372.878 ms. Total silence fell from 11391
to 8918 samples. The hottest sample was 71.11 C in Boss Rush. That run
fell just below 58.8 FPS. Single runs cannot establish equal performance
or visual correctness. The installed player and launcher retained
their original SHA-256 digests.

## RG DS Plus panel experiment

Build from the repository root with a Linux C and C++ compiler, glslangValidator,
Vulkan headers and loader, EGL and GLES development files.

```sh
sh tools/linux/vulkan/build.sh
build/vk/panel-gl
build/vk/panel-vk draw
build/vk/panel-vk
```

Set CC and CXX to use an ARM64 Linux toolchain with those libraries in its
sysroot. The binaries are separate so the GLES baseline can use BananaOS's
own libraries. Use a single Vulkan ICD via VK_DRIVER_FILES. Check the printed
device name for each run. Software devices are useful for pixel checks only.

The GLES program uses the app's blit.h shaders with nearest sampling.
The Vulkan 1.0 draw mode uses two triangle strips, nearest sampling and
RGBA8 attachments. Without arguments the Vulkan compute shader implements the same rotation, scaling and
opaque alpha with a coherent storage buffer. The inputs are synthetic RGBA8
textures in the game's rotated layout, 480 by 800 and 480 by 640. Each pass
fills two 1024 by 768 outputs. Both programs check every output pixel against
the same CPU reference after timing.

The median and p95 cover 100 pairs after 20 warm-ups, from submission through
completion (glFinish or a fence). The Vulkan command buffer is recorded once.
Input upload, output readback, guest draws, KMS and refresh waits are excluded.
The memory layouts and pipeline stages differ. This measures the cost of each
implementation for this pass only. It cannot predict game frame rate.

## Device attempt, 2026-12-21

BananaOS 0.7.0 had no Vulkan loader or ICD. The separate game experiment used
the installed v0.0.2-60-g43c23b4 build, the boss input from boot with a 600
guest frame limit, Debian arm64 Zink 25.0.7 and PanVK 26.1.6 from trixie
backports. It ran from /data/okarina/replay/vk21. No system libraries changed.

MESA_LOADER_DRIVER_OVERRIDE=zink alone selected llvmpipe. With GALLIUM_DRIVER=zink
and experimental [PanVK](https://docs.mesa3d.org/drivers/panfrost.html) enabled,
EGL had no GLES 3 window config. Forcing MESA_GLES_VERSION_OVERRIDE=3.1 reached
guest startup with GL_RENDERER zink Vulkan 1.0(Mali-G52 r1 MC1 (MESA_PANVK)).
Zink warned about missing fillModeNonSolid and shaderClipDistance. SSH then
stopped responding before the first timing sample could be retrieved.
After reboot, try6.log showed 1080 successful links, the first top panel
present line, then a shell report of SIGKILL. BananaOS recorded 670 seconds
and wait status 35072. The last guest input anchor was frame 5. The previous
kernel log only covered boot. The reason for the kill is unknown.

## Native results on the Plus, 2026-12-21

BananaOS launched the benchmarks through the 3DS shelf, with no guest
running. The GPU reported 800 MHz before and after each run, CPU limit
1992 MHz, thermal zone 0 between 38.3 and 41.9 C and both cooling states
zero. Direct SSH runs from the menu used 200 MHz and are excluded.
The GLES driver was the system Panfrost. Native Vulkan used the isolated
PanVK ICD above without Zink. PanVK warned that it was non-conformant.

Each comparison ran GL, VK, VK, GL twice. Each column gives the median of
the four per-run statistics in milliseconds per pair. All runs passed the
1,572,864 pixel checks.

| Comparison | Path | Median | p95 |
| --- | --- | ---: | ---: |
| Textured draws | GLES | 2.216 | 2.336 |
| Textured draws | Vulkan graphics | 1.776 | 1.879 |
| Storage buffer | GLES reference | 2.189 | 2.292 |
| Storage buffer | Vulkan compute | 4.791 | 4.823 |

The graphics pipeline saved 0.440 ms per pair (19.9%). The inputs were
unchanged between draws. Actual game textures change, and the renderer
would also need synchronization with the producer and scanout. No gameplay
speedup was measured.

## Ganondorf draw replay on the Plus, 2026-12-21

The native Vulkan 1.0 graphics path replays one captured top-screen draw
sequence per process. The comparison uses the same scene data on GLES 3.1.
Both render into 480 by 800 RGBA8 with D24S8. Vulkan uses indexed draws,
a pipeline per distinct program and fixed-function state, one descriptor set
per draw, up to three combined image samplers, and a shared std140 layout.
The original generated shaders run on both APIs, with explicit bindings
and clip-depth conversion on Vulkan. The auxiliary unknown-alpha tag output
is omitted. The host capture unpacks attributes into eight float4 slots and
keeps the original 16-bit indices, texture levels, wrapping, filtering,
uniform values and draw order. The texture count includes distinct sampler
states. This format is private to the spike and these three frames.

The host recorded the original input from the frame 9001 state of the
20261221-024458 lightning fight. The extraction uses the direct draw path
without held repeats. On host Mesa, the standalone GLES replay matched the
original unbatched replay's RGBA bytes for all three frames. An earlier D16
trial differed on all three and is excluded.

On BananaOS 0.7.0 the 3DS shelf selected performance mode. All 24 boundary
samples reported 800 MHz GPU, both cooling states zero, 40.0 to 44.4 C
and a CPU limit of 1992 MHz. Each frame ran GLES, Vulkan, Vulkan, GLES,
with 20 warm-ups then 100 timed repetitions per process. Times below are
the mean of the two run medians and the mean of the two run p95 values
in ms. Vulkan used PanVK 26.1.6 directly, with its non-conformance warning.
GLES used the stock Panfrost driver.

| Guest frame | Draws | Textures | GL median | VK median | GL p95 | VK p95 | VK / GL median |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 9900 | 218 | 53 | 18.27 | 33.88 | 18.40 | 33.97 | 1.85 |
| 9950 | 464 | 62 | 25.97 | 58.84 | 26.17 | 58.93 | 2.27 |
| 10000 | 472 | 64 | 23.29 | 54.57 | 23.50 | 54.67 | 2.34 |

On the Plus the last output of each path differed in RGB at 6247, 2168
and 5002 of 384000 pixels respectively. The largest RGB channel deltas
were 10, 1 and 2. Only frame 9900 had RGB deltas above 2 (35 pixels).
Alpha differed at 4451, 1123 and 2949 pixels respectively.

Timing includes recording each frame's commands, sampling already resident
textures, clears, draws, submission and waiting for completion. Shader and
pipeline creation, descriptor creation, uploads and readback are outside
the window. Neither path uses the player's instancing, concurrent guest,
display transfers, bottom screen, audio, KMS or frame pacing. These are
isolated costs for repeated snapshots. They do not measure gameplay FPS
or identify the driver operation responsible for the difference.

### Reproduce

Use the matching imported USA image, guest, recording and state. Run from
the repository root with a built pica-replay. Keep every generated file
under build/ or in the isolated device replay directory.

```sh
set -eu
state=build/plus-runs/flash/states/boss
mkdir -p build/vk
save=$(mktemp -d build/vk/save.XXXXXX)
cap=$(mktemp -d build/vk/cap.XXXXXX)
rc=0
sh tools/run-guest.sh build/import/code.elf 300 build/guest/guest \
  --romfs build/import/romfs.bin:0:469812208 --save-dir "$save" --frames 10080 \
  --input-script build/plus-runs/flash/play.input --lever 1032 \
  --state-load "$state" --capture "$cap" >"$cap/guest.log" 2>&1 || rc=$?
test "$rc" = 4
sh tools/linux/vulkan/capture.sh "$state/renderer.bin" "$cap"
sh tools/linux/vulkan/build.sh
(cd build/vk/raw && for f in 9900 9950 10000; do ../boss-gl "$f"; done &&
 python3 ../../../tools/linux/vulkan/compare.py reference)
```

Build boss-gl and boss-vk for aarch64 Linux with the same build script
and an ARM64 toolchain. Put both executables and the raw directory's
*.bin, *.gl and *.spv files in /data/okarina/replay/vk21/boss on the Plus.
The isolated loader and PanVK manifest are in ../lib relative to that
directory. Run measure.sh through the BananaOS 3DS shelf. Copy timing.log
and the six *.rgba outputs back under build/ and run compare.py there.

## Indexed draw diagnosis on the Plus, 2026-12-21

Run the shelf script with the argument `indices` to reproduce the comparison.
The default run remains unchanged. The Vulkan binary accepts a frame and an
optional mode. `vk` uses the captured indices. `expanded` gathers vertices
once in index order and uses vkCmdDraw. `linear` submits that same expanded
stream through vkCmdDrawIndexed with indices 0 through count-1 per draw.
`stream` repeats the gather inside every timed frame. The captures use no
vertex-index built-ins. All variants keep the same topology, draw order,
pipelines, descriptors and texture data. The script checks the RGBA bytes
against the indexed Vulkan output. These checks passed on all three frames.
The small differences from GLES reported above remain.

Each row ran GLES, indexed, expanded, stream, linear, expanded, indexed, GLES.
The table gives milliseconds per frame, averaging the two medians where
repeated. Each run had 20 warm-ups and 100 timed frames. All 24 starts
reported 800 MHz GPU, 38.3 to 45.6 C and both cooling states zero.

| Frame | GLES | Indexed | Expanded | Linear indices | Stream |
| --- | ---: | ---: | ---: | ---: | ---: |
| 9900 | 18.254 | 33.968 | 16.614 | 35.200 | 19.919 |
| 9950 | 26.039 | 58.954 | 25.932 | 60.568 | 29.961 |
| 10000 | 23.338 | 54.568 | 21.770 | 56.478 | 25.633 |

A separate short probe used the linear stream and selected indexed draws
where the zero-based draw number modulo four was below a threshold from
zero to four. It used three warm-ups and ten measured frames per threshold.
Frame 9950 had 0, 116, 232, 348 and 464 indexed draws out of 464 in total.
Median time rose from 25.950 through 35.051, 43.673 and 52.375 to 60.668 ms.
Mean command recording fell from 4.502 to 2.661 ms. Mean wall time from
submit return through fence wait and reset rose from 20.950 to 57.806 ms.
All five outputs were byte-identical on each frame. The endpoint differences
per indexed call were 85, 75 and 74 microseconds on the three frames.
This isolates the extra cost to the indexed execution path on this PanVK
build. Fence waits include scheduling and driver work. They cannot identify
a particular internal driver operation or measure pure GPU time.

The expanded path duplicates vertices and needs extra storage. Frame 9950
adds 40,789 times 128 bytes (about 5 MiB) for the spike's float4 layout.
Streaming them every frame cost 4.03 ms over reuse here. The player would
need a policy for changing geometry. None of these modes changes the player.

## Reusing expanded geometry across frames

The sequence trial uses the top-screen draws from all 180 guest frames
9900 through 10079 of the same lightning recording. Every frame supplies
its own uniforms, vertices and indices. The host packs the texture contents
and material combinations once. No geometry identities or reuse decisions
are carried from the host. The GLES path uses indexed draws. Both Vulkan
paths use vkCmdDraw and dynamic uniform offsets. The stream control gathers
all vertices on each draw. The cache checks the index count, index bytes
and the entire source attribute span, including fixed attributes. Sampled
words only select candidates. A hit can reuse vertices across materials,
uniform changes and draw positions. Each frame waits for the GPU before
changing mapped data.

The cache has 2048 entries, up to 8 MiB for source bytes and 8 MiB for
expanded vertices. Unused slots of the same size can be recycled after
one intervening frame. On exhaustion it restarts the current frame with
an empty cache before recording commands. If the frame still does not fit,
the trial stops. In the first Plus test without slot recycling, frames
9972 and 10052 needed such a restart, taking 3.94 and 3.69 ms of preparation.

### Run the sequence

With the guest capture and state above, run these from the repository root.
Use the same compiler and Vulkan setup as for the individual frames.

```sh
sh tools/linux/vulkan/capture.sh "$state/renderer.bin" "$cap" sequence
python3 tools/linux/vulkan/pack.py
sh tools/linux/vulkan/build.sh
```

Copy the ARM64 boss-gl and boss-vk and the *.dat, *.gl and *.spv files from
build/vk/sequence into /data/okarina/replay/vk21/sequence. Run sequence.sh
via the BananaOS 3DS shelf. The packed files include game data and stay out
of git. Copy the logs back into build/vk/results/sequence and run
`python3 tools/linux/vulkan/report.py build/vk/results/sequence`.

Each timed pass starts fresh. GLES, stream, cache, cache, stream, GLES.
Discard frames 9900–9959 for warm-up. Measure the heavy window before
the draw count drops at 10038 and the recovery separately. The report
pools both runs for each mode. The total starts before uploading inputs
and ends after graphics completion. GLES uploads all indexed data and
uniforms. Vulkan uploads uniforms and writes expanded vertices directly
to mapped memory on misses. The render column excludes the initial upload
but includes Vulkan geometry preparation, also reported separately.
File reads, trace validation, texture and pipeline setup and verification
readback are outside the timed interval. The verification runs compare
cache and stream RGBA byte for byte, and count pixels where GLES differs
from stream by more than two in any RGB channel. The same limitations as
the single-frame draw trial apply, including no player instancing or KMS.

### Plus results, 2026-12-21

On BananaOS 0.7.0 the twelve timing endpoints showed 800 MHz GPU,
41.9–46.1 C and both cooling states zero. Each row pools two passes of
120 frames after warm-up. Times in ms include the input upload.

| Path | Mean 9960–10037 | Mean 10038–10079 | Overall mean | Overall p95 |
| --- | ---: | ---: | ---: | ---: |
| GLES indexed | 25.312 | 21.345 | 23.923 | 26.385 |
| Vulkan stream | 25.206 | 21.432 | 23.885 | 27.315 |
| Vulkan cache | 23.667 | 19.743 | 22.293 | 25.691 |

The cache saved 1.59 ms against gathering every draw and 1.63 ms (6.8%)
against GLES. The two cached runs averaged 22.272 and 22.315 ms. Excluding
initial uploads, GLES and cached Vulkan took 22.570 and 21.815 ms on
average, with p95 of 24.925 and 25.176 ms. The GLES control uploads
the full source buffer every frame. The player's own stream reuse is
outside the scope of this comparison.

Geometry preparation fell from 3.189 to 1.692 ms. In each measured pass,
10,698 draws reused an entry from an earlier frame, 35,502 reused one
already seen in this frame, and 204 built new entries. Only 49,984 of
4,585,550 output vertices needed gathering. Across the entire recording,
the cache used at most 4,922,752 expanded bytes and 2,380,662 source bytes
(133 slots on host replay), with zero resets.

For the final cache verification the device reused the uncached Vulkan
readbacks and GLES comparison from the first series. All 180 cached outputs
matched the uncached Vulkan RGBA bytes. Across 69,120,000 pixel positions
the two APIs differed by more than two in an RGB channel at 307 positions,
maximum 246 at frame 10029. These differences predate caching. Host GLES
reproduced the unbatched capture reference byte for byte for all 180 frames.

## Adjacent instances on the cached sequence

Both APIs can submit up to 16 consecutive draws in one call. The state
and texture tuple must match. Vulkan checks for the same expanded cache
offset, valid through the end of the frame. GLES compares the original
vertex and index spans byte for byte. Any difference ends the batch.
No draw moves past another draw. Single draws keep the original shaders.

The vertex shader selects a 3072-byte std140 record by instance number
and passes that number as a flat integer to the fragment shader. Each
instance gets its own vertex constants, fog, combiner and other fragment
inputs. The 16 records require a 49152-byte uniform range on both APIs.
No repacking or precomputed grouping is part of the trace.

Reuse the sequence above, including the 180 device stream readbacks for
verification. Run `python3 tools/linux/vulkan/shaders.py sequence` if
the capture predates the instanced shader variants. Build both programs
again. Copy the ARM64 binaries as inst-gl and inst-vk and include the
*.inst.gl and *.inst.spv files in the same isolated sequence directory.
Launch instances.sh from the 3DS shelf. Copy inst-*.log into
build/vk/results/instancing and run
`python3 tools/linux/vulkan/report.py build/vk/results/instancing`.

The timing order is indexed GLES, cached Vulkan, instanced cached Vulkan,
instanced indexed GLES, then the reverse. All four passes repeat separately
with readback enabled. The GLES control saves *.indexed.rgba for comparison
with instanced GLES. Both Vulkan paths compare against the original stream.
The report checks per-frame call counts and cache decisions across variants.

### Plus results with instancing, 2026-12-21

All 16 timing endpoints showed 800 MHz GPU, 38.3–45.0 C and zero cooling
states. Each row pools two passes after 60 frames of warm-up. Times in ms
include input uploads and completion. The middle two columns split the
same 120 guest frames into lightning and recovery.

| Path | Mean 9960–10037 | Mean 10038–10079 | Overall mean | Overall p95 |
| --- | ---: | ---: | ---: | ---: |
| GLES indexed | 25.239 | 21.249 | 23.843 | 26.396 |
| Vulkan cache | 23.577 | 19.702 | 22.221 | 25.633 |
| GLES indexed + instances | 21.496 | 20.415 | 21.118 | 22.105 |
| Vulkan cache + instances | 20.283 | 19.317 | 19.945 | 21.057 |

Per measured pass the two instanced variants issued 24,682 API draws for
46,404 original draws. During lightning this fell from 36,188 to 16,538.
Cached Vulkan saved 3.294 ms in that window and 0.385 ms in recovery by
using instancing. Its geometry preparation stayed essentially unchanged
at 1.632 ms overall, against 1.634 ms without instancing.

Instanced Vulkan averaged 20.004 and 19.885 ms in the two runs, against
21.174 and 21.062 ms for instanced GLES. The difference in initial uploads
(0.487 vs 1.399 ms) accounts for 0.912 ms of the 1.173 ms gap. The rest
of the timed path took 19.458 vs 19.719 ms. This comparison still charges
GLES for a fresh upload of all indexed data. The real player's stream
reuse and draw grouping differ. Only the captured upper screen is rendered.

All 180 instanced outputs matched the unbatched output of their own API
byte for byte on the Plus. The GLES and Vulkan baselines still differed
by more than two in an RGB channel at 307 pixel positions, maximum 246.
The cache decisions matched in both Vulkan modes, with 49,984 of 4,585,550
vertices gathered per measured pass and no resets over the full sequence.

## Two-screen PICA replay

`sh tools/linux/vulkan/build.sh live` builds an experimental replay executable
with `BOSS_REPLAY`. The app and ordinary replay builds have none of the hooks.
The GLES control uses the Plus defaults from app/linux/cli.h (lever 56,
2x), including separable programs, the HUD classifier, held repeats and
kept arrays. Both modes open the same saved renderer state before 9900
and call session_frame on each original guest record, then request both
screen textures and wait for GL completion. PICA command processing,
memory writes, both screens and both DisplayTransfers are timed. Reading
the next record, opening the state, creating the Vulkan pipelines and
the extra image comparisons are outside the comparison. The input is a
recording. There is no guest CPU, audio, panel composition, KMS or pacing.

The Vulkan variant replaces the upper draws in Pipeline::draw. It takes
the current PICA state, shader inputs, HUD placement, indices and vertex
bytes from the session. A separate kept::Cache receives the same write
notifications as the GL streams. A hit also requires the same attribute
layout, fixed values and arena generation. Recycling an expanded range
invalidates older references. A written texture is decoded again and
matched against the resident mip chains and sampler settings. The shader
pair is identified through the replay's shader caches and generated text.
The prototype still pays for GL program creation on a first encounter.

This backend covers the captured fight only. It needs the prebuilt
shader, texture and material catalogue, an upper pass that can start
cleared each frame, no intermediate reads of upper depth or colour and
no unknown-alpha queries. It has no general texture upload or depth
write-back path. The upper RGBA result goes back to the held colour
texture before the normal GL transfer. The lower draws stay on GLES.
The new run does not read the previous per-draw trace (frames.dat).

### Reproduction

The sequence capture above now also saves live.state and replay.dat.
Copy these with assets.dat, the original *.vert and *.frag files, all
*.spv variants and the ARM64 live-boss into the isolated sequence folder.
Keep the previous device's *.stream.rgba references there. Use live-libs
for the private PanVK ICD, loader, pan.json and dependencies. Keep EGL
and GLES on the system Panfrost driver. Launch live.sh from the BananaOS
3DS shelf, copy the logs into build/vk/results/live and run
`python3 tools/linux/vulkan/live-report.py build/vk/results/live`.

Each comparison uses two passes in each direction (A, B, B, A).
The first compares production GLES and the mixed path. The second
compares that same path and an extra sequential memcpy into ordinary RAM
before the GL upload (STAGE_RGBA). The third compares GLES again with
a dedicated HOST_CACHED readback buffer (CACHED_RGBA). That mode keeps
the write-heavy input allocation coherent and invalidates the entire
readback mapping after the transfer barrier and fence. The tool reports
the copy submission and wait, the time inside the upper texture upload
(including the optional memcpy), and the last glFinish separately.
These intervals are wall-clock times. Driver work can continue after
the upload call returns.

### Integrated results on the Plus, 2026-12-21

All sampled endpoints were at 800 MHz GPU with both cooling states zero.
Each line pools two runs of frames 9960–10079 after 60 frames of warm-up.
The separate image checks are excluded. Times are milliseconds per guest
record. The last column counts samples above 1000/30 ms.

| Comparison | Path | Lightning | Recovery | Mean | p95 | Over budget |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Initial | GLES | 27.791 | 23.450 | 26.272 | 29.786 | 0/240 |
| Initial | Vulkan top + GLES, coherent | 42.670 | 38.018 | 41.042 | 45.019 | 240/240 |
| CPU copy | Coherent control | 42.669 | 37.998 | 41.034 | 45.008 | 240/240 |
| CPU copy | Coherent + memcpy | 43.109 | 38.392 | 41.458 | 45.619 | 240/240 |
| Cached readback | GLES | 27.644 | 23.379 | 26.151 | 29.665 | 0/240 |
| Cached readback | Vulkan top + GLES, cached | 32.782 | 28.073 | 31.134 | 34.989 | 83/240 |

The coherent mapping on PanVK was uncached (type 2, flags 0x7).
A sequential CPU copy alone took 10.136 ms. Selecting type 1 (0xb)
for readback brought the GL upload from 10.661 to 0.724 ms. The GPU
copy, fence and mapping invalidation took 1.400 ms in the cached case.
The upper Vulkan draw submission through completion took 17.824 ms.
The mixed path still needed 4.983 ms more than GLES in the paired run.
All 83 missed budgets occurred during lightning. The two measured transfer
intervals alone account for 2.124 ms of the frame. The experiment does
not isolate the cost of lost CPU/GPU overlap or individual PICA steps.

The upper pass made 24,682 calls for 46,404 draws, gathering 51,668 of
4,585,550 vertices. Ten texture decodes were needed in the measured window.
Across all 180 frames every native upper RGB result matched the original
Vulkan draw trace before transfer. Comparing final screen RGB with the
production GLES path, the bottom matched exactly. On the top 779,057
of 69,120,000 pixel positions differed, 298 by more than two in any channel,
maximum 246. This held for all three readback methods. No visual acceptance
or gameplay frame rate is implied by these replay timings.

## DMA-BUF handoff on the Plus

The upper render target is a single exportable RGBA8 image. On this Plus
PanVK advertised only the linear modifier for this format. Its reported
plane offset was zero, with a 1920-byte row pitch. GLES imported the same
allocation once as ABGR8888 through EGL and sampled it in the existing
DisplayTransfer pass. No readback or glTexSubImage2D runs on a timed DMA
frame. The driver still does the normal transfer draw, and the original
GL colour and depth targets are not kept up to date for other consumers.
The fixed boss-window restrictions above still apply.

Vulkan releases the image to the foreign queue family in GENERAL layout
and takes it back before the next render pass. The first variant waits
for the Vulkan submission on the CPU. The second exports a binary
semaphore as a sync_file and queues a wait in EGL before sampling. The
frame still ends with glFinish and a check of the Vulkan submission fence
before the CPU writes any mapped inputs again. In the sync rows, vkDraw
ends at semaphore export and glEnd includes both waits. Compare total
times across variants, since the wait moves between columns.

The relevant interfaces are
[DRM format modifiers](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_image_drm_format_modifier.html),
[foreign queue ownership](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_queue_family_foreign.html),
[EGL DMA-BUF import](https://registry.khronos.org/EGL/extensions/EXT/EGL_EXT_image_dma_buf_import.txt)
and [native fence import](https://registry.khronos.org/EGL/extensions/ANDROID/EGL_ANDROID_native_fence_sync.txt).

### Reproduction

Build the live target above. Copy the executable as dma-boss and sync-boss
to the isolated sequence folder. Launch `sh live.sh dma` and then
`sh live.sh sync` using the 3DS shelf for game clocks. Each series runs
GLES, A, B, B, A, GLES with the same 60 warm-up frames. Copy dma-*.log and
sync-*.log to separate directories under build/vk/results. Run
`python3 tools/linux/vulkan/live-report.py` with each directory as argument.
The sync check requires the *.dma.rgba and *.dma.rgba.cached files saved
by the first series. These temporary references take about 950 MiB and
contain game data. Both modes check the imported upper pixels against the
previous Vulkan trace and the final two screen textures byte for byte
against cached readback. Verification runs are separate from timing.

### DMA-BUF results on the Plus, 2026-12-21

Both series used PanVK 26.1.6 and system Panfrost. All timing endpoints
showed 800 MHz GPU with both cooling states at zero. Each row pools two
passes over frames 9960–10079. The timings are milliseconds to completion
for both screen textures. The last column counts samples above 1000/30 ms.

| Series | Path | Lightning | Recovery | Mean | p95 | Over budget |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Handoff | GLES | 27.772 | 23.556 | 26.297 | 29.747 | 0/240 |
| Handoff | Cached readback | 32.708 | 28.078 | 31.087 | 34.855 | 82/240 |
| Handoff | DMA-BUF, CPU wait | 30.805 | 26.031 | 29.134 | 32.963 | 10/240 |
| Synchronization | GLES | 27.703 | 23.410 | 26.200 | 29.665 | 0/240 |
| Synchronization | DMA-BUF, CPU wait | 31.001 | 26.220 | 29.327 | 33.424 | 16/240 |
| Synchronization | DMA-BUF, GPU wait | 29.890 | 25.140 | 28.227 | 31.820 | 4/240 |

Sharing the image saved 1.953 ms in the first series. In the second,
moving the wait into the GL queue saved another 1.100 ms. That left a
2.027 ms gap to the paired GLES control. Only frames 9966 and 9970
exceeded budget in both GPU-wait passes. They decoded four textures and
one texture respectively. The counters do not establish the cause.

Both DMA-BUF paths reproduced the cached variant's two final RGBA
textures exactly on all 180 frames. The imported upper RGB also matched
the original Vulkan trace. Against GLES the upper output still differed
by more than two at 298 pixel positions, maximum 246. Lower RGB matched.
The first series checked the imported upper pixels before the transfer.
The second delayed verification until after both screens finished, so
a verification read could not supply synchronization for the transfer.

## First use of a shader pair on the Plus, 2026-12-21

In the two-screen replay, both 9966 and 9970 encounter a new upper
shader pair in both passes. The prototype translates both stages for
comparison with the catalogue, even though the same vertex shader was
already translated by the GLES cache. The linear search opens 62 files
on 9966 and 64 on 9970. The GPU pipelines already exist at this point.

Two controlled changes isolate the costs. `PRELOAD_GLSL=1` loads the
same 66 files before the replay (534,611 source bytes, 1.87–1.92 ms in
the first timing series). It preserves the exact comparison order.
`REUSE_VERTEX_GLSL=1` additionally reads the existing non-instanced
source from the vertex shader object on a pair miss. The fragment
translation, the GL stage cache and the full source checks still run.
Both options are confined to the fixed replay.

| Experiment | Path | 9966 | 9970 | Lightning | Recovery | Mean | p95 | Above 1000/30 ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Preload | GLES | 29.593 | 29.633 | 27.814 | 23.699 | 26.374 | 29.804 | 1/240 |
| Preload | GPU wait, files on demand | 34.865 | 34.211 | 29.934 | 25.162 | 28.264 | 31.771 | 4/240 |
| Preload | Resident sources | 33.450 | 32.850 | 29.971 | 25.206 | 28.303 | 31.762 | 1/240 |
| Reuse | GLES | 30.026 | 29.335 | 27.949 | 23.595 | 26.425 | 29.916 | 1/240 |
| Reuse | Resident sources | 33.669 | 32.761 | 29.757 | 25.096 | 28.126 | 31.576 | 2/240 |
| Reuse | Resident sources + vertex source reuse | 31.741 | 30.966 | 29.689 | 24.979 | 28.040 | 31.518 | 0/240 |

Each row pools two passes in milliseconds after 60 warm-up frames.
The two single-frame columns are means over those passes. The GLES
outliers were on different frames (10045 and 10018). The slowest
measured frame with reuse took 32.164 ms. The two changes address rare
misses. GLES still finished 1.615 ms earlier on average in the reuse
series. Of that difference, 1.202 ms fell in the final completion wait
and 0.413 ms before it. Wait time includes work queued earlier and
cannot identify which GPU pass caused the difference.

### Diagnostic passes

`PROFILE_DRAWS=1` records monotonic wall time and calling thread CPU time
in ms. Each line starts with the clock and frame, followed by the whole
frame, geometry and target binding, config and vertex lookup, texture
access, texture GLSL, fragment lookup, catalogue lookup, packing and HUD,
decode within texture access, and render through submission. The last
three counters are pair misses, shader file reads and decoded RGBA bytes.
The diagnostic clocks added about 3.5 ms per frame in the preload series.
All frame times above exclude these passes.

In the first series the catalogue took 4.129 and 4.261 ms of thread CPU
time on 9966 and 9970, against 0.421, 0.423 and 0.420 on 9964, 9968 and
9972. Decode took 0.067 and 0.023 ms, less than the 0.160 ms on 9968.
Geometry took 1.960 and 1.416 ms. The fragment cache took 2.091 and
2.129 ms against about 0.8 ms on the neighbours. Preloading reduced
catalogue time to 2.677 and 2.721 ms. In the second series the same
phase fell from 2.674 and 2.751 ms to 0.892 and 0.888 ms with reuse.

### Reproduction and checks

Use the live target and the two-screen replay inputs above, including the
GLES *.live.rgba and Vulkan *.stream.rgba references. Place the executable
as preload-boss and reuse-boss in the isolated sequence folder. Run
`sh live.sh preload` and `sh live.sh reuse` separately from the shelf.
Each series runs GLES, A, B, B, A, GLES, then four profiled passes of
A, B, B, A and a separate image check of B. Copy each series' logs into
its own directory under build/vk/results. Run `python3 tools/linux/vulkan/live-report.py`
with that directory as argument.

Both series preserved the geometry and texture counters. All 180 upper
RGB images matched the original Vulkan draw trace in each verification.
The final RGB difference counts and maxima per frame agreed with the
earlier GPU-wait check. The upper screen still had 298 pixel positions
with a channel difference above two versus GLES, maximum 246. Lower
RGB matched exactly. The result applies only to this replay window
with its fixed catalogue and the experimental PanVK driver.

## GPU time by pass on the Plus, 2026-12-21

PanVK reported zero timestamp bits on the graphics queue. The Plus
kernel exposes per-client Panfrost engine counters in /proc/self/fdinfo
for both APIs. The diagnostic discovers the GLES client before Vulkan
starts, then identifies the second client by DRM client ID. Duplicate
file descriptors count once. `COUNT_GPU=1` samples both clients at frame
completion. `SPLIT_GPU=1` also waits for completion before and after each
DisplayTransfer. The GPU report checks the active framebuffer heights,
the order of transfers, which client did the work and whether any work
remained after the last copy. The bottom screen updates on odd frames.

The split passes include the cost of serializing work. Whole-frame
counters provide a cross-check without extra waits. Engine times may
overlap. Adding them would overstate elapsed time. The vertex/tiler
counter covers both stages, so it cannot tell which stage dominates.

| Pass | Samples | GLES vertex/tiler | Vulkan path vertex/tiler | GLES fragment | Vulkan path fragment |
| --- | ---: | ---: | ---: | ---: | ---: |
| Upper draws | 240 | 5.020 | 6.392 | 7.076 | 7.074 |
| Upper transfer | 240 | 0.049 | 0.054 | 0.547 | 0.543 |
| Lower draws | 120 | 0.329 | 0.329 | 2.016 | 2.016 |
| Lower transfer | 120 | 0.045 | 0.049 | 0.424 | 0.424 |
| Whole frame without intermediate waits | 240 | 5.224 | 6.650 | 8.829 | 8.818 |

Values are mean engine milliseconds per occurrence across two passes
of frames 9960–10079 after 60 frames of warm-up. Only the upper draws
use Vulkan. The remaining three passes use GLES in both paths.
The upper vertex/tiler difference was 1.359 ms during lightning and
1.397 ms during recovery. The whole-frame counter difference of
1.425 ms on this engine persisted without the diagnostic waits.

With counters off, the same runs took 26.336 ms for GLES and 28.119 ms
for Vulkan (p95 29.863 and 31.649 ms, zero samples over 1000/30 ms in
either case). Of the 1.783 ms gap, 1.253 ms fell in the completion wait.
The pass counters localize the extra GPU work. They do not measure how
much of it overlapped CPU work.

### Index only the two largest savings

The measured upper draws average about 38,200 submitted vertices per
frame in expanded form. Frame 9960 alone has 38,965 entries against
18,832 in the original captured spans. As a rough test, spreading the
1.37 ms difference across about 20,000 extra entries gives about 68 ns
per entry. The earlier linear-index experiment cost about 75 us per
indexed call. That suggested testing a threshold near 1,100 entries.
These estimates assume a linear cost and comparable draws. The replay
below rejects this threshold as an optimization.

`MIXED_INDEX=1` uses rebased 16-bit indices when the draw count exceeds
the inclusive index span by at least 1,100. Both the contiguous vertices
and indices fit in the original cache slot and share its invalidation.
The same two draws qualified on every measured frame, reducing the
vertex span by 3,620 entries per frame. Actual vertex shader invocation
counts are unknown. All other draws remain expanded.

| Path | Lightning | Recovery | Mean | p95 | Final wait | Upper vertex/tiler |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| GLES control | 27.829 | 23.497 | 26.313 | 29.870 | 13.371 | — |
| Vulkan expanded | 29.662 | 25.003 | 28.031 | 31.578 | 14.528 | 6.399 |
| Vulkan mixed | 29.812 | 25.167 | 28.186 | 31.701 | 15.171 | 7.083 |

The mixed path added 0.684 ms of upper vertex/tiler time. Without
intermediate waits the whole-frame vertex/tiler difference was still
+0.612 ms. End-to-end time increased by 0.155 ms on average, with both
paired runs slower. All three paths stayed below 1000/30 ms in all
240 timing samples each. Keep the expanded path. The experiment leaves
the relative costs of vertex fetch, shader work and tiling unresolved.

Upper RGB matched the Vulkan trace on all 180 frames. Both screens'
per-frame RGB difference counts and maxima against GLES were unchanged,
including the 298 upper pixel positions above two and zero lower
differences.

### Reproduction

Build the live target and copy it as gpu-boss and mixed-boss into the
isolated sequence directory with the earlier references. Run
`sh live.sh gpu` and `sh live.sh mixed` via the 3DS shelf. The script
checks that the kernel profiling switch starts at zero and restores
it on exit. Each series runs split and whole-frame counters on both
sides of the unprofiled A, B, B, A timing runs. The mixed series also
runs GLES before and after timing and verifies mixed output separately.
All endpoints showed 800 MHz with both cooling states at zero.

Keep gpu-*.log and mixed-*.log in separate directories. Run
`python3 tools/linux/vulkan/gpu-report.py` with each directory as argument.
The report validates frame identities, draw counts, panel cadence and
the attribution of work to DRM clients before pooling the two passes.

## Compact native vertex formats on the Plus, 2026-12-21

The captured upper draws used 15 combinations of array types, component
counts and fixed registers. `PACK_VERTEX=1` gives common layouts a second
Vulkan pipeline with the following inputs. The shader still receives
eight float vectors. Integer inputs retain their original magnitudes.

| Register | Offset | Vulkan format |
| --- | ---: | --- |
| 0 | 0 | R32G32B32_SFLOAT |
| 1 | 12 | R8G8B8A8_SSCALED |
| 2 | 16 | R8G8B8A8_USCALED |
| 3 | 20 | R16G16_SSCALED |
| 4 and 5 | 24 | R8G8B8A8_USCALED |
| 6 | 28 | R8G8B8A8_USCALED |
| 7 | 32 | R8G8B8A8_USCALED |

The packer accepts a fixed input only when its four float components
match (0, 0, 0, 1) exactly. Registers 4 and 5 must both be that constant
and share four bytes. Missing byte components get the same zeroes and
one as the float path. All other layouts retain the original 128-byte
float record. Each cache slot remembers its format and is recycled only
for that format. The index order, shader sources, sampler bindings,
instancing and asynchronous handoff stay as in the reuse experiment.

`PAD_VERTEX=1` with packing on places the same 36 bytes at 128-byte
intervals. Comparing this control with the compact path isolates the
effect of stride with the same vertex formats, pipeline choices and cache
decisions. Comparing either with the float path includes those changes.

### Coverage and timings

Of 4,585,550 submitted vertices per measured pass, 4,137,766 (90.2 %)
used the compact format. At the requested strides the nominal span
fell from 586,950,400 to 206,275,928 bytes (64.9 % less). This counts
repeated draws of cached vertices. Actual memory traffic was not
measured. The high-water mark in the geometry arena fell from 5,033,472
bytes in the padded control to 1,817,152 bytes compact. Both still
reserve the same 8 MiB arena. All variants rebuilt 51,668 vertices per
measured pass. The format-specific slots shifted one 36-vertex rebuild
from 9966 to 9974 relative to the float path.

The timings below are milliseconds for two passes of frames 9960–10079
on the Plus, after 60 frames of warm-up per pass. Lightning ends at
10037. The last column times Vulkan command recording through semaphore
export. It is included in the mean.

| Path | Lightning | Recovery | Mean | p95 | Maximum | Final wait | Record and submit |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| GLES | 27.890 | 23.565 | 26.376 | 29.910 | 30.930 | 13.297 | — |
| Vulkan float, 128 bytes | 29.813 | 25.085 | 28.158 | 31.664 | 32.137 | 14.553 | 4.482 |
| Vulkan native, padded to 128 | 29.974 | 25.132 | 28.279 | 31.826 | 32.245 | 14.394 | 4.665 |
| Vulkan native, 36 bytes | 29.645 | 24.888 | 27.980 | 31.592 | 31.990 | 14.181 | 4.627 |

The compact path saved 0.299 ms against padding and 0.178 ms against
float. In the two individual passes it beat float by 0.206 and 0.150 ms.
The final wait fell by 0.372 ms against float, while recording through
submission grew by 0.145 ms. GLES still finished 1.604 ms earlier on
average. All four paths stayed under 1000/30 ms in every measured sample.

### GPU counters and reproduction

Isolated upper vertex/tiler time averaged 6.388 ms for float, 6.276 ms
for padded and 6.038 ms for compact. Upper fragment time was 7.068,
7.065 and 7.056 ms respectively. With no intermediate waits the Vulkan
client's vertex/tiler time was 6.469, 6.322 and 6.076 ms. A smaller
stride helps, but only explains part of the gap to GLES.

Build the live target and copy it as packed-boss into the isolated
sequence folder. Run `sh live.sh packed` through the shelf. Keep the
packed-*.log files together and pass their directory to
`python3 tools/linux/vulkan/gpu-report.py`. Each counter series runs
float, padded and compact, then reverses the order on the second pass.
The timing series uses that same order with GLES at both ends and kernel
profiling off. Separate verification passes check compact and padded
against the existing Vulkan and GLES references.

Both verification passes matched the original Vulkan upper RGB on all
180 frames. Against GLES the per-frame difference counts and maxima
matched the reuse run, including 298 upper pixel positions above two,
maximum 246, and zero lower differences. Host checks also decoded the
packed inputs of 84 rebuilt meshes back to float and compared all
34,960 records byte for byte with the original expansion. The device
runs used 800 MHz GPU with both cooling states at zero at all endpoints.
The prototype still uses the fixed replay catalogue, with GLES for the
lower panel and both transfers. These timings exclude the guest CPU,
audio and final presentation.

## Vertex specialization and command reuse on the Plus, 2026-12-21

These tests use the same two-screen replay, 36-byte fast path and
asynchronous DMA-BUF handoff. Every pass restores the state before
9900. Timings pool frames 9960–10079 from two passes in opposite order,
with GLES at the ends. Each total includes glFinish and the Vulkan
submission fence where applicable. Image checks, diagnostic counters,
file input, shader catalogue loading and pipeline construction are
outside the timings. All samples below are milliseconds.

### Vertex programs

The generator inspects the captured uniform blocks per program and
specializes only the bits that agree across the capture. The first
variant fixes the comparison of c93.xy with c89.w and the invariant
boolean tests where possible. Each live draw checks these assumptions
before batching. A mismatch stops the replay with the shader ID.

Each row adds one change. The last two columns come from separate
whole-frame DRM counter passes on the Vulkan client. Those engines can
overlap. Record and submit measures wall time through sync_file export.

| Path | Mean | p95 | Record and submit | Vertex and tiler | Fragment |
| --- | ---: | ---: | ---: | ---: | ---: |
| GLES | 26.317 | 29.810 | — | — | — |
| packed | 27.972 | 31.505 | 4.634 | 6.070 | 7.062 |
| branch | 26.998 | 30.319 | 4.576 | 5.256 | 7.083 |
| vary | 24.136 | 27.470 | 2.859 | 4.255 | 6.946 |
| address | 24.086 | 27.457 | 2.828 | 4.122 | 6.937 |
| math | 24.069 | 27.597 | 2.869 | 4.111 | 6.933 |

Removing vertex outputs unused by each fragment shader gave the biggest
gain. The five calls to the bone transform supply identical address
lanes. Reusing the three matrix rows for both position and normal retains
MOVA, the byte wrap and out-of-range values. Replacing the zero times
infinity handling with boolean selects saved only 0.017 ms on average,
less than the pass variation, with a higher p95. The next series uses
`address`. One packed sample took 35.542 ms. All specialized paths stayed
below 1000/30 ms after warm-up.

### Reusing command buffers

A recording matches only when ownership acquisition and the ordered list
of mesh offsets, material slots, vertex formats, counts, index offsets
and uniform offsets match. Pipelines, descriptor sets, attachments and
buffer handles stay fixed. Each frame still updates inputs and submits
the full render pass. The previous submission finishes before rewriting
mapped memory or resetting a command buffer.

| Path | Mean | p95 | Record and submit | Hits per 120 frames |
| --- | ---: | ---: | ---: | ---: |
| GLES | 26.217 | 29.651 | — | — |
| address | 24.176 | 27.502 | 2.853 | 0 |
| keep last recording | 23.071 | 25.350 | 1.657 | 60 |
| pair, two most recent recordings | 22.470 | 25.065 | 1.292 | 77 |
| refit, also refresh eligible meshes in place | 22.509 | 25.201 | 1.266 | 79 |

With two recordings, a hit took 0.396 ms through submission and a miss
2.895 ms. Refreshing 198 eligible mesh slots bought two more hits per
pass without improving either total mean or p95. Leave refit off.

### Direct shader selection

The upper pass can now select a shader pair from vertex program and
output mapping, texture coordinates, combiner stages, alpha and fog
state. It matches generated source to the catalogue on first use and
avoids constructing a GLES program for the upper draw. A separate
`COMPARE_KEYS=1` pass checked input masks and shader IDs against the GLES
lookup on every draw. Command hits stayed identical frame by frame.

| Path | Lightning | Recovery | Mean | p95 | Maximum |
| --- | ---: | ---: | ---: | ---: | ---: |
| GLES | 27.767 | 23.493 | 26.271 | 29.727 | 30.595 |
| packed | 29.577 | 24.844 | 27.920 | 31.366 | 31.922 |
| pair | 24.156 | 19.547 | 22.543 | 25.150 | 27.370 |
| native | 22.710 | 18.742 | 21.321 | 23.706 | 24.842 |

Direct selection saved 1.222 ms. The final wait averaged 12.130 ms for
both pair and native. The remaining wait includes GLES work and Vulkan
completion and cannot be attributed to one shader stage.

### Narrow texture coordinates and invariant vertex uniforms

Starting from native, `uv` narrows texture-coordinate varyings to two
components where the fragment shader reads only x and y. Independently,
`fold` replaces direct references to bitwise invariant c89–c95 vectors
with their exact bits. The generator found 203 invariant vectors across
33 pairs. The runtime compares all four words of each specialized vector
on every draw. Dynamic indexing still uses the original uniform block.
The `both` variant combines the two changes.

| Path | Lightning | Recovery | Mean | p95 | Maximum | Final wait |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| GLES | 27.830 | 23.433 | 26.291 | 29.849 | 30.519 | 13.312 |
| native | 22.469 | 18.625 | 21.124 | 23.510 | 24.449 | 12.081 |
| uv | 22.370 | 18.535 | 21.028 | 23.420 | 24.331 | 12.068 |
| fold | 22.255 | 18.390 | 20.903 | 23.280 | 24.335 | 11.769 |
| both | 21.977 | 18.144 | 20.636 | 23.099 | 23.685 | 11.724 |

The combined path averaged 20.633 and 20.638 ms in the two passes.
It saved 5.655 ms (21.5 %) relative to GLES in this series. The same
46,404 source draws became 24,682 API draws per measured pass. Of
4,585,550 submitted vertices, 51,668 required rebuilding. All four
Vulkan variants reused the same 77 recordings per 120 frames.

Neither GLES nor the combined path exceeded 1000/30 ms after warm-up.
Including warm-up, they averaged 28.323 and 22.416 ms respectively.
Frames 9900 and 9901 missed the budget in both runs of each path.
The maxima including those frames were 249.551 and 103.767 ms.
These are the first frames after restoring renderer state.

### Checks and reproduction

All eleven new variants matched the original Vulkan upper RGB in
each of 180 frames. Against GLES, upper RGB differed at 779,057 of
69,120,000 pixel positions, 298 by more than two levels, maximum 246.
Per-frame counts and maxima matched the packed control. Lower RGB
matched GLES exactly. GPU endpoints showed 800 MHz and zero cooling
states. PanVK is experimental on this device. The result covers the
upper Vulkan pass with GLES lower draws and both GLES transfers.
The catalogue is specific to the captured window. These measurements
exclude the guest CPU, audio, KMS and frame pacing.

Use the existing two-screen capture, references and private driver
setup. From the repository root, with CC and CXX set for ARM64, run

```sh
python3 tools/linux/vulkan/shaders.py sequence
python3 tools/linux/vulkan/vertex.py
python3 tools/linux/vulkan/vertex.py extra
sh tools/linux/vulkan/build.sh live
```

Generate shaders and guards from the same capture. Copy the complete
build/vk/sequence/vsbench directory with the matching assets. The
generator reads frames.dat on the host. The live replay on the device
still derives draws from replay.dat. For each of `vertex`, `commands`,
`native` and `extra`, copy live-boss as NAME-boss in the isolated
sequence directory. Launch `sh live.sh NAME` through the 3DS shelf.
Keep NAME-*.log together and run
`python3 tools/linux/vulkan/gpu-report.py build/vk/results/NAME`.
The extra series selects the fastest tested combination as `both`.
For a single pass in the same driver environment use

```sh
DMA_RGBA=1 DMA_SYNC=1 PRELOAD_GLSL=1 REUSE_VERTEX_GLSL=1 PACK_VERTEX=1 \
  VS_BENCH=both KEEP_COMMANDS=1 SECOND_COMMAND=1 NATIVE_KEYS=1 ./extra-boss vk
```

## Both screens and DisplayTransfers on the Plus, 2026-12-21

The dual path runs the same PICA session without opening an EGL context.
It handles both sets of draws, depth, texture sampling and DisplayTransfers
in Vulkan. It has no DMA-BUF handoff, GL upload or GL completion wait.
Each screen has a colour and depth target and two independent display
images. The lower pass adds four material combinations and four textures
to the upper catalogue. Both lower programs match upper shader sources
and pass the live specialization checks.

At the Plus 2x setting the draw targets are 480 by 800 and 480 by 640 in
the game's rotated axes. A full-screen triangle fetches one source texel
per output pixel, reverses row order and sets alpha to one. The upper
target already accounts for the guest's horizontal downscale. Each
transfer uses the actual destination address. FBINFO selects the *other*
buffer in this window. A first display of an address without a previous
transfer expands BGR8 from the restored state at 2x. The lower screen
gets nine draws and a transfer on odd frames. Its visible image persists
on even frames. The verification pass reads the selected images on all
180 frames, including the held ones. It also checks the new upper transfer
against the corresponding Vulkan draw trace after undoing the row flip.

### Timing results

Each series restores the same state before 9900, warms up for 60 frames
and measures 9960–10079 twice in reverse order, with GLES at the ends.
All values below are milliseconds through GPU completion. The first
series changes the lower draws and both transfers together. The hybrid
control is the previous best path, named `both` for its two vertex
optimizations.

| Series and path | Lightning | Recovery | Mean | p95 | Maximum |
| --- | ---: | ---: | ---: | ---: | ---: |
| First, GLES | 27.682 | 23.446 | 26.199 | 29.689 | 30.137 |
| First, hybrid | 22.001 | 18.194 | 20.669 | 22.990 | 23.720 |
| First, dual | 21.299 | 17.614 | 20.010 | 22.289 | 23.355 |
| Second, GLES | 27.667 | 23.433 | 26.185 | 29.621 | 29.976 |
| Second, dual | 21.384 | 17.697 | 20.094 | 22.295 | 23.432 |
| Second, early | 21.244 | 17.559 | 19.955 | 22.119 | 23.442 |

The first series saved 0.659 ms over the hybrid. The second isolates
submission order. The dual path queues the draws and transfers together.
The early path submits the upper draw and transfer when the lower draw
list begins. The CPU can then prepare lower inputs while the GPU works.
Uniform ranges are separate. Mesh slots used in the current frame cannot
be recycled. Both submissions use one queue and the final fence covers
both. Upper and lower draw recordings hit 77 of 120 and 58 of 60 times
per measured pass. Both paths issued 24,682 upper and 540 lower draw
calls plus 180 transfer draws per measured pass.

On frames that updated both screens, early submission reduced the mean
from 20.419 to 20.121 ms and the final wait from 13.223 to 12.866 ms.
On upper-only frames the means were 19.768 and 19.789 ms. The two early
passes averaged 19.960 and 19.949 ms. Together they saved 6.230 ms
(23.8 %) relative to their GLES control. All paths met the 1000/30 ms
budget for all 240 warmed samples. Including warm-up, GLES averaged
28.245 ms with misses at 9900 and 9901 in each pass. Early averaged
20.982 ms with one miss at 9900 in each pass, maximum 49.544 ms.

### Verification and limits

All 180 new upper transfers matched the original Vulkan RGB trace on
the Plus. For the upper images selected by FBINFO the per-frame RGB
counts and maxima against GLES matched the hybrid. Of 69,120,000 pixel
positions, 779,057 differed, 298 by more than two levels, maximum 246.
On the lower screen 3,172,492 of 55,296,000 positions differed by one
level at most. Both submission orders gave identical difference counts
and maxima on every frame. The host software runs also matched the
upper trace and stayed within one level on the lower screen.

All trial endpoints reported 800 MHz GPU clocks and zero cooling states.
The experimental PanVK driver and the fixed replay catalogue remain
limitations. This path supports the observed transfer sizes, buffer
history and texture set. It has no general VRAM write-back or panel
presentation. Input file reads, initial pipeline and texture setup,
verification, guest execution, audio, KMS and refresh pacing are excluded.
The installed game still uses GLES.

### Reproduce the two-screen trials

Start with the existing sequence capture and specialized shaders above.
With the host PICA libraries built, run the first two commands on the
host. Use the ARM64 Linux compiler settings for the live build.

```sh
sh tools/linux/vulkan/capture.sh lower
python3 tools/linux/vulkan/pack.py dual
sh tools/linux/vulkan/build.sh live
```

Add dual.dat, 0.vert.spv and 0.frag.spv from build/vk/sequence to the
isolated device sequence directory. Keep assets.dat for the hybrid and
the existing *.live.rgba and *.stream.rgba references for verification.
Copy the live binary as dual-boss and early-boss. Launch `sh live.sh dual`
and then `sh live.sh early` through the 3DS shelf. Collect each prefix's
logs in its own directory. From the repository root run

```sh
python3 tools/linux/vulkan/dual-report.py build/vk/results/dual
python3 tools/linux/vulkan/dual-report.py build/vk/results/early
```

For the fastest measured pass alone in the same private driver environment
use

```sh
DUAL_SCREEN=1 SUBMIT_FIRST=1 PRELOAD_GLSL=1 REUSE_VERTEX_GLSL=1 \
  PACK_VERTEX=1 VS_BENCH=both KEEP_COMMANDS=1 SECOND_COMMAND=1 NATIVE_KEYS=1 \
  ./early-boss vk
```

## Linux player with game logic and sound on the Plus, 2026-12-21

`game-build.sh` builds one Linux player with two paths selected at process
start. Both run the ARM guest, DSP, ALSA, normal frame queue, panel scaling,
rotation and KMS page flips. The Vulkan path handles the live PICA draws,
texture sampling and both DisplayTransfers. EGL imports two DMA-BUFs per
screen. The existing GLES pass still presents those textures on the panels.
GLES is also the available control in the same executable. None of the
experiment flags are enabled by the release build.

The player consumes the records produced by this guest, including steps
where the guest decided to omit the extra picture. It uses no prerecorded
draw stream. The shader, texture and material catalogue still comes from
the captured fight. The Vulkan path only accepts records 9901–10079 in
order and the supported resources, geometry and transfers. It runs once
per process with the private experimental PanVK driver. Initialization,
shader compilation and state restore are outside the warm measurements.
This is a test of a short encounter in the running game. General game
coverage, arbitrary save loads and long runs remain untested.

### Reproduce the player trials

Start from the two-screen trials above. Use the same guest, game revision,
recording (20261221-024458), original state before 9001 and complete
capture from that state. Save the guest with capture enabled so that the
restored boundary has the recording state. Save the renderer before
applying record 9901. Use fresh output paths for a new set of files.

```sh
set -eu
g=build/vk/game
state=build/plus-runs/flash/states/boss
mkdir -p "$g/fresh" "$g/records"
rc=0
sh tools/run-guest.sh build/import/code.elf 300 build/guest/guest \
  --romfs build/import/romfs.bin:0:469812208 --save-dir "$g/fresh" \
  --frames 9910 --capture "$g/records" \
  --input-script build/plus-runs/flash/play.input --lever 1032 \
  --state-load "$state" --state-save-at 9900 "$g/withcap" \
  >"$g/withcap.log" 2>&1 || rc=$?
test "$rc" = 4
LIBGL_ALWAYS_SOFTWARE=1 build/pica-replay digest build/vk/cap \
  --load "$state/renderer.bin" --save 9901 "$g/withcap/renderer.bin"
bash tools/linux/vulkan/game-build.sh
```

Set CC and CXX to compilers targeting aarch64 Linux with the Linux
player's sysroot, libdrm include directory and Vulkan headers. The
cross-build used Clang, LLD and GAME_LDFLAGS with the directory of the
ARM64 libvulkan.so.1. On the Plus, use the existing private sequence
directory, live-libs and shader files. Put the new state at
`/data/okarina/replay/vk21/game/states/boss`, and the matching guest,
code.elf and play.input under `game/`. Keep a private warm shader cache.
The runner expects the single matching CCI on the 3DS shelf and uses
the RomFS offsets for this image. It creates a separate save per trial.
Its guest wrapper adds the input script after state selection.

Place okarina-linux and game.sh under a fresh `game/TAG/`. Use the 3DS
shelf to launch the following command with that tag. Use another tag for
each series. Read progress.log through the final finished line, then copy
it and the trial subdirectories to the host. Include the two shot trials
only for the separate pixel comparison.

```sh
cd /data/okarina/replay/vk21/game
sh TAG/game.sh TAG glbase1 ovbase1 ovbasekeep1 glbasekeep1 \
  glbasekeep2 ovbasekeep2 ovbase2 glbase2 \
  ovbase3 glbase3 glbasekeep3 ovbasekeep3 \
  ovbasekeep4 glbasekeep4 glbase4 ovbase4 glbasekeepshot ovbasekeepshot
```

The gl prefix selects GLES. The vk prefix selects Vulkan with a wait
before decoding. The ov prefix selects Vulkan with alternating mapped
uniform banks. The latter waits for the last submission and panel reads
before recording the first transfer. The mesh allocator already retains
both generations. A skipped intermediate record retires the previous
submission before the next bank reuse. Both Vulkan variants submit the
first screen while decoding the second.

Use base for 30 Hz (lever 56), otherwise adaptive extra pictures are
enabled (lever 1080). Add keep for the 30 Hz test that retains each
changed picture even if two more guest records are waiting. Add fixed
after keep to prevent a submission one refresh earlier than the two-tick
target. The shot suffix requests panel readback starting at 9981. The
report excludes these runs. For example, the adaptive confirmation order
was `gl1 ov1 ov2 gl2 ov3 gl3 gl4 ov4`.

```sh
python3 tools/linux/vulkan/game-report.py build/vk/results/game/{keep,paced,confirm}
```

The report pools the intervals ending at guest records 9960–10069 on
each panel. This leaves 59 records for warm-up and ten for outstanding
flips. The split between lightning and recovery is at 10038. Actual
presentation times come from KMS. Rates count new pictures per elapsed
second. The 1 and >2 columns count upper intervals of one refresh and
more than two refreshes respectively. The silence column is mean ms
per run in the player's partial MEASURE window including startup. Warm
is the mean ms inserted between the samples at 9959 and 10069. Step
sums the render thread's elapsed processing of each pair of guest records,
including any inline fence waits and excluding presentation. The guest,
audio and asynchronous GPU work can overlap it. Queued counts changed
records with at least two successors waiting. The first exploratory
batches predate the per-record samples and omit these last columns.

### Player results

Each row pools four trials. All measured endpoints reported the
performance governor, 800 MHz GPU and zero cooling states. The first
30 Hz comparison kept the player's original skip rule. The guest draws
90 pictures per screen in the entire run. In the Vulkan control 215 of
220 warm changes had two or more records queued. Without the new 30 Hz
rule the player often skipped a change and its repeat. The following
change could replace it before either reached the panels. The GPU had
already received all the work. On unchanged records the original overlap
test also spent time waiting for the previous submission.

| 30 Hz test | Top Hz | Lower Hz | Top intervals >2 refreshes | Processing ms/step | p95 ms/step |
| --- | ---: | ---: | ---: | ---: | ---: |
| GLES, original skip | 27.94 | 28.00 | 55/203 | 16.64 | 20.42 |
| Vulkan overlap, original skip | 15.47 | 15.44 | 109/114 | 23.67 | 26.77 |
| GLES, keep changes | 30.00 | 30.00 | 0/220 | 15.76 | 18.12 |
| Vulkan overlap, keep changes | 30.41 | 30.34 | 0/220 | 10.73 | 12.97 |
| GLES, keep changes and fixed spacing | 30.00 | 30.00 | 0/220 | 15.94 | 18.44 |
| Vulkan overlap, keep changes and fixed spacing | 30.00 | 30.00 | 0/220 | 10.65 | 12.98 |

The first four lines are from keep and the last two from paced. Keeping
changes alone let six upper intervals shrink to one refresh in each
series, accounting for the apparent rate above 30. The fixed cadence
kept all 220 intervals on each panel at two refreshes for each renderer.
The render thread needed 5.29 ms less per step on average with Vulkan
(33%). Time spent waiting in presentation is outside this figure. The
warm section had zero inserted silence. The partial MEASURE window
including startup had 27.83 ms mean silence with GLES and 22.89 ms with
Vulkan at fixed spacing. The two pacing flags are experiments on this
state. Keeping every change under sustained overload could hurt audio.
There is no general change to the player's skip rule.

In adaptive mode (overlap series) GLES, serial Vulkan and overlapping
Vulkan gave 38.68, 37.26 and 38.68 upper pictures/s. In the confirmation
series GLES gave 38.95 and overlapping Vulkan 37.99. Both ranged from
36.88 to 39.82 across runs. During lightning the confirmation gave 36.92
and 36.54, then 43.94 and 41.57 in recovery. The lower panel stayed near
30 Hz. Neither lost sound in the warm section. No sustained 60 Hz or
repeatable advantage in visible rate was established. The number of
intermediate pictures depends on the guest's assessment of available
time, sound reserve and queue pressure.

Separate 30 Hz keep trials requested both panels at 9981. Of 786,432
positions per panel, eight on top differed from GLES by more than two
RGB levels (maximum 54) and none on the bottom (maximum one). The
adaptive Vulkan shots with and without overlap were byte-identical.
These are spot checks. The host two-screen software replay also retained
the original transfer, selection and RGB comparison logs across all 180
records. No game files or captures belong in the repository.

## Idle records and extra pictures on the Plus, 2026-12-21

A guest record with no draws used to wait for the preceding Vulkan
submission. It advanced the uniform bank and mesh age even though it
consumed neither. With DEFER_IDLE the two banks and mesh retention
advance on records containing draws. The player remembers the last
destination for each screen across idle records. It still waits if FBINFO
selects a pending write, before recording new commands, before reusing
upload storage and on exit. This allows decoding of the next set of
draws to overlap the previous GPU job even across a skipped extra picture.

The second change is in the experimental guest. During recovery the
normal policy allows a picture on alternate steps when the Plus has
11 to 16 unread audio blocks and render CPU share is below 90%. The
ready policy checks these conditions on every step. The camera, game
clock, CPU, low audio and ordinary clear-queue checks stay in place.
An extra picture still requires another draw of the scene by the game.

### Measurements

Same state, input, 2x resolution, ALSA and panel timestamps as in the
player trials. The table uses four runs per row in interleaved order
(stepfinal). Each run contributes 55 warm logic steps from the first
attack. A full queue means three guest records outstanding at the start
of the draw decision. Delay starts at publication of the record and ends
at the upper KMS flip. It excludes time before publication, including
any earlier input handling.

| Path | Top Hz | Lightning | Recovery | Lower Hz | Extra draws | Full queue | Delay ms | Top gaps ≥50 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| GLES alternate | 39.00 | 36.92 | 44.06 | 30.07 | 66 | 134 | 83.49 | 0 |
| Vulkan alternate | 38.63 | 37.11 | 42.38 | 30.00 | 62 | 219 | 88.00 | 0 |
| Vulkan alternate, defer idle waits | 44.18 | 43.84 | 45.00 | 30.21 | 102 | 133 | 80.90 | 0 |
| GLES ready | 41.41 | 40.13 | 44.53 | 30.07 | 82 | 148 | 85.44 | 3 |
| Vulkan ready, defer idle waits | 49.59 | 47.65 | 54.33 | 30.07 | 145 | 143 | 79.66 | 0 |

Deferring the wait alone raised Vulkan from 38.63 to 44.18 with the
original rule. Changing the guest rule as well reached 45.69–52.91
across runs, against 40.18–42.54 for GLES with that rule. With both
changes, game steps drawing twice averaged 35.53 ms between starts
(19.05 ms guest thread CPU), against 28.73 ms (13.42 ms CPU) with one
draw. Sustained 60 Hz would require a two-picture step every 33.33 ms.
The warm section had zero silent samples. Partial MEASURE windows
including startup averaged 9.06 ms of inserted silence for the combined
Vulkan variant and 21.11 ms for GLES ready.

Three paired experiments isolated other effects.

- In slots, copying the record to free the shared slot early raised
  Vulkan's mean delay from 88.02 to 95.55 ms at 41.09 and 41.28 Hz
  respectively, two runs per variant. The copy stays off.
- In defer, with ready in both arms, only delaying the idle wait raised
  Vulkan from 40.91 to 47.53 Hz and reduced mean delay from 88.23 to
  81.64 ms, four runs each.
- In reserve, lowering the recovery threshold from eleven to nine audio
  blocks only when the queue was full gave 48.03 Hz against 48.16 and
  introduced one three-refresh gap, four runs each. Keep eleven blocks.

### Reproduce the adaptive comparison

Use the player setup above. Add the instrumented guest to each new tag.
The regular guest and the installed player remain in place.

```sh
BOSS_GAME=1 sh tools/build-guest.sh build/vk/game/instrumented
cp build/vk/game/instrumented/guest build/vk/game/step-guest
```

Copy step-guest alongside the two player files. On the Plus the five
arms in the table are gltrace, ovtrace, ovtraceidle, glready and
ovreadyidle. The trace and ready names select the same binary. Use copy
with ready for early release and readyshortidle for the reserve trial.
Use the shelf as above with a new tag for each batch.

```sh
sh TAG/game.sh TAG gltrace1 ovtrace1 ovtraceidle1 glready1 ovreadyidle1 \
  ovreadyidle2 glready2 ovtraceidle2 ovtrace2 gltrace2 \
  glready3 ovreadyidle3 gltrace3 ovtrace3 ovtraceidle3 \
  ovtraceidle4 ovtrace4 gltrace4 ovreadyidle4 glready4
```

For a separate image check, use a fresh tag with decisions.txt from
the first ovreadyidle trial. This fixes the 90 decisions so that pixel
readback stalls cannot change the chosen poses. Run the following in
the private game directory with TAG set to the new directory name.

```sh
awk '/^STEP / {printf "%s", $7} END {print ""}' \
  stepfinal/ovreadyidle1/guest.log >"$TAG/decisions.txt"
sh "$TAG/game.sh" "$TAG" ovproof ovproofidle
```

Include decisions.txt when collecting this trial. Run game-report.py
on the collected folders. The proof pair checks the recorded decisions
and compares FNV-1a hashes of the selected RGBA textures before the
final GLES blit. All 358 hashes matched between Vulkan with and without
the idle wait across 179 records including 48 intermediate draws.
This checks the synchronization change for those poses. It cannot
establish visual equivalence to GLES or correctness in other scenes.

### Confirmation

The stepcheck run used the final binaries with image readback disabled.
Four more trials each gave 48.35 upper pictures/s with Vulkan ready and
deferred waits and 41.92 with GLES ready. The 30 Hz control used the
experimental keep and fixed flags, two runs per path. GLES and Vulkan
with deferred waits both held 30.00 Hz on both panels with no warm
silence. To reproduce the confirmation and the pooled comparison, use
the same shelf procedure and then run the report on the host.

```sh
sh TAG/game.sh TAG glready1 ovreadyidle1 ovbasekeepfixedidle1 glbasekeepfixed1 \
  glbasekeepfixed2 ovbasekeepfixedidle2 ovreadyidle2 glready2 \
  ovreadyidle3 glready3 glready4 ovreadyidle4
python3 tools/linux/vulkan/game-report.py --pool build/vk/results/game/{stepfinal,stepcheck}
```

Pooling both adaptive series by completed upper intervals gives 48.97
pictures/s for Vulkan and 41.66 for GLES with ready in both. During the
flash the rates were 46.78 and 39.93, then 54.33 and 45.88. The lower
panel averaged 30.07 Hz in both. Of 715 upper intervals on Vulkan none
lasted three refreshes or more. Three of 609 did on GLES. The mean
publish-to-flip times were 80.31 and 85.46 ms. Both paths recorded zero
silence in the warm section, with 6.37 and 20.73 ms respectively in
the partial measurement including startup. All trials ended with no
ALSA xruns. The results describe one short state and its recovery, with
no evidence yet for sustained performance over a full fight.

## Rendering directly to the shared images on the Plus (2026-12-21)

The same short state, player and 9960–10069 window as above. Each row
compares four trials per arm with the same instrumented guest, recovery
on every eligible step and deferred Vulkan waits. Rates are upper KMS
pictures/s, including the recovery. The control in each row ran in the
same batch as the change.

| Batch | Control | Change | Control FPS | Changed FPS |
| --- | --- | --- | ---: | ---: |
| margin | 11 ms queue margin | 4 ms | 48.65 | 54.14 |
| direct | 4 ms, separate transfers | 4 ms, direct | 53.68 | 57.24 |
| lead | direct, 4 ms | direct, 2 / 6 ms | 58.07 | 57.80 / 56.72 |
| dreserve | direct, 4 ms | allow nine blocks on a full queue | 57.25 | 57.94 |
| dtune | direct, 4 ms | Cortex-A55, O3 and ThinLTO | 57.37 | 57.66 |
| dlite | direct, 4 ms | omit stage and late diagnostics | 56.28 | 56.68 |
| dsharp | direct, 4 ms | nearest-only fragment shader | 57.51 | 57.53 |

The margin affects the decision to skip a picture and the refresh chosen
for a swap. With 4 ms, mean time from publication to upper flip fell
from 78.39 to 69.76 ms in margin. The direct path then saved a transfer
draw and a full image write and read per changed screen. In direct,
publication to upper flip fell from 70.89 to 67.98 ms. During the flash
alone the two paths delivered 52.45 and 56.50 pictures/s.

The destination address of each validated DisplayTransfer now selects
the Vulkan colour attachment. The recording key includes the destination
slot. Each command acquires and releases that shared image, using the
screen's depth attachment as before. The separate transfer commands
are omitted. The last GLES blit reverses the rows during rotation and
forces opaque alpha. The first upload of a saved BGR image uses the
same orientation. Only the sharp filter is supported in this path.
The control resources are still allocated at startup.

In proofdirect, ovproofidle and ovproofidledirect replayed the same
90 decisions from stepfinal with 48 extra draws. All 358 selected
textures matched after converting the direct images to display row
order and opaque alpha for the hash. Both 1024×768 output captures at
the 9981 shot trigger also matched byte for byte with interpolation off.
These comparisons are between the two Vulkan paths.

From lead onward the report also compares each panel's actual flip
with its target. Late means more than half a refresh late. Shorter and
longer compare elapsed refreshes with the distance between guest records.
An interval can meet its target even if a picture was skipped. In dreserve
the minimum unread sound fell from nine blocks to five, and 29 of 422
upper pictures were late compared with 10 of 416. Keep the original
reserve. The dtune and dlite differences were smaller than the variation
between runs. Keep the O2 build and the same diagnostics for both APIs.

The shorter shader in dsharp also matched both captures, but the
upper target was missed 46 times out of 419 against zero out of 416.
There was no useful gain in frame rate.

### Reproducing the trials

Use the player setup above with step-guest and game.sh. A name with
margin sets 4 ms, near 2 ms, medium 6 ms and wide 8 ms. The default is
11 ms at this scale. Append direct to an ov name to render into the
panel images. Append sharp to test just the nearest fragment shader,
or light for profile-off 15 instead of 5. For dtune save the regular
executable as base-linux and rebuild with TUNE_PLUS=1 and Clang/lld.
Copy both binaries to the trial folder. The std suffix selects base-linux.
Return to the normal build for the other experiments. For each pair
run A1 B1 B2 A2 B3 A3 A4 B4 with the respective names in place of A
and B. The four-way comparison in dfinal used this order.

```sh
sh TAG/game.sh TAG glready1 glreadymargin1 ovreadyidle1 ovreadyidlemargindirect1 \
  ovreadyidlemargindirect2 ovreadyidle2 glreadymargin2 glready2 \
  ovreadyidle3 ovreadyidlemargindirect3 glready3 glreadymargin3 \
  glreadymargin4 glready4 ovreadyidlemargindirect4 ovreadyidle4
```

| dfinal, four trials per arm | Upper FPS | Flash | Recovery | Lower FPS | Upper p95 ms | Publication to flip ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| GLES, 11 ms | 39.82 | 38.46 | 43.12 | 29.93 | 33.39 | 88.19 |
| GLES, 4 ms | 42.99 | 39.36 | 52.20 | 30.34 | 33.35 | 82.64 |
| Vulkan, separate transfers, 11 ms | 48.22 | 45.29 | 55.31 | 30.21 | 33.34 | 79.33 |
| Vulkan, direct, 4 ms | 57.67 | 56.91 | 59.53 | 30.14 | 16.72 | 66.18 |

With direct output 405 of 422 upper intervals lasted one refresh and
17 lasted two. Eight missed their target. Timing begins after the
guest publishes the record, so this is only part of input latency.
The late counts can include consecutive pictures after one delay.

### Sound buffer experiment

The default ring high-water mark is 16 DSP blocks, with a 40 ms ALSA
buffer. Each block holds 160 samples at 32728 Hz. The room suffix
raises the ring mark to 18, keeping the recovery threshold at eleven
blocks in the experimental guest. The split suffix changes the ALSA
buffer to 30 ms. Together they move about 10 ms into the ring with
almost the same total capacity. Check the actual ALSA buffer size
and write period in the log. This experiment measures the ring and
KMS intervals, without a measurement of speaker latency.

In droom, four runs each of ovreadyidlemargindirect, the same name
with room, and with roomsplit yielded 57.52, 56.96 and 57.50 upper
pictures/s. There were 20/417, 18/413 and 0/415 late upper pictures.
In dcheck, the repeat with roomsplit missed 8/416 upper targets at
57.38 pictures/s. The normal buffers missed 7/415 at 56.98 pictures/s.
Keep the normal buffers. The first run's perfect timing did not repeat.

### Confirmation with the normal buffers

Run dcheck with four trials each of glreadymargin,
ovreadyidlemargindirect and ovreadyidlemargindirectroomsplit, in that
order, then reversed, then the second, third and first, then the reverse
of that order. Pool the same settings across both batches.

```sh
python3 tools/linux/vulkan/game-report.py --pool build/vk/results/game/{dfinal,dcheck}
```

| Eight trials, 4 ms | Upper FPS | Flash | Recovery | Lower FPS | Single-refresh upper intervals | Upper intervals over two refreshes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| GLES | 43.52 | 39.87 | 52.71 | 30.31 | 392/631 | 0 |
| Vulkan direct | 57.33 | 56.33 | 59.76 | 30.17 | 798/837 | 0 |

Of those upper pictures, 28 on GLES and 15 on Vulkan arrived late.
The lower screen had 15 and four intervals over two refreshes in
440 intervals each. Mean time from publication to the upper flip
was 82.36 and 68.62 ms. The guest drew an intermediate picture on
195 and 403 of the 440 warm steps respectively. No warm silence or
ALSA xruns occurred. The partial measurement including startup still
had 23.17 and 8.89 ms of silence per trial. Timing covers about 1.83 s
of guest time per run and cannot establish sustained 60 Hz.

For dproof, repeat the proofdirect comparison using decisions from
dfinal/ovreadyidlemargindirect1. With 71 extra draws, all 358 hashes
matched again. Image checks are separate from all timings.

## Recording while the GPU runs on the Plus

The dfinal and dcheck traces had 37 missing intermediate draws in
440 warm steps. At each of these decisions the ring held nine or ten
unread blocks. Simply allowing more draws changed the timing of the
following decisions. It did not recover all 37 pictures.

The new trials use the same state, input, 2x sharp display, sound,
guest interval and instrumented player procedure. Each arm below
pools four runs unless marked diagnostic. All rates count completed
upper KMS intervals. The slowest column in game-report.py counts the
fewest new pictures in a sliding window of 60 panel refreshes within
the warm interval.

### Experiments

| Trial folder | Control | Change | Upper pictures/s |
| --- | --- | --- | ---: |
| guarded | direct, 4 ms | guardten or guardnine | 57.65 → 57.24 or 57.67 |
| retain | direct, 4 ms | retain lower passes | 56.01 → 57.93 |
| retainrule | retain | guardten or guardnine | 57.52 → 56.98 or 53.83 |
| ahead | direct, 4 ms | record ahead, then also retain | 56.43 → 58.21 → 57.67 |
| burst | ahead | more CPU headroom, then also guardten | 57.81 → 57.40 → 56.97 |
| partbench | ahead | secondary command buffers | 57.14 → 56.57 |
| close | ahead | 2 ms margin, then also burst | 57.40 → 57.25 → 57.68 |
| pin | ahead | separate CPU cores, then also light | 57.81 → 57.52 → 57.81 |

Start with ovreadyidlemargindirect. Append the suffixes in each row.
For close replace margin with near. Pairs use ABBA BAAB. Three-way
sets use ABC CBA BCA ACB with the arm order in the launch log. Use
a unique trial name ending in the run index. The folders are local
under build/vk/results/game. Changes are confined to the spike.

- guardten and guardnine allow ten or nine audio blocks when at least
  two guest records are outstanding and the previous step took less
  than 26 ms of guest CPU and 38 ms wall time. burst tries the same
  time limits for a render CPU share of 90 to under 96 percent.
  pin places the game thread on CPU 2 and the render thread on CPU 3
  for the lifetime of those processes.
- retain keeps the two saved lower screen addresses separate from
  ten additional Vulkan images. An exact match on ordered material
  indices, vertex formats and bytes, counts and uniform blocks can
  select a completed image. The other logical address's image is
  protected on replacement. The upper pass still submits and gets its
  fence. The first comparison avoided 232 of 360 lower passes. The
  extra ten RGBA images alone cost 11.72 MiB. Keep this option off
  with ahead.
- timed enables diagnostic clocks for the Vulkan fence, glFinish,
  recording, queue submission and lower comparison. In passtime the
  fence took 1.805 ms and glFinish 0.691 ms per guest record during
  lightning. Recording took 2.424 ms. In keytime the upper command
  buffers matched zero times in two control runs. stable prefers the
  prior mesh offset in the same bank on a rebuild, still excluding
  in-flight data. It allowed one match across two runs. Counts and
  materials also changed. KEYS diagnostics include the new draw count,
  its delta, destination change and counts of changed offsets, material
  indices, formats, vertex counts and uniform offsets on a miss.
- ahead records into the command buffer that was not last submitted.
  A cache hit selects the matching buffer without resetting it. The
  other mapped bank holds the next uniforms. Geometry from the previous
  submission stays protected. The fence and glFinish still precede
  submission. In the two partbench diagnostic controls their mean
  waits fell to 0.053 and 0.220 ms per flash record.
- parts splits each upper list after at least 24 draws, retaining
  whole instance groups. Each primary has its own secondary buffers.
  A match requires the same range and every binding and draw argument.
  With the dproof pattern, partsproof reused 1564 of 2427 groups and
  matched all 358 display-order hashes. Timed partbench controls took
  2.901 ms to record versus 2.800 ms with parts. The small saving did
  not improve the actual display rate.

### Testing the remaining gaps

The rolling suffix permits a second draw with at least eight audio
blocks if render CPU stays below 96 percent and the preceding one
and two steps both fit wall and CPU budgets. The ceiling diagnostic
tries six blocks with a one-step time limit and no render CPU limit
on qualifying steps. Neither mode bypasses the camera or late-step
checks. See game-steps.h for the exact predicates. The half suffix
requests 240 samples per ALSA write instead of 480 at 48 kHz, keeping
the full 40 ms ALSA buffer. light disables per-stage and late-event
diagnostics and keeps KMS and audio measurements.

| Folder | Settings after ovreadyidlemargindirectahead | Upper pictures/s | Minimum unread blocks |
| --- | --- | ---: | ---: |
| rolling | default, rolling, rollinglight | 57.95, 56.30, 58.35 | 9, 6, 5 |
| half | light, lighthalf, lighthalfrolling | 58.49, 56.86, 57.38 | 9, 9, 6 |
| ceil | light, lightceiling, lightceilingroomsplit | 57.26, 57.12, 57.80 | 9, 4, 3 |

The six-block test sometimes left only three blocks at the next
decision, about 15 ms. There was no warm silence but the remaining
margin and lack of a consistent gain argue for keeping the original
audio buffer settings and recovery thresholds.

### Matched comparison

Use the same player and instrumented guest for every arm with the
4 ms margin, eleven-block recovery threshold, 16-block ring target,
40 ms ALSA buffer and 480-sample period. The last arm also checks
the effect of leaving detailed profiling on. Use fresh folders for
each invocation and copy the logs back as above.

```sh
sh TAG/game.sh TAG glreadymarginlight1 ovreadyidlemargindirectlight1 \
  ovreadyidlemargindirectaheadlight1 ovreadyidlemargindirectahead1 \
  ovreadyidlemargindirectahead2 ovreadyidlemargindirectaheadlight2 \
  ovreadyidlemargindirectlight2 glreadymarginlight2 \
  ovreadyidlemargindirectaheadlight3 ovreadyidlemargindirectahead3 \
  glreadymarginlight3 ovreadyidlemargindirectlight3 \
  ovreadyidlemargindirectlight4 glreadymarginlight4 \
  ovreadyidlemargindirectahead4 ovreadyidlemargindirectaheadlight4
```

For finishcheck repeat the first three arms of finish. Using A for
ovreadyidlemargindirectaheadlight, B for ovreadyidlemargindirectlight
and C for glreadymarginlight, run ABC CBA BCA ACB. Pool the same arms
in both folders. The four detailed Vulkan runs in finish remain separate.

```sh
python3 tools/linux/vulkan/game-report.py --pool build/vk/results/game/{finish,finishcheck}
```

For the separate image check use the 90 decisions from the first
ovreadyidlemargindirectaheadlight guest in finish. This fixes 72 extra
poses on all paths. The proof uses the reference with separate transfers
and compares each other path against it. Include decisions.txt with
the logs as for dproof.

```sh
sh TAG/game.sh TAG ovproofidle ovproofidledirect ovproofidledirectahead \
  ovproofidledirectaheadretain
```

| Eight trials, light diagnostics | Top FPS | Flash | Recovery | Lower FPS | Slowest second | Mean publication to flip, ms | Late upper targets |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| GLES | 45.00 | 41.29 | 54.24 | 30.27 | 39 | 81.73 | 11/654 |
| Vulkan direct | 57.39 | 56.32 | 60.00 | 30.21 | 54 | 69.79 | 94/836 |
| Vulkan direct, record ahead | 57.94 | 57.10 | 60.00 | 30.10 | 55 | 66.25 | 2/846 |

The 0.55 FPS change is small relative to run variation. Recording ahead
gave 57.25–58.91 compared with 56.70–58.35 before. The larger change
was in render thread work per step, 25.96 to 22.17 ms on average and
32.10 to 26.87 ms at p95. Late counts are relative to the selected KMS
target. One slip can leave a series of consecutive pictures late.
The old Vulkan path had 36 and 37 late pictures in two runs. Both late
pictures with ahead occurred in one run. Of 846 upper intervals, 816
lasted one refresh and 30 lasted two. None lasted longer. The guest
made 410 of 440 possible intermediate draws. At the 30 omissions
19 decisions saw a low reserve and 11 saw at least 90 percent render
CPU with sufficient sound. These limits stay in place.

None of the matched trials recorded warm silence or ALSA xruns.
Partial measurements including startup averaged 17.00, 8.48 and
6.39 ms of inserted silence respectively. These are short trials
of one attack, with a fixed resource catalogue and a final GLES blit.

In finishproof all four Vulkan paths matched on all 358 display-order
texture hashes. The readbacks are separate from timing. They compare
the selected textures before the final panel blit, only at these poses.

## Processing fewer graphics commands on the Plus

The player still decodes every guest list in order. A diagnostic build
sampled the render thread during the flash and recovery in cpumap.
Of 1036 samples, 123 landed in Gpu::submit or Gpu::block and 685
outside the executable. That last group includes libraries and driver
code. The temporary sampler was removed before the comparisons.
Logging differences between upper command buffers also found long
runs with unchanged materials and counts where only five to seven
vertex offsets differed across roughly 470 draws.

The flags below belong only to the experimental player. Append the
lowercase suffixes to ovreadyidlemargindirectaheadlight in game.sh.

- `quick` handles pure register stores directly in Gpu::submit. A
  repeated write to one such register needs just its last masked word.
  A contiguous full-mask command must fit entirely inside a run of
  pure stores. Truncation and finalization checks precede both paths.
  Triggers, transfer ports and mixed ranges retain their handlers.
- `state` reuses the last decoded shader, fragment and texture setup
  when their register ranges, shader program key and any enabled fog
  table agree. Only supported unlit draws can enter this cache. Every
  draw still fetches live floats, checks shader guards, resolves the
  mesh and texture memory, handles HUD placement and packs uniforms.
- `anchor` redirects changing unpacked vertex bindings to stable
  addresses in two 192 KiB streams, one per uniform bank. Preserve
  each instance group. Keep the original binding on overflow. A whole
  command buffer can be reused only after the normal complete key
  comparison. Reusing the buffer still submits all its draws.
- `stage` builds unpacked meshes in cached RAM and uploads them to
  the coherent allocation. This reserves another 8 MiB of address
  space for the geometry arena. With anchor it avoids reading meshes
  back from the uncached Vulkan mapping. Neither option changes
  vertex counts, draw order or resolution.

DRAWCPU brackets game_frame with the render thread CPU clock. Samples
stay in memory until the run ends. The clock includes list processing,
drawing, recording and submission. It excludes time asleep, the final
panel blit, the guest and the sound thread. Timings per active record
count records with upper draws. The odd flash column covers the same
39 regular records in every run. Step CPU includes idle records and
both passes when present. The existing step and p95 columns are elapsed
time. Presentation rates come separately from KMS flip timestamps.

### Short experiments

Four Plus runs per arm, using the same input and save as above. Rate
is for the warm upper display. CPU is per active record in the flash.

| Folder | Settings | Upper FPS | Flash CPU ms |
| --- | --- | ---: | ---: |
| anchor | previous, anchor | 57.94, 57.40 | 12.14, 12.14 |
| quick | previous, quick | 57.68, 57.67 | 12.02, 11.77 |
| cpustate | previous, state, quickstate | 57.81, 58.35, 58.22 | 12.13, 11.61, 11.43 |
| cpustage | quickstate, add stage, add stage and anchor | 58.49, 57.54, 57.95 | 11.80, 11.68, 10.90 |
| cpuroom | quickstate, add room, add room and stage and anchor | 57.80, 58.35, 56.98 | 11.69, 11.66, 10.83 |

Anchor alone reused 113 of 422 upper command buffers in the warm
interval. The extra copies consumed the gain. In cpustage the cached
copy made reuse cheaper, but 53 upper pictures missed their selected
refresh across four runs. Keep CPU cost and delivery timing separate.

The room test raised the audio ring target from 16 to 18 blocks.
A diagnostic with 20 and 22 blocks in cpureserve is excluded because
boundary::interp_audio only reports reserve status for 16 and 18.
The other settings disabled that feedback. The final comparison
keeps 16 blocks and the eleven-block recovery threshold.

### Verification

Run the existing block comparison with the spike enabled after the
normal host build. It compares saves and stop locations against
word-by-word execution, including the repeated masked writes.

```sh
c++ -O2 -Wall -Wextra -Werror -std=c++20 -DBOSS_GAME -Iruntime/pica \
  tests/pica/t_blocks.cpp runtime/pica/pica.cpp build/libpica.a \
  -o build/vk/game/check-blocks
build/vk/game/check-blocks
```

For cpuproof use the decisions of the first quickstate run in
cpustate. Compare ovproofidle, ovproofidledirectahead and the latter
with quickstate and quickstatestageanchor. All 358 selected RGBA
texture hashes matched across the four Vulkan paths at 74 extra
poses in 90 steps. These checks cover both screens before the final
blit. They do not measure display latency or compare pixels to GLES.

### Matched CPU and display comparison

Use one build of the player and step-guest. Let A be glreadymarginlight,
B ovreadyidlemargindirectaheadlight, C the same with quickstate and D
the same with quickstatestageanchor. Run ABCD DCBA CDAB BADC DCBA ABCD
BADC CDAB, numbering the runs 1 to 8. Use the same normal sound buffers,
2x sharp scaling and 4 ms queue margin in every arm.

```sh
python3 tools/linux/vulkan/game-report.py build/vk/results/game/{cpuproof,cpufinal}
```

| cpufinal, eight trials per arm | Top FPS | Flash | Recovery | Lower FPS | Regular flash CPU ms | Upper p95 ms | Slowest second | Mean publication to flip ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| GLES | 45.45 | 41.29 | 55.89 | 30.31 | – | 33.34 | 39 | 80.59 |
| Previous Vulkan | 56.57 | 55.36 | 59.53 | 30.14 | 12.300 | 33.29 | 52 | 68.96 |
| Vulkan quickstate | 57.80 | 57.11 | 59.52 | 30.03 | 11.589 | 16.73 | 53 | 69.64 |
| Vulkan quickstatestageanchor | 57.39 | 56.32 | 60.00 | 30.10 | 10.873 | 16.75 | 53 | 69.48 |

Use quickstate for the next display comparison. It reused 291674 of
531364 decoded states across the complete runs. CPU time on the same
39 regular flash records fell by 5.8 percent and was lower in all
eight pairs. The upper rate was higher in seven pairs. The ranges
overlap at 54.54–58.36 for previous Vulkan and 55.64–58.91 for
quickstate. The previous comparison in finish and finishcheck had
57.94 for the same control settings. The small FPS gain depends on
the trial. No path sustained 60 throughout the attack.

With staging and anchoring, CPU time on those regular records fell
by 11.6 percent from previous Vulkan. The renderer reused 226 of
842 warm upper command buffers. Mean CPU per pair of guest records
fell from 20.627 to 18.802 ms, including skipped draws. This extra
memory and CPU saving did not improve delivery over quickstate.

Quickstate produced 412 of 440 possible intermediate poses, up from
396. All 28 omissions came with low sound reserve. The control had
36 omissions with low reserve and eight with sufficient reserve and
high render CPU. Of 843 upper intervals on quickstate, 811 lasted
one refresh and 32 lasted two. Two upper targets were late. The
lower panel had three intervals over two refreshes out of 440.

There were no warm silence samples or ALSA xruns. The partial audio
measurement including startup still reported 9.73 ms of silence per
quickstate run. The whole process including shutdown reported 16.19 ms.
These are short trials of the first attack with the fixed catalogue
and final GLES blit. A longer run needs broader resource support.

## Pacing the guest, renderer and audio on the Plus

Use the same short boss state, input, 2x scaling, 4 ms queue margin
and 48 kHz ALSA stream as cpufinal. Run through the normal player.
The extra switches apply only to the experimental BOSS_GAME build.

- `prime` waits before the first PCM write for the DSP ring to reach
  its fill target. Pause, shutdown or 200 ms after the first block
  end the wait. There is no refill wait during playback. `room`,
  `tank` and `lake` set targets of 18, 20 and 22 blocks instead of 16.
  A block is 160 stereo samples at 32728 Hz. The interpolation guard
  still requires eleven unread blocks during recovery. The temporary
  resume target of 32 stays outside this rule.
- `pace` limits published records to two while at least 14 DSP blocks
  are available. `pacehigh` uses 18. The third slot stays allocated.
  The guest checks the reserve again on each frame wake-up. When
  sound runs low it can publish into all three slots. This uses the
  existing frame signal and leaves display latency correction on.
- `inplace` builds the next capture record directly in a free slot.
  The single producer acquires the consumer's completed count first.
  A busy slot means building in local memory and copying at publish.
  The release store still happens after the header and payload.
  `vector` checks both 16-byte halves of each dirty 32-byte block
  with ARM NEON before emitting the same changed ranges.
- `stamps` enables the guest's stage breakdown for diagnosis only.
  STEP measures the thread entering interpolation. GAMECPU includes
  all guest threads. BLOCKED measures time inside the frame and audio
  waits. All three are cumulative snapshots at the start of each step.

Count every completed upper KMS interval in [9960, 10070), including
the interval from the preceding flip. The stricter check requires all
110 records and a single refresh for each. A constant flip rate alone
can hide an omitted pose when the display clock catches up. Measure
sound through the final END line as well as over the warm interval.
At normal frame-limit exit finish the remaining DSP blocks and the
partial resampler block and drain the PCM. Require all 606 blocks,
no pending tail, no driver xrun, no dropped block and no timeout.

### Isolating the queue effect

In syncdepth the 22-block prefill, direct slot writes, vector
comparisons and burst rule gave 60.00 upper FPS in all four trials.
Only 436 of 440 records reached the upper panel. With eight consecutive
high publication delays, the existing display clock can advance by
omitting a picture. At 16 blocks there were 434 flips and two trials
with startup silence. In syncpace the same 22-block control gave
435 flips and 59.86 FPS. Adding pace gave 440 flips, 60.00 FPS,
710 direct records out of 716 instead of 126, and 27.73 ms of guest
process CPU per flash step instead of 31.38. The guest spent 6.87 ms
waiting for a free frame per step instead of 0.22 ms. Mean time from
the start of a regular step to its upper flip fell from 77.50 to
73.44 ms, so the shorter publication latency was also visible from
the start of the step.

In synctune, with pace, the 18 and 20 block variants showed 437 and
435 of 440. At 22, both the original CPU limit and burst gave 440.
Keep the original limit. The `init` option ignores a CPU interval
whose starting sample was still zero. Otherwise the render thread's
entire initialization appears in the first few estimates, enough for
a single thread to report over 250 percent. In syncstart the number
of upper intervals of two refreshes or more before record 9960 fell
from ten to five in four runs with the original CPU limit.

For syncproof, copy the 90 decisions from the second syncstart trial
with init (89 extra poses). Run ovproofidle, ovproofidledirectaheadquickstate
and the latter with primelakeinplacevectorpaceinit. The FNV-1a hashes
of the 179 guest records and 606 DSP blocks matched, as did all 358
selected screen images before the final blit. These forced-pose
readbacks change timing and cannot measure sound continuity or FPS.
The DSP check covers the mixer output before resampling.

### Matched playback comparison

Use A glreadymarginlight, B ovreadyidlemargindirectaheadlightquickstate,
C and D the same two with the suffix primelakeinplacevectorpaceinit.
Run ABCD DCBA CDAB BADC DCBA ABCD BADC CDAB, numbering the trials
1 to 8. Use one player and guest build throughout, including the same
shutdown drain in the controls. The 200 ms startup cap may expire on
GLES. Count those trials and report how often the reserve filled.

```sh
python3 tools/linux/vulkan/game-report.py build/vk/results/game/{syncproof,syncfinal}
mkdir -p build/vk/game/check-audio
c++ -O2 -Wall -Wextra -Werror -std=c++20 -DBOSS_GAME -Iruntime/shared \
  tests/boundary/t_audio.cpp -pthread -o build/vk/game/sync-audio
build/vk/game/sync-audio build/vk/game/check-audio
c++ -O2 -Wall -Wextra -Werror -std=c++20 -DBOSS_GAME -Iapp/linux -Iapp/jni \
  tests/app/t_linux_audio.cpp app/linux/audio_alsa.cpp -pthread -o build/vk/game/sync-pcm
build/vk/game/sync-pcm build/vk/game/check-audio
```

| syncfinal, eight trials each | Top FPS | Flash | Recovery | Lower FPS | Slowest second | Upper flips | Mean silence per complete run (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| GLES | 45.07 | 41.77 | 53.28 | 30.27 | 39 | 655/880 | 184.27 |
| GLES with pacing | 41.79 | 37.94 | 51.50 | 30.34 | 35 | 606/880 | 48.47 |
| Vulkan quickstate | 57.74 | 56.92 | 59.76 | 30.00 | 53 | 844/880 | 15.33 |
| Vulkan quickstate with pacing | 60.00 | 60.00 | 60.00 | 30.00 | 60 | 880/880 | 0.00 |

All four arms had zero warm silence. Only the paced Vulkan arm was
clean throughout all eight runs, with 4848 DSP blocks consumed, zero
underruns and no ALSA xruns. The wait from the first DSP block until
the reserve filled averaged 147.59 ms. On GLES all eight attempts
hit the cap with 13 of 22 blocks. Leave this option off for GLES.

With Vulkan the 27 omissions due to low reserve and one at high CPU
disappeared. All 440 extra poses were generated. No upper or lower
target was late in the warm window. Mean publication to upper flip
fell from 70.98 to 63.64 ms and regular step start to upper flip from
80.57 to 73.56 ms. During the flash the guest used 27.67 ms of process
CPU per step against 31.54 before. Of 1432 total records, 1420 were
built directly in the shared slot.

Before the warm window there were ten upper intervals of two refreshes
in 446, including the first interval on every run. A wider check
from record 9913 through 10076 found all 1304 consecutive upper intervals
between 16.491 and 16.845 ms. The fixed resource catalogue used here covered
only this attack. These are KMS events and PCM counters. Neither the
physical sound delay nor input-to-photon latency was measured. The longer test below
uses a new catalogue and keeps the normal builds unchanged.

## The complete recorded Ganondorf encounter on the Plus

Use the maintainer's recording 20261221-024458, USA Rev 1. Start at
7501 during the introduction, before control returns to the player.
The replay ends with the dialogue after the victory at 16935. The
original app requested a stop at 16936. The host replay checked the
entrance, attacks and ending against the recording's input. Starting
at 9001 as in the earlier CPU probes would miss the opening.

### Preparing the resource catalogue

From the repository root, with the regular guest, host libraries and
pica-replay already built, use fresh build/vk/encounter and
build/vk/fight directories. Allow about 10 GiB for the host capture.

```sh
bash tools/linux/vulkan/fight-capture.sh
bash tools/linux/vulkan/catalogue.sh
BOSS_GAME=1 sh tools/build-guest.sh build/vk/game/instrumented
cp build/vk/game/instrumented/guest build/vk/game/step-guest
bash tools/linux/vulkan/game-build.sh
```

Use the same ARM64 Linux compiler settings as the short player above
for the last command. The first script runs the guest from the
recording's initial saves, saves the guest before 7501 and replays
the capture with GLES to save the matching renderer state. The second
walks the capture from that state through the native decoder with all
available intermediate poses. No GPU work or offline submission timing
enters the device benchmark. It collects both panels' materials and
decoded mip levels, shader source pairs, common branch decisions and
registers which were constant on every use. The guarded SPIR-V modules
are compiled on the host. The game still resolves the current textures,
vertices, uniforms and draw order on the Plus. Missing materials and
failed specialization checks stop the run.

Across 9435 records this required 53 shader pairs, 153 material
combinations and 150 textures (10932992 bytes decoded). The highest
draw count was 506. Expanded mesh storage reached 5215316 bytes in the
host pass. The longer encounter includes nearest filtering in addition
to the linear samplers used in the short window.

### Device setup

Use the isolated game runner above. Put build/vk/encounter/state at
game/states/encounter and verify the same play.input under game/.
Keep the private PanVK libraries under sequence/live-libs. The longer
trial uses its own game/TAG/sequence containing dual.dat, the numbered
.vert and .frag sources, 0.vert.spv and 0.frag.spv and vsbench/ from
build/vk/fight/sequence. No host capture or game data goes into git.
Place the player, step-guest and game.sh under game/TAG. Use a fresh
tag and the BananaOS launcher as above. Append fight to the trial
name before its run number. Each run copies its own savedata. Collect
progress.log and each trial's app.log, guest.log and system.log.

Use the prefix ovreadyidlemargindirectaheadlightquickstateprime and
append one suffix below, then a trial number. The first number in each
setting is the audio high-water mark in DSP blocks. The second is the
reserve at which the guest keeps one frame slot free. All trials use
the same input, guest state, 40 ms ALSA buffer and 4 ms panel margin.

| Setting | Suffix |
| --- | --- |
| 22/14 | lakeinplacevectorpaceinitfight |
| 22/18 | lakeinplacevectorpacehighinitfight |
| 24/14 | reserve24inplacevectorpaceinitfight |
| 24/14 guarded | reserve24inplacevectorpaceinitguardtenfight |

The standard floor for adding a pose is eleven unread blocks. The
guarded variant also admits ten with two or more outstanding records
and a prior step below 26 ms of thread CPU and 38 ms of elapsed time.
The 24-block target is confined to BOSS_GAME. A resume refill of 32
continues to disable the reserve check.

### Full encounter measurements

On the host, pass each downloaded trial directory to the reporter.

```sh
python3 tools/linux/vulkan/fight-report.py build/vk/results/game/{fight3,fight4,fight5,fight6,fight7}
```

All rates below use completed upper KMS flips. A double interval lasts
two panel refreshes, about 33.3 ms. The slowest second counts new
pictures in the least productive sliding window of 60 refreshes.
The full column includes startup from the first observed flip through
the last one. A few swaps are still outstanding at exit. The battle
column uses incoming intervals for records 8304 through 16370, between
the opening and closing cuts. The separate warm window in the script
drops four seconds at the start and ten records at the end. Audio
and guest totals always cover the entire run including the drain.

| Trial | Setting | Full FPS | Battle FPS | Slowest second | Double intervals | Warm lower FPS | Mean publication to upper flip (ms) | Audio prefill (ms) |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| fight3 | 22/14 | 59.86 | 59.89 | 53 | 21 | 30.00 | 66.89 | 125.91 |
| fight4 | 22/18 | 59.81 | 59.83 | 52 | 29 | 30.00 | 69.29 | 132.11 |
| fight5 first | 24/14 | 59.90 | 59.92 | 54 | 16 | 30.00 | 66.95 | 137.22 |
| fight5 repeat | 22/14 | 59.88 | 59.90 | 51 | 19 | 30.00 | 66.83 | 134.15 |
| fight6 | 24/14 guarded | 59.62 | 59.60 | 49 | 58 | 30.01 | 65.83 | 140.27 |
| fight7 | 24/14 repeat | 59.71 | 59.72 | 51 | 45 | 30.01 | 65.79 | 127.73 |

The first 22/14 run used the earlier player build. The later trials
enabled strict draw failures and added one thermal sample per second.
The independent host catalogue pass also checked every record strictly.
A second generation matched the deployed catalogue, shader sources and
compiled modules byte for byte.

In the first 24/14 run, all four 180-record windows starting at 9896,
11570, 14509 and 16065 had 180 upper flips at 60.00 FPS. Six double
intervals remained around camera changes. All ten others were in two
four-second windows starting at 13400 and 15750. The guest withheld
three and seven poses there, each time with ten DSP blocks unread.
This is the audio protection rule working before a dropout. The longest
upper gap in this run was 33.39 ms. Even the lower screen had four
intervals longer than two refreshes despite the 30.00 FPS mean.

Raising the pacing threshold to 18 cost twelve poses due to render CPU
share alone. The conditional ten-block floor in fight6 recovered poses
in the two affected windows, but missed more elsewhere. There was one
additional three-refresh interval at 16165. The third and fourth attack
windows fell to 56.27 and 53.63 FPS. The CPU cooling state was nonzero
in 91 of 157 samples and the temperature reached 70.56 C. The 22/14
repeat also saw CPU cooling in 70 of 157 samples. Neither fight4 nor
the first 24/14 run recorded any cooling. These are sequential trials
with different temperatures, so the data cannot separate the effects
of temperature and policy.

Repeating 24/14 on the warm Plus in fight7 gave 45 double intervals
and no longer ones. CPU cooling was active in 101 of 157 samples
(peak 70.00 C). The GPU cooling state remained zero in all sampled
runs. The guest reported 29 extra poses withheld solely due to the
render CPU share, plus 12 low audio signals without CPU or queue
pressure. The four attack windows gave 60.00, 58.66, 55.62 and
56.27 FPS. Focus on render CPU in the last two windows with the
device already warm. Keep the eleven-block rule and the existing
player defaults. There is no consistent win for a larger audio buffer.

Each of the six runs executed 4718 game steps over about 157 seconds
and consumed 32162 of 32162 DSP blocks. There were no dropped blocks,
audio timeouts, underruns, inserted silence, ALSA xruns or pending
blocks at shutdown. These counters do not measure perceived delay,
speaker output or mix quality. The game advances at 30 Hz with extra
poses on the upper screen. Both screens and their DisplayTransfers
use Vulkan. The final panel scale and blit use GLES. The catalogue
only covers this recording. No full-fight pixel comparison was made.
The short GLES rates above are for a different time window.

## Hot CPU runs on the Plus

The full encounter matters here. In the previous warm run (fight7),
the regular records of the last two attacks cost 12.55 and 12.51 ms
of render thread CPU. The guest withheld 29 extra poses due to CPU
share alone. Keep the 24/14 settings, both displays at 2x, live input
replay, the eleven-block rule, sound and the existing display path.
Leave BananaOS thermal management alone.

### Locating the work

In heat1, add timed before fight and run twice. PASS_TIMES instruments
the Vulkan pass boundaries and also logs command differences. These
runs are diagnostic. In the second run, 6 of 158 thermal samples
had CPU cooling active. The 90 regular records per window had the
following average CPU times in milliseconds.

| Attack start | Total | Recording | Drain, GL wait and submission | Outside those stages |
| --- | ---: | ---: | ---: | ---: |
| 14509 | 10.822 | 2.593 | 0.538 | 7.691 |
| 16065 | 11.559 | 2.915 | 0.588 | 8.056 |

The last column includes PICA decoding, resource lookup and writing
mapped inputs. Draw state reuse covered only 23.74% of draws. On the
host a separate gprof run of the catalogue decoder found 4961064
notifications of memory writes in the capture. Each notification
walked the list of texture sources even for unrelated addresses.
Host profiling excludes Vulkan and does not measure ARM throughput.

### Two opt-in changes

- Add bank before fight for STATE_TABLE. Replace the single last state
  with 32 sets of four entries. Sample texture, combiner, boolean and
  alpha registers to choose a set. Compare the entire original register
  key, program key and active fog table before a hit. Evict the least
  recently used entry in that set. Refill float uniforms and check
  shader guards on every draw. Recheck texture source and material
  hints against the current contents and all draw conditions.
- Add pages before fight for TEXTURE_PAGES. Each new texture source
  sets one bit per 4 KiB page in its range, including every mip level.
  The 128 KiB map only grows. A write touching any marked page still
  checks the exact byte ranges. Always notify the vertex cache.

Both options are confined to the spike. The normal player is unchanged.

### Reproducing the checks

After preparing the encounter capture and catalogue as above, run

```sh
bash tools/linux/vulkan/catalogue.sh --check-state
```

This replays every record with no state reuse, the table, and the
table plus page filtering. The host compares SHA-256 digests of the
ordered draw streams including frame boundaries, material indices,
vertex bindings, packing and uniform blocks. It also compares the
catalogue, shader sources and observed guard inputs byte for byte.
The host checks every negative page lookup against the full source
list. This covers the recording and does not compare panel pixels.

All three streams agreed across 1979146 draws. The table hit 1454005
times. Of 4961064 notifications the page filter rejected 4959747
without a single overlapping valid source. These counts come from
the host replay with all available poses. Counts on the Plus depend
on the extra pictures the guest can afford.

### Device comparison

Use the full encounter setup above. Each row runs without a pause.
Suffixes below replace fight in the 24/14 trial name. Append a run
number for each invocation. Use the same binary within each series.

| Folder | Trial order |
| --- | --- |
| heat1 | timedfight1 timedfight2 |
| heat2 | bankfight1 fight1 fight2 bankfight2 |
| heat3 | bankpagesfight1 bankfight3 bankpagesfight2 |

```sh
python3 tools/linux/vulkan/fight-report.py build/vk/results/game/{heat1,heat2,heat3}
```

The regular CPU mean uses the same 4593 odd records from 7741 to
16925, including both passes. Attack CPU uses only the 180 regular
records of the third and fourth attack windows. This avoids counting
a skipped intermediate pose as a reduction in CPU cost. The numbers
include command recording and submission and exclude time asleep,
the guest, audio and the final blit. Rates and longest intervals use
all observed KMS flips, including the opening and closing cuts.

| Run | Change | CPU ms | Attack CPU ms | Upper FPS | Slowest second | Intervals over one refresh | CPU cooling samples |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| heat2.1 | Table | 7.122 | 10.606 | 59.90 | 54 | 16 | 6/164 |
| heat2.2 | Previous | 7.271 | 11.061 | 59.59 | 53 | 64 | 26/157 |
| heat2.3 | Previous | 7.327 | 11.682 | 59.83 | 54 | 27 | 42/157 |
| heat2.4 | Table | 7.236 | 11.262 | 59.76 | 53 | 37 | 96/157 |
| heat3.1 | Table and pages | 6.896 | 11.090 | 59.88 | 54 | 18 | 111/159 |
| heat3.2 | Table | 7.253 | 11.553 | 59.86 | 54 | 21 | 127/157 |
| heat3.3 | Table and pages | 7.182 | 10.300 | 59.82 | 51 | 28 | 138/157 |

The CPU cap comes from policy0/scaling_max_freq once per second.
For each series the reporter also keeps only regular records where
the two samples bracketing publication agree in every run and all
runs have the same limit. This uses the uptime and monotonic clocks
on an awake Plus. It cannot detect a change between samples or tell
us the instantaneous clock. In heat2 the 1533 matched records cost
6.665 and 6.635 ms on the previous path against 6.583 and 6.512 ms
with the table, about 1.5% less. The matched subset excludes many
of the most demanding moments. Keep the whole-run rates alongside it.

In heat3 only 375 regular records matched the same cap across all
three runs. Adding page filtering to the table reduced CPU time on
that subset from 6.504 to 6.262 and 6.204 ms. Both runs skipped all
but 1317 texture scans. The full regular-record averages across the
two original controls and the two combined trials were 7.299 and
7.039 ms. This observed 3.6% reduction includes differences in heat,
clock limits and build. The second series used a fresh build with
the page option, the first did not have it. The on/off comparison
within each series uses one binary.

The combined runs delivered 59.88 and 59.82 upper FPS and 30.00
lower FPS. The third and fourth attacks gave 59.33 and 59.67 FPS
in the first run, then 60.00 and 60.00 in the repeat. In the repeat
the peak was 71.11 C, the lowest sampled CPU limit was 1104 MHz,
and the worst second of 51 pictures occurred in the first attack.
No upper interval exceeded two refreshes. The GPU cooling state
remained zero. The nine complete runs including diagnostics each
consumed all 32162 DSP blocks without a timeout, drop, underrun,
inserted silence or ALSA xrun. This measures delivery to ALSA,
not sound at the speakers.

Keep the table and page filter available for experiments. In each
combined run CPU share alone cost one extra pose. Both runs still
withheld seven of 120 extra poses in records 15750 through 15989,
at eight to ten unread audio blocks. Check when the guest is blocked
waiting for a frame slot in this section and how that affects the
next DSP write. Preserve the audio floor, resolution and pacing rules
for that comparison. These runs do not establish locked 60 Hz.

## Frame waits and DSP writes on the Plus

Use the full encounter build and the same two displays, scale, guest
input and audio guard as in the hot CPU runs. For a shorter test, run
`bash tools/linux/vulkan/late-capture.sh` from the repository root with
no cap, late or savelate directory under build/vk/drain (about 6 GiB
for the capture). Copy the resulting late directory to a new
game/states/late15301 in the isolated replay tree. Both the guest state
and renderer state come from the same continuation of the encounter.
The initial attempt without capture stopped at the first record due
to missing capture state. Exclude that launch (drain1).

Use the game.sh procedure above. Append a suffix and a run number to
`ovreadyidlemargindirectaheadlightquickstateprimereserve24inplacevectorpaceinitbankpages`.
The suffix flowfight starts at 7501. Use flowlatefight for the short
continuation from 15301. Both end at 16935. Add split before flow for
30 ms of ALSA capacity instead of 40, half for a 240-frame period
instead of 480, or wake for a notification from the audio thread when
a read leaves fewer than 14 blocks. Replace reserve24 with reserve26
to raise the guest high-water mark by two blocks. None of these
settings lowers the eleven-block threshold for an extra pose.

The guest records monotonic time, queue depth, written and unread
blocks before and after each frame publication (B, P) and after each
DSP write (D) for records 15400–16299. It writes the trace to the log
at exit. The three windows below have 240 records and 120 logic steps
each, starting 209 records or more after the short restore. A crossing
starts with two outstanding records and at least 14 unread blocks and
ends with fewer than 14. It signals a possible missed opportunity to
publish earlier. It need not cost an extra pose.

| Full control drain2 | Mean slot wait per step | Crossings | Mean time from publication to next DSP write | Longest DSP gap | Extra poses withheld at low reserve |
| --- | ---: | ---: | ---: | ---: | ---: |
| 15510–15749 | 13.24 ms | 0 | 7.26 ms | 19.59 ms | 0 |
| 15750–15989 | 12.56 ms | 31 | 7.70 ms | 31.79 ms | 7 |
| 15990–16229 | 7.70 ms | 0 | 9.93 ms | 21.82 ms | 0 |

The average wait fell in the middle window. Individual waits could
still consume the reserve. At record 15814 all three slots were busy.
Publication took 20.30 ms and the reserve fell from 14 to 10. Another
9.64 ms elapsed before the next write. Step 15815 lost an extra pose.

In drain3 the short runs used control, wake, wake, control with
24 blocks and 40 ms. Waking the producer reduced the longest DSP gap
in the middle window from 33.06 and 33.56 ms to 24.44 and 24.23 ms.
The next attack (16065–16244) fell from 60.00 and 59.66 to 57.00
and 57.67 FPS. Leave the notification off.

Drain4 used 24/30, 26/30 twice and 24/40 (blocks/ms). Drain5 used
26/40, 24/40 half, 24/30 half, 24/30 and 26/40. Both normal-period
24/30 repeats delivered 59.67 upper FPS over the short replay, with
five omitted poses at low reserve in the middle window and 60.00 FPS
in the next attack. Both 26/30 runs delivered 59.52 and 59.33 FPS
respectively. The smaller period at 24/30 matched the normal period.
All 13 short runs consumed 5571 DSP blocks each without a logged
underrun, xrun or inserted silence.

### Confirmation in the full encounter

Drain6 ran splitflowfight1, flowfight1 and splitflowfight2 back to
back with one build. The earlier drain2 control used the same settings
as the middle run. All four trials used 24 blocks and 480-frame writes.
CPU covers 4593 regular records as in the hot CPU runs. Middle FPS
covers records 15750–15989 only. Full FPS and the slowest second use
all observed upper KMS flips.

| Run | ALSA | Render CPU | Full FPS | Slowest second | Double intervals | Middle FPS | Peak |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| drain2 | 40 ms | 6.609 ms | 59.90 | 54 | 16 | 58.25 | 62.78 C |
| drain6 first | 30 ms | 6.608 ms | 59.87 | 54 | 20 | 58.00 | 65.62 C |
| drain6 control | 40 ms | 6.625 ms | 59.91 | 54 | 14 | 58.25 | 67.50 C |
| drain6 repeat | 30 ms | 6.613 ms | 59.86 | 51 | 21 | 57.25 | 67.50 C |

Keep 40 ms. The apparent short-run advantage did not carry over.
Both 40 ms runs reached 60.00 FPS in all four attack windows, with
seven extra poses withheld at low reserve in the middle window. At
30 ms they lost eight and eleven there, and both last attacks gave
59.33 FPS. The lower display averaged 30.00 FPS in the warm window.
No upper interval spanned three refreshes. Render CPU alone cost zero
extra poses. The sampled CPU limit stayed at 1992 MHz, with no CPU
or GPU cooling observed. These runs cannot predict throttled results.

All four complete runs consumed 32162 DSP blocks each without a
drop, timeout, underrun, inserted silence, xrun or pending tail.
This covers transport through ALSA. Speaker output and perceived
latency remain untested. The prototype still uses the encounter
catalogue and GLES for the final scale and blit.

### Waking only before the next game step

In drain3 the two publications preceding a step encountered a full
queue at least once on 7 and 6 steps out of 120 in the middle window
with normal pacing, and on 32 and 34 with wake. To test a narrower
signal, use stepwake before flowlatefight. In this recording each step
starts on an odd record. The audio thread only signals the frame wait
when the next publication is even. This is a hint. The guest still
checks both the audio reserve and the number of free frame slots.

Drain7 ran control, stepwake twice, control with one rebuilt app and
24/40. The first control already missed five poses in the lead-in,
so compare both controls. In the middle window stepwake reduced
omissions at low reserve from twelve to six in both trials. The
full-queue counts were 12, 15, 18 and 6 in run order. The following
attack delivered 58.66, 58.00, 56.67 and 59.66 FPS. All four audio
traces were clean. Leave both wake options off. Investigate the work
after publication and before the next write, especially the second
publication of a step.

Validate the downloaded logs in run order with the following command.

```sh
python3 tools/linux/vulkan/fight-report.py build/vk/results/game/{drain2,drain3,drain4,drain5,drain6,drain7}
```

## Guest work before the next DSP write on the Plus

Use the paired states from the preceding section, 24 blocks, 40 ms
ALSA capacity, a 480-frame period and the original 14-block pacing
rule. Leave both wake options off. Add span immediately before flow
in a latefight trial. For records 15400–16299 the guest samples wall
time and process CPU after publication (P), at the interpolation
decision if it occurs first (S), when mixing starts (M) and after
the first audio write (D). The process clock includes all guest
threads. The extra sampling is disabled in the full trials. The
existing FLOW trace stays enabled in all trials.

The following means are from the two span1 reference restores.
Each row covers 120 even publications, followed by odd game records.
The decision time ends at S and includes some or all of the heap
comparison. The comparison column measures record_changes including
copy and re-guard. Do not add these overlapping columns.

| Next record window | P to D | Guest CPU | P to S | Compare | Mix and write |
| --- | ---: | ---: | ---: | ---: | ---: |
| 15510–15749 | 8.27 / 8.15 ms | 7.84 / 7.80 ms | 4.91 / 4.88 ms | 1.79 / 1.81 ms | 0.59 / 0.59 ms |
| 15750–15989 | 9.11 / 9.21 ms | 8.74 / 8.80 ms | 5.53 / 5.58 ms | 2.00 / 2.05 ms | 0.55 / 0.56 ms |
| 15990–16229 | 11.12 / 11.22 ms | 10.64 / 10.66 ms | 6.30 / 6.31 ms | 2.10 / 2.15 ms | 0.55 / 0.59 ms |

At 15947 the DSP ran before the decision in both trials. The two
middle P-to-S means therefore cover 119 samples. For the decision
itself use all 120 STEP timestamps, including this case. Group by
the actual decision flag. ALSA can read again between the flag check
and the following sample of unread blocks.

In the middle window, the eight and six low-reserve steps spent
16.04 and 15.99 ms in the preceding publication, then 6.00 and
6.27 ms before the decision. For the other steps these figures
were 7.73 and 7.80 ms, then 5.53 and 5.57 ms. The low group also
started publication with fewer blocks (14.50 and 14.17 against
16.49 and 16.40). Most of the difference precedes the CPU work
measured here. A slow mix does not explain these omissions.

### Short comparisons

Insert the following options between span and flow in the short
runs. Use the same binary within each series. The guest still checks
every candidate page for a guard and guest write permission. Every
page made writable must be compared before the next GPU read.

- quad compares four 32-byte blocks at once with NEON. Each byte of
  the resulting mask describes one block. Runs still cross mask and
  page boundaries and keep their original 32-byte granularity.
- narrow unguards up to three adjacent pages on a write fault
  instead of eight.
- history extends up to 32 adjacent pages while recent MEMORY records
  cover them. The hint expires after four records.
- lists keeps the eight-page lookahead and can extend it up to 96
  adjacent pages covered by recent command lists. The late host
  capture had a 383232-byte list at 15811. The limit is a test
  parameter, not a bound on legal list sizes.

Compare time and faults below use only the 120 odd-record spans in
the middle window. CPU is the mean process time between consecutive
STEP samples after warm-up over the entire short replay. Match only
steps with an extra pose in every run of a series. That leaves 663,
662 and 663 steps for span2, span3 and span4. The table pairs two runs
of each setting in chronological order within each row.

| Series | Option | Compare ms | Write faults | Matched guest CPU ms/step | Full short FPS |
| --- | --- | ---: | ---: | ---: | ---: |
| span2 | control | 1.96 / 2.01 | 34.8 / 34.8 | 16.872 / 16.926 | 59.30 / 59.52 |
| span2 | quad | 2.01 / 2.01 | 34.8 / 34.8 | 16.856 / 16.867 | 59.59 / 59.59 |
| span2 | narrow | 1.70 / 1.79 | 54.3 / 53.7 | 17.330 / 17.316 | 59.56 / 59.67 |
| span3 | control | 2.10 / 1.99 | 34.8 / 34.9 | 17.040 / 17.081 | 59.52 / 59.26 |
| span3 | history | 1.74 / 1.64 | 43.6 / 43.8 | 17.770 / 17.417 | 59.41 / 59.56 |
| span4 | control | 2.05 / 2.01 | 34.9 / 34.9 | 17.055 / 17.116 | 59.22 / 59.34 |
| span4 | lists | 2.34 / 2.21 | 25.0 / 25.0 | 17.101 / 17.174 | 59.67 / 59.37 |

Span2 ran control, quad, narrow, narrow, quad, control. The later
series ran control, option twice, control. Reject narrow and history
for increased overall CPU. Lists reduced faults at the expense of
more comparisons. The small CPU difference for quad and the variation
in FPS warrant checking both over the full encounter. All 16 short
runs processed 5571 DSP blocks each without logged sound loss.

### Checking the recorded bytes

Rebuild step-guest with BOSS_GAME as in the full encounter section.
Use the same image, recorded input and paired savestates. Run these
checks locally from the repository root. Allow space under build/vk
for two simultaneous captures (about 15 GiB in the long check).

```sh
python3 tools/linux/vulkan/check-capture.py --late
python3 tools/linux/vulkan/check-capture.py
python3 tools/linux/vulkan/fight-report.py build/vk/results/game/{span1,span2,span3,span4,span5,span6}
```

QEMU ran the ARM guest with interpolation and no live frame or audio
consumer. This keeps the choices of extra poses independent of timing.
All four options produced byte-identical frame indices, captures and
WAV output over 1635 records. The same check passed for quad and
lists over all 9435 records and 32162 audio blocks. This checks the
producer. It does not compare the two panels or listen to the output.

### Full encounter with the same build

Use the same prefix as in the frame wait trials, with flowfight1,
quadflowfight1, listsflowfight1 and flowfight2 in that order. All
four use one guest and player binary with SPAN_TRACE off. The
additional 13401–14508 window was chosen after seeing omissions
before the third attack in the first control. It is exploratory.

| span5 | Guest CPU ms/step | Upper FPS | Slowest second | Double intervals | Extra copies | Missing poses before attack three | Attack three FPS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Control | 17.511 | 59.61 | 54 | 61 | 201 | 39 | 58.67 |
| Quad | 17.258 | 59.69 | 52 | 48 | 178 | 17 | 56.31 |
| Lists | 17.251 | 59.89 | 54 | 17 | 23 | 3 | 60.00 |
| Control | 17.346 | 59.67 | 54 | 52 | 136 | 35 | 58.33 |

The CPU column uses 4508 matched steps across these four trials.
A record starts in local memory if all three slots are occupied at
frame_begin. It then needs a copy at publication. The two controls
had a mean reserve of 12.10 and 12.11 blocks before attack three,
against 14.78 with lists. Fewer copies and a larger reserve occurred
together. The measurements do not establish which changed first.

Lists reached 60.00 FPS in all four attack windows. Between attacks,
the low-reserve group at 15750 still lost seven poses. Publication
took 14.54 ms for this group against 7.36 ms for steps with enough
reserve. The following time to the decision was 6.49 against 5.66 ms.
Neither change eliminates the long intervals. The earlier drain2
and drain6 controls on other builds already reached 59.90 and 59.91.

Span6 repeated listsflowfight2 with the same build. It reached
59.88 upper FPS with 18 double intervals and 52 new pictures in the
slowest second. The four attack windows each gave 60.00 FPS. There
were 20 local copies, three missing poses before the third attack
and nine at low reserve in the 15750 window. Across the 4504 steps
with both poses common to all five runs, guest CPU in launch order
was 17.507, 17.254, 17.246, 17.342 and 17.278 ms per step. The mean
for lists was about 0.9% below the two controls in this build.

All five runs averaged 30.00 lower FPS in the warm window. No upper
interval spanned three refreshes. Each trial consumed 32162 DSP
blocks without logged timeouts, drops, underruns, xruns, pending
blocks or inserted silence. Peak temperature was 66.88 C. No thermal
sample showed active cooling or a CPU limit below 1992 MHz. Sound
at the speakers and performance under sustained throttling remain
unverified. Keep lists opt-in. Repeat from before 13401 with a trace
of slot release, local copies and audio reserve around the first dip.
