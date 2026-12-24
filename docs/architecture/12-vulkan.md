# Vulkan on the RG DS Plus, RG DS and RG DDS

A renderer can finish a replay in 20 ms per frame and still lose sound for seconds
when somebody starts a new game. We saw both on the same Mali-G52. The replay
already had every pipeline it needed. The player had to discover them while the
guest and audio device were running.

This chapter describes the experimental RG DS Plus renderer at `9d26d56`.
It covers the measurements of 2026-12-21 and 2026-12-22. The regular Linux package
added the Vulkan player for the USA build on 2026-12-23. See
[preparation on the Plus](#preparation-in-the-linux-package) for the release path.
The [Android player](#preparation-on-android) shares the command renderer and catalogue.
The [experiment log][log] has the individual controls, build
options and raw counts. The design below separates lessons another port can
test from choices specific to this game, GPU and driver.

| If you are working on… | Start here |
| --- | --- |
| A first Vulkan prototype | [Bring up one pass](#bring-up-one-pass) |
| Missing images, corruption or stale frames | [Follow one submission](#follow-one-submission) |
| Expensive draw calls or CPU stalls | [Measure the work per draw](#measure-the-work-per-draw) |
| Hitches on the first visit | [Separate the caches](#separate-the-caches) |
| Preparation from a different game's assets | [Build a catalogue](#build-a-catalogue) |
| Audio dropouts or a misleading FPS counter | [Pace the producers](#pace-the-producers) |
| A comparison on another device | [Run a controlled comparison](#run-a-controlled-comparison) |
| A specific regression | [Diagnose a regression](#diagnose-a-regression) |

## Bring up one pass

Keep the existing renderer as a reference. Start with a synthetic image and
a predictable operation such as rotating, scaling and setting alpha. Compare
every pixel against a CPU implementation. Add one recorded draw stream, a
sequence with changing data, both screens, then the live producer and audio.
Each step exposes a different cost.

| Experiment on the Plus | What the measurement includes | What it leaves open |
| --- | --- | --- |
| [Panel pair][panel] | Two textured draws, submission through completion. GLES 2.216 ms, Vulkan graphics 1.776 ms. The storage-buffer compute version took 4.791 ms in a separate series. | Changing inputs, synchronization with the game, actual display rate |
| [Two-screen replay][two] | Both screens and transfers, early submission, about 19.95 ms per warmed record in the lightning window | Guest, sound, first use, final blit, scanout |
| [Fixed encounter][fixed] | Guest, audio and KMS, with a known resource set. Two trials reached 59.89 and 59.88 upper FPS. The slowest seconds had 54 and 52 pictures. | New materials, other scenes and a long session |
| [Free play][final] | Boot, arbitrary supported draws, learned state, both panels and ALSA. The full Boss Rush replay reached 58.787 upper FPS. | Untested effects, full-game correctness and performance on other devices |

### Establish which driver is running

BananaOS 0.7.0 on the RK3568 Plus had no system Vulkan loader or ICD.
The experiment used a private loader and PanVK 26.1.6 alongside the system
Panfrost GLES stack. PanVK warned about non-conformance. The launcher scopes
`LD_LIBRARY_PATH` and `VK_DRIVER_FILES` to that process. Keep a working system
renderer and check the Vulkan device name as well as `GL_RENDERER`. A hybrid
process legitimately reports both. In the [Zink trial][driver] an override
alone selected software rendering. A later forced configuration ended in
SIGKILL with no established cause. We used the native Vulkan API for the tests
below.

The shell and game launcher also gave different clock profiles. Direct SSH
trials at 200 MHz GPU would have distorted a comparison with shelf launches
at 800 MHz. Record clock limits, cooling state, temperature, power source
and available memory during play. Alternate controls and candidates in both
orders. Recheck after the device heats up.

To try the synthetic test from the repository root, use a Linux compiler,
glslangValidator, EGL, GLES, Vulkan headers and loader. Set `CC` and `CXX`
for the target when cross-compiling. Run the binaries on the target with
the intended drivers. The Vulkan binary defaults to the compute path.

```sh
sh tools/linux/vulkan/build.sh
build/vk/panel-gl
build/vk/panel-vk draw
build/vk/panel-vk
```

### Check capabilities before replaying a scene

| Check on the target | What the Plus implementation assumes |
| --- | --- |
| Attachment formats | RGBA8 and D24S8. In the [three-frame control][draw], changing to D16 changed all three outputs. Establish a matching reference before timing. |
| Vertex and uniform inputs | Check every packed format for vertex-buffer support. The player requires dynamic uniform offset alignment of at most 256 bytes. Recompute the stride if your device needs more. |
| External images | [dmabuf.h][external] lists the explicitly enabled dependencies for this Vulkan 1.0 driver. Check exportability for the actual image usage and modifier, then test EGL import and sampling. |
| Synchronization | Probe the Vulkan fence path first. Test semaphore FD export, EGL native fence import and queued waits separately if moving the wait off the CPU. |

Fail a capability check with the missing feature's name or select a
separately verified backend. Forcing a version string did not establish
support in our driver tests.

## Follow one submission

The guest produces ordered changes to GPU state and memory. The app can
choose which completed picture to show. It must still apply every record,
including those that contain no draw. A record can change which address
the screen displays. See [Graphics](06-graphics.md) for the input format.

```text
guest command lists and changed bytes
             |
       boundary slots ----> PICA register state and memory
                                      |
                    decode draws, resolve textures and meshes
                                      |
                     Vulkan graphics queue, both screens
                                      |
                        shared images indexed by address
                                      |
                       GLES rotation, scale and overlays
                                      |
                        GBM / KMS flips on each panel
```

1. **Resolve the destination.** In this game's validated 2× transfers, the
   destination address selects a shared colour image. Draw directly into it
   where a later blit can apply the row reversal and opaque alpha. Preserve
   depth per screen and crop per address. The title screen can show half a
   wide attachment. The last image written and the image selected by the
   guest's framebuffer information (FBINFO) can differ.
2. **Protect the inputs.** Alternate two uniform banks and protect geometry
   still in use by the GPU. Age them by submissions. Counting idle records as
   completed GPU work can release a mesh too early. When recording ahead, a
   miss can reset only a command buffer that the queue is no longer using.
3. **Submit in order.** The first ready screen can run while the CPU decodes
   the second. Give each disjoint input ranges. The final submission on the
   same queue carries the fence covering both. The player checks pending
   writes against both displayed addresses even on an idle record.
4. **Transfer ownership and wait.** The Vulkan side releases the colour
   attachment to the foreign queue family in GENERAL layout and acquires it
   back before rendering again. The live path checks Vulkan completion before
   showing pending writes and waits for prior GL use with `glFinish` before
   resubmission. A layout transition alone cannot tell the CPU when it may
   overwrite mapped inputs.
5. **Present and measure.** GLES samples the imported images, applies the
   final transform and overlays, and hands the result to the Linux display
   path. Count the KMS page flips. Direct rendering here still includes that
   last GLES pass.

### Share the allocation and define both directions of ownership

In the [DMA-BUF trials][dma] the exportable RGBA8 image used the linear
modifier, plane offset 0 and row pitch 1920 bytes for width 480. EGL imported
it as DRM ABGR8888. Query the actual format, modifier, plane layout and
support on both sides. Test with an asymmetric image with distinct red, blue,
alpha and corner values. Recheck pitch with a width that requires padding.

In a hybrid replay, replacing CPU readback with shared memory reduced
31.087 to 29.134 ms. In a separate pair, exporting a Vulkan binary semaphore
as a sync file and queuing an EGL wait reduced 29.327 to 28.227 ms. The
paired GLES control still won at 26.200 ms. The queued wait belonged to that
experiment. The live player uses the fence path above. Time the entire chain
because a wait can move between APIs. Verify **after** the consumer runs.
A readback before sampling can accidentally synchronize a broken handoff.

A different game might sample a render target, copy it into ordinary GPU
memory or use it after loading a state. Track the authoritative copy and
define how each reader observes pending writes before enabling direct
rendering. The [Plus savestate format](../savestate.md#vulkan-panels-on-the-rg-ds-plus)
keeps the full images, crop flags and outstanding colour ranges. Each new
pass clears depth.

### GX TextureCopy in free play

GX 4 can arrive before DisplayTransfer identifies the output slot. In
that case Free Play has an ordered list of draws, including the current
uniform bank and immutable texture bindings. On an overlapping source
read, `read_prefix` draws just that list from its normal clear into the
private colour and depth framebuffer. It flushes texture uploads before
borrowing their command buffer. The first read allocates a host-cached
return buffer. A colour-write to transfer-read barrier, an image copy,
a transfer-write to host-read barrier, queue completion and invalidation
of the mapped range make the bytes available to the CPU. The
next pass clears from undefined layout. The prefix never acquires an
exported image or resets a presentation fence. The final pass draws the
entire list again so later draws have the original colour and depth.

After DisplayTransfer, the direct output retains the original RGBA bytes.
Finish recorded work, including any early submission, before reading its
released GLES import. Keep disjoint ranges of outstanding VRAM writes.
A CPU overwrite retires just its interval. A new draw pass replaces its
own range. A recycled output with surviving bytes stops on a later GX
read. Unknown alpha and copies into a pending target also stop.

Both paths take the same centre samples as the GLES colour write-back,
reverse the rows and store ABGR bytes in 8×8 Morton tiles. A panel crop
does not crop VRAM. The existing byte copier handles line gaps and
invalidates the destination. Source write-back also invalidates cached
geometry and textures. Repeated reads without intervening draws reuse
the bytes. Ordinary passes add no GPU wait. This covers GX 4 colour
sources, not arbitrary sampling, depth reads or renderer snapshots.

## Measure the work per draw

Start with the same draw order, textures, uniforms, viewport, blend and depth
state. Change one representation at a time. Compare completed output before
keeping a faster path.

| Question | Controlled result on the Plus, 2026-12-21 | How to test another renderer |
| --- | --- | --- |
| Does indexed drawing save time? | On [frame 9950][indices], indexed Vulkan took 58.954 ms, expanded vertices 25.932 ms, and the same expanded stream with linear indices 60.568 ms. Gathering every time raised the expanded path to 29.961 ms. | Include linear indices to isolate the indexed API path from index locality. Check vertex-index built-ins, restart, topology and ordering before expanding. Driver behaviour can differ. |
| Can vertices survive a material change? | In the [sequence trial][geometry] the same geometry could serve different uniforms and materials. | Use sampled words to find candidates. Compare all relevant bytes, indices, fixed attributes and format before reuse. Hold live spans until their fence completes. |
| Is the input stride expensive? | [36-byte inputs][packing] covered 90.2% of submitted vertices. The geometry high-water mark fell from 5,033,472 to 1,817,152 bytes. The mean gain over 128-byte floats was only 0.178 ms. | Compare packed, padded and float controls. Preserve integer magnitudes with scaled formats. Keep an exact fallback for unsupported layouts. Nominal bytes, reserved memory and actual bus traffic differ. |
| Can calls be grouped safely? | [Adjacent instancing][instances] reduced 46,404 draws to 24,682 calls in a fixed sequence. Free play disables instancing. | Preserve draw order, per-instance inputs and blend dependencies. Compare with the unbatched output of the same API. |
| Is shader arithmetic the main cost? | In [specialization trials][specialize], removing unread outputs cut the mean from 26.998 to 24.136 ms. One arithmetic rewrite saved 0.017 ms with worse p95. | Establish invariants from the program or guard them on every draw. Values constant in one recording may change elsewhere. |
| Is a first-use hitch a driver miss? | [Frames 9966 and 9970][first] opened 62 and 64 source files even with ready pipelines. Preloading text and reusing vertex translation removed the warm budget misses in that test. | Time file access, translation, module creation, pipeline creation, upload and waits separately. |

### Find the cost behind a long fence wait

A fence measures the work left at the point where the CPU waits. A longer
wait can mean the CPU got there sooner. Compare total elapsed time, CPU time
spent recording and GPU counters on the same input. In the [pass study][gpu]
the hybrid path took 1.783 ms longer than GLES. Upper fragment time was
almost identical. The combined vertex and tiler counter increased by
1.372 ms for upper draws. That directed the next tests toward geometry
and vertex outputs. It could not distinguish vertex processing from tiling.

Collect a second pass without diagnostic waits. Splitting passes with fences
serializes the work. GPU engines can overlap, so adding their times can
overstate frame time. Match measurements to the right process and GPU client
when GLES and Vulkan share a device.

### Reuse work at the correct lifetime

- **Decode.** Fast register stores are safe only for pure stores after mask
  and length checks. Preserve trigger and transfer side effects. The
  [state table][cpu] uses sampled registers to choose a set and checks the
  full relevant state, program and active fog table. Refresh live floats,
  texture contents, mesh selection and HUD transforms on every draw.
- **Textures.** Mark pages covering every mip. On a write, an unmarked range
  can skip the texture scan. For marked pages test exact byte overlap.
  Vertex invalidation still runs. This avoids scanning every texture for
  unrelated writes. The upload path has separate staging space and command
  recording. It can still block on a queue drain.
- **Commands.** Cache the ordered draw list with offsets, material slots,
  packing, counts, index and uniform locations, viewport and blend constants.
  Include screen, destination and ownership acquisition. Reuse still submits
  every draw. Bytes can change behind the same binding once that bank is
  safe to write.
- **Eviction.** At a record boundary drain outstanding work before recycling
  textures or meshes. Invalidate commands referencing old descriptor sets
  before resetting the pool. Independent pipeline handles survive texture
  eviction. Stress scene changes and alternating destinations to test this
  path, including a screen held for several records.

## Separate the caches

In a [721-record boot test][boot] an empty Mesa cache cost 17.864 s in
pipeline creation and 18.81 s of inserted silence. Copying a warm Mesa cache
cut creation to 62 ms but left 1.89 s of silence. The player still compiled
49 stages. Preparing the known variants before starting the guest moved
19.21 s out of play and eliminated silence in that test.

| Unit | Identity and lifetime in this renderer | What a hit saves |
| --- | --- | --- |
| Shader stage | Stage type and exact original source, with the converter and compiler fixed for the build | GLSL conversion and SPIR-V generation |
| Shader pair | Vertex and fragment stage indices local to this process | Duplicate pair registration |
| Pipeline variant | Source pair, fixed state and vertex layout within one compatible pipeline layout and render pass | A resident handle avoids a driver creation call |
| Material binding | Draw state and current sampled images and samplers | Descriptor setup while resources stay valid |
| Driver data | Private Mesa cache scoped to the test or player | May reduce the cost of a new pipeline creation |
| Learned recipe | Stage references, fixed state and packing saved on normal exit | Allows the next start to prepare a variant discovered in play |

**A portable recipe describes how to rebuild the object.** Store all inputs
that distinguish pipelines in your engine. In this implementation the key is

```text
vertex source, fragment source,
topology, cull, depth comparison, depth write, blend enable,
source/destination RGB factors, source/destination alpha factors,
RGB equation, alpha equation, colour mask, packed layout bit
```

For example, the same source pair with depth writes enabled and disabled
needs two variants. Supporting both vertex layouts for both states gives
four. A different texture alone changes the binding. A different viewport or
blend constant changes the recorded dynamic command. A changed uniform value
can use the same commands and a fresh bank. If another engine varies sample
count, target formats, specialization constants or layout compatibility, add
those distinctions. Never persist a process-local program number as identity.

The shared [converter][converter] handles a restricted generated GLSL dialect.
It assigns varying locations and three combined image samplers at bindings
0–2. Binding 3 is a dynamic std140 block shared by the stages. It maps clip
depth with `z = 0.5 * (z + w)` once. Verify the input convention, reversed
depth, viewport orientation, row order and uniform offsets on your own
backend. A second depth conversion or row reversal can look correct in a
simple scene. Keep offline conversion and live misses on the same code path.

### Persistence and memory

The [local snapshot][cache] is private to a trusted build. The launcher
hashes the player, guest, game executable and PanVK library. A changed
identity or damaged snapshot starts fresh. Check the size, CRC, source and
word lengths, stage indices and learned count before publishing any entries.
On normal shutdown write a temporary file, flush, sync and rename. An
interrupted session may lose newly learned states. The CRC detects accidental
damage. Use a separate versioned format and appropriate validation for any
external input.

The Plus has about 981 MiB RAM and no swap. These bounds describe the
measured player. Size them again on a new target.

| Resource | Bound or observed usage | Why it matters |
| --- | --- | --- |
| Uniform banks | 2 × 1,536 × 4,352 bytes = 12.75 MiB | Raising the draw limit also grows arrays and descriptor capacity. |
| Pipeline cache in memory | 1,536 state slots, up to two layouts per slot | The 768 resident jobs occupied 642 slots once the layout bit was factored out. |
| Mapped geometry arena and upload staging | 24 MiB and 8 MiB respectively in free play. The fixed replay uses an 8 MiB arena. | Leave room for textures, attachments, driver allocations and the rest of the system. |
| Snapshot | 16 MiB, up to 256 additional recipes | Bound disk reads and learned growth separately from live resources. |
| Lowest sampled system headroom | 320,704 KiB in the final Boss Rush run | Above the project's 256 MiB target. Two-second sampling can miss brief peaks. |

An [explicit VkPipelineCache trial][controls] recovered most cold driver
work when Mesa was empty. On top of warm Mesa and the snapshot it saved
about 39 ms net in one comparison and left less available memory. We kept
Mesa and the application snapshot. Retest both controls on a different ICD.

## Build a catalogue

A new port can start with traces for diagnosis, then use its own material
loader or asset compiler to predict variants before anybody plays. Keep the
reference scenes separate from generation.

1. Observe materials **before** deduplicating shader text. Record each
   material's possible meshes, layouts, pass overrides and fixed state.
   Include effects created in code. The USA Rev 1 walk decoded 11,173
   materials plus 23 from code. Of 1,078 fragment texts, 164 had multiple
   ordinary material states and 98 had none.
2. Generate variants supported by evidence. Join mesh signatures to
   layouts and distinguish normal draws from override passes. Keep uncertain
   assumptions and provenance alongside each candidate. The [material
   derivation][derive] gives the revision-specific offsets. Replace that
   reader and the ranking rules for another title.
3. Rank likely first uses, retain a bounded prefix, then warm the rest.
   Keep the full set of possible origins for each shader. A shader shared
   across several archives cannot identify a song, effect or scene by itself.
4. Freeze the prediction before looking at held-out traces. Score the
   complete key per group, excluding duplicates seen earlier. Report misses
   and surplus predictions alongside hit rates. Separate a newly discovered
   shader from a new layout or render state using existing shaders.
5. Keep a synchronous path for an unseen supported draw. Learn it for the
   next boot. An unsupported operation must stop by name. Skipping it would
   reward a faster renderer for drawing less.

### Preparation in the Linux package

The release builds without a game image. On the Plus the USA launcher
passes the imported RomFS range and uses the selected files directory
for both code.elf and the caches. Before starting the guest, the player
shows progress while it reads the materials, compiles shader stages and
builds graphics pipelines. The [device catalogue](../../tools/linux/vulkan/live-catalog.cpp)
uses the same decoded material rows as the GLES program list. The walk
also reads mesh attributes and the USA Rev 1 template tables for Vulkan.
The device ranks the variants using the same rules as the private host
experiment. On the host, all 3,644 fixed states, layouts and fragment
keys matched the private catalogue in order on 2026-12-23.

The first 768 jobs select the resident states. If another job uses the
same shader pair and fixed state with the other vertex layout, keep
that handle too. On the Plus the first 768 jobs selected 642 states.
The other layout added 116 handles without consuming another state
slot or adding a compile job. In the 2026-12-23 Kokiri replay, dropping
the unpacked layout of job 480 (zero-based job 1360) had cost 231.7 ms
during play. Four workers build the full set to populate Mesa's cache.
The application writes its own snapshot
before play and updates it with learned variants on exit. On subsequent
starts the player rebuilds the list of jobs from the player's files,
reuses cached SPIR-V and lets Mesa reuse the compiled driver work. A
missing or stale cache can extend preparation again. The procedure
cannot guarantee that every supported draw has been predicted.

### Preparation on Android

The arm64 app consumes the same boundary records from the RG DS guest and the
RG DDS translator. Packaged and imported USA Rev 1 games select Vulkan at
2× on the RG DS and 3× on the RG DDS by default. Among the accepted images,
the USA RomFS has a unique byte length. Other regions, 1× and the RG DS
panel-size option keep GLES. Developer launches with separate image and RomFS
files default to GLES. Use `--ei vulkan 1` for preparation, `--ei vulkan 2` for
live compilation only or `--ei vulkan 0` for a GLES comparison. Live compilation
can still reuse a compatible driver cache.

The [Android adapter](../../app/jni/vulkan_android.cpp) supplies the game paths
and renderer options for one run. The app builds the catalogue directly from
the APK range or local files and compiles GLSL with the NDK's shaderc. The
activity polls progress until the render thread can start the guest. The
private SPIR-V snapshot is keyed by the app library and game executable.
The separate `vulkan-driver.bin` contains a CRC and up to 64 MiB from
`VkPipelineCache`. Its version, GPU vendor, device and pipeline cache UUID
must match before import. Each file is replaced atomically.

Both screens use RGBA8 [AHardwareBuffer attachments](../../tools/linux/vulkan/android-buffer.h).
Vulkan imports each as dedicated memory. EGL imports the same allocation for
the final rotated blit after ownership transfer and completion. Display needs
no CPU pixel copy. The RG DS reduces the 800×480 upper image with the player's
box filter. At 3× the RG DDS images are 1200×720 and 960×720. Colour readback,
viewport scaling and the v2 panel record all use the selected scale. The
Vulkan reader accepts v1 GLES states. A v2 state requires Vulkan with matching
panel sizes.

Select the mesh layout from the driver's vertex buffer format features.
On 2026-12-24 the RG DDS Adreno reported no vertex fetch support for
`R8G8B8A8_SSCALED`, `R8G8B8A8_USCALED` or `R16G16_SSCALED`. Its float3
and float4 inputs passed the same query. The renderer expands the game
attributes to float4 on that device, preserving the integer values. Merge
the catalogue scores for both layouts before ranking so two workers cannot
write the same pipeline slot. The USA Rev 1 catalogue has 3,165 distinct
jobs after this merge. The RG DS retains all 3,644 jobs and can still use
the compact layout. The ROM catalogue check compares both sets to the
host recipes.

On 2026-12-23 the RG DS Mali-G52 prepared 3,644 variants in 130.7 s with
empty caches. With both caches populated, preparation took 4.33 s and the
first picture arrived 5.33 s after GPU identification. On the same title
input through guest frame 1500, the app counted 1,220 audio underruns with
live compilation, four after cold preparation and one on the warm run.
Against GLES at frame 1500, 113 of 307,200 upper pixels differed by more
than two channel levels. The largest lower difference was one level.
These measurements cover the title on the RG DS only.

### What the catalogue predicted

The [coverage study][coverage] used one vertex and 257 distinct observed
fragment sources across the union. The first five routes informed the
rules. The two later groups tested the frozen prediction. The later
catalogue includes 24 template-derived jobs added after inspecting the
holdouts. Only the frozen column measures the original prediction on them.

| Distinct group | Observed | Frozen hits | Later hits | Resident hits |
| --- | ---: | ---: | ---: | ---: |
| Five routes | 228 | 224 | 225 | 140 |
| Boss Rush additions | 142 | 139 | 141 | 40 |
| Menu, item and song additions | 12 | 12 | 12 | 7 |
| Union | 382 | 375 | 378 | 187 |

The later catalogue covers 98.95% of observed variants. Four unpacked
variants remain unexplained. Of 3,644 candidates, 3,266 never appeared in
these recordings. This says little about their value elsewhere in the game.
Measure the cost of misses as well as their count. In [cold Kokiri][routes],
retaining only the prefix started in 56.11 s but introduced 17 new fragment
sources during play and 579 underruns.

### Schedule the work

The host compiles distinct converted fragment text once. On 2026-12-22
all 1,073 used fragment binaries matched the earlier ARM64 output byte for
byte. The one vertex binary differed, so the Plus still compiles it. The
host SPIR-V pass took 20.99 s and the private executable grew from
14,495,544 to 22,933,248 bytes. Include build time and storage in the
tradeoff.

```text
host     generate jobs, rank them, embed sources and fragment words
render   validate snapshot, resolve stages, allocate resident slots
render   promote learned repeats, append genuinely new learned jobs
workers  create one job per distinct binary first, then reuse jobs
workers  keep resident handles, destroy unused transient handles
render   join all workers, start guest and audio, learn live misses
```

The [queue][queue] changes execution order while preserving slot assignments.
Workers read immutable stage data and each retained output has one writer.
A transient handle has never been submitted. Destroying it leaves the driver
an opportunity to reuse compiled data. Confirm that benefit on the target.
The original host experiment kept 768 jobs and warmed 2,876 transient
jobs. The release player now keeps 884 and warms 2,760 on a fresh cache.
Four workers run only during preparation. Compare one, two, three and four
under the same memory and thermal constraints before choosing a count.

**Rejected shortcut.** Combining fog on and off in one shader reduced
1,073 distinct modules to 539. Scheduling different binaries first then cut
cold Kokiri from 120.204 to 77.146 s in that experiment. The menu and song
route dropped from 57.447 to 55.788 FPS and one personal route lost 2.059 FPS.
We retained separate shaders. A boot-time win can impose a cost on every
subsequent draw.

### Reproduce the host checks

From the repository root, use the [host toolchain](../toolchain.md), a C++20
compiler, Python 3 and glslangValidator. The synthetic test needs no game
data. Its SPIR-V case runs when glslangValidator is present.

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build --target romtool shader-list
python3 tests/tools/rom-recipes-check.py
```

For this port, set `ROMFILE` to your own supported USA Rev 1 dump. Keep
derived data, generated includes, snapshots and executables under `build/`.
For another title substitute your own exporter. The intermediate records
are described in [ROM recipes][rom].

```sh
out=build/vk/study
python3 tools/linux/vulkan/rom-recipes.py "$ROMFILE" "$out" --spirv
python3 tools/linux/vulkan/recipes.py --catalog "$out" --precompile > "$out/recipes.inc"
```

Inspect `coverage.json`, `origins.json` and `archives.json`. The generator
checks that `boot.bin` is an exact prefix of `catalog.json` when read with
`sources.bin`. For scoring add `--reference FILE` per trusted capture in
chronological order and `--snapshot FILE` per player snapshot to the first
command. The second command recompiles from current sources. It deliberately
ignores any old SPIR-V in the output directory.

For a [cross-build][play] choose one input to `game-build.sh` with
`PLUS_VULKAN=1 TUNE_PLUS=1`. Use `PLAY_ROM` for one-step generation,
`PLAY_CATALOG` for a prepared directory or `PLAY_RECIPES` for a small
captured list. The first two embed fragment words. A capture-only build
compiles on the device. A build without any list can learn on demand.

## Pace the producers

A fast GPU cannot produce a missing guest pose or refill the audio device.
The game steps at 30 Hz. Optional intermediate poses target 60 Hz on the
upper panel while the lower panel normally receives 30 pictures per second.
Track guest steps, optional poses, published records, submissions and flips
separately. A fast average can hide a burst of missed poses.

- [Deferring waits on idle records][idle] raised the upper rate from 40.91
  to 47.53 Hz in a short comparison. Copying a record to free its slot
  earlier instead raised mean delay from 88.02 to 95.55 ms in another
  comparison. Measure time from publication to flip as well as throughput.
- [Rendering into the destination image][direct] removed a transfer draw
  and a full image write and read per changed screen. During the flash the
  upper rate went from 52.45 to 56.50 pictures per second. Test the final
  scale, alpha and orientation when combining passes.
- The [pacing experiment][pace] primes audio once before playback. The
  initial wait is bounded to 200 ms after the first block arrives and can
  end on pause or shutdown. Playback never waits for a refill. One source
  block is 160 stereo samples at 32,728 Hz, about 4.89 ms. The output
  stream runs at 48 kHz. Count inserted silence in output frames.
- With at least 14 unread source blocks, the experimental guest can limit
  publication to two outstanding records. When audio runs low it can use
  all three slots. The Vulkan player at the 22-block target requires
  16 unread blocks for an optional pose. Other configurations still
  use eleven. In two Plus trials from frame 11601 of 20261221-232821,
  this raised the fifth percentile of the reserve from eight to 14
  blocks without increasing the fill target. See the [paired replays](
  ../../tools/linux/vulkan/README.md#adaptive-poses-and-audio-reserve).
  More queued work can delay input.
- A free boundary slot allows direct recording. If busy, capture locally
  and copy at publication. Publish only after writing the header and payload.
  [Guest tracing][guest] found that the work between publication and the
  next DSP write mattered too. Looking ahead across recently used command
  list pages reduced faults in the tested window. Verify the resulting
  record bytes before attributing a speedup to less work.
- During a stall, align the end and duration of each driver call with
  display gaps and audio windows. A [Boss Rush trace][rush] showed 13
  pipeline calls costing 2.602 s near 944 s, with 2.625 s of silence in the
  enclosing windows. Other stalls occurred without a pipeline creation.
  Investigate queue waits, GPU fences, guest publication, DSP reserve and
  thermal throttling separately.

## Run a controlled comparison

1. **Freeze the workload.** Record the build and driver identities, scale,
   display settings, save, input, length, audio settings and clock profile.
   Isolate each replay under its own test directory. Keep the player's data
   untouched. [Short replay windows](09-performance.md#short-replays-from-a-savestate)
   work where the renderer can restore all attachments. Use a boot run for first-use costs. Include warm-up, the event and recovery.
2. **Control both caches.** Compare empty Mesa and no snapshot, copied Mesa
   alone, then copied Mesa with its matching snapshot. A different executable
   needs its own cold seed. Use clean copies for each repeat. Keep preparation
   and guest startup times separate. Sum of worker times measures concurrent
   work and can exceed wall time. Time through the final join.
3. **Prove the work ran.** Require the expected number of records read,
   published and done. Compare uploads, material counts, state counts,
   observed variants and missed poses. Inspect timeouts, drops, underruns,
   audio tail and memory headroom. Sample both panels. Record the worst
   second and longest intervals alongside the mean.
4. **Check pixels separately.** First compare two paths within one API,
   then compare against the reference renderer and the original behaviour.
   Compare the image selected by the guest, including held frames. In the
   [180-frame dual check][two], 298 upper pixel positions differed from GLES
   by more than two levels, with a maximum difference of 246. Lower-screen
   differences were at most one level. The complete free-play runs had no
   equivalent pixel comparison. Menu, inventory, song effects and attachment
   readback still need visual checks.
5. **Repeat over the full route.** Keep traces and diagnostic readbacks out
   of headline timings unless both arms use them. Compare matched frames,
   including skipped work and later recovery. Keep the baseline if a
   microbenchmark improves at the expense of live play.

### Read a free-play trace

Set `VK_PLAY_TRACE=1` for a diagnostic run. A 20,172-record input needs
`--frames 20171` because record zero counts. Give `--measure` enough time
to finish. The [123,399-record example][rush] used 2,600 seconds. To
collect recipes separately, set `VK_SKIP_PREPARE=1` and point
`VK_CAPTURE_RECIPES` at a fresh absolute path in the isolated test tree.
This bypasses the snapshot and changes timing.

The following example reads one complete prepared run. Set `LOG` to the
local copy of its `app.log`. It counts new displayed pictures using the
interval between the first and last KMS timestamps on each panel. The
preparation line separates the worker samples from the synchronous misses
in play. A stage miss means an application translation. A pipeline call
can still be a driver cache hit.

```sh
python3 - "$LOG" <<'PY'
import re, sys
from pathlib import Path

text = Path(sys.argv[1]).read_text(errors="replace")
if "lines dropped here" in text:
    raise SystemExit("Incomplete trace")
boot, live = text.split("states prepared in ")
end = re.search(r"END ok: frames read (\d+), published (\d+), done (\d+)", live)
if not end or len(set(end.groups())) != 1:
    raise SystemExit("Incomplete replay")
print("end counter", end[1], "preparation ms", live.split()[0])
for panel in (0, 1):
    flips = re.findall(rf"^VK_FLIP {panel} (\d+) (\d+)$", live, re.M)
    if any(int(frame) != i for i, (_, frame) in enumerate(flips, start=2)):
        raise SystemExit("Missing or unordered flips after the initial mode set")
    stamps = [int(x) for x, _ in flips]
    gaps = [b - a for a, b in zip(stamps, stamps[1:])]
    if not gaps or min(gaps) <= 0:
        raise SystemExit("Missing or unordered panel timestamps")
    fps = len(gaps) * 1e9 / (stamps[-1] - stamps[0])
    print("panel", panel, "FPS", round(fps, 3), "max gap ms", max(gaps) / 1e6)
calls = [float(x) for x in re.findall(r"VK_COST [\d.]+ pipeline ([\d.]+)", live)]
print("stage misses", live.count(" stage_miss "), "pipeline calls", len(calls),
      "max ms", max(calls, default=0))
PY
```

Check the counters against the intended input even if all three agree.
After a restore they include the skipped prefix. Use `renderer: frames`
for the number of records processed in that run. `VK_FLIP` reports
nanoseconds. `VK_COST` reports monotonic end time and
elapsed time in milliseconds. Use `WINDOW`, `LEDGER` and `END` for the
remaining checks. An enclosing window can include unrelated work.

The flip time comes from the kernel. A gap between flips can start
in the handler of the **previous** event. In [Kokiri on the Plus](
../../tools/linux/vulkan/README.md#kokiri-at-the-save) a trace write
held the lock for both panels across several refreshes. During play both
traces now use the app's log thread. Reject an incomplete trace if
the ring reports dropped lines or a panel skips a queued ID.

## Diagnose a regression

These are starting tests. A symptom alone does not establish a cause.

| Symptom | First comparison | What to inspect next |
| --- | --- | --- |
| A new effect stalls once | Replay with a cold cache, warm Mesa alone, then both caches. | A stage miss points to new source or invalidation. An expensive pipeline call with a stage hit points to a new variant or driver work. With neither, check texture upload and guest waits. |
| Boot takes minutes even with embedded SPIR-V | Count distinct fragment binaries and long driver calls. Compare queue order at the same worker count. | Look for workers building equivalent variants concurrently. Compare wall time and peak memory before adding threads. |
| A screen briefly shows an old image | Log transfer destination, FBINFO address, slot, crop and pending fence on draw and idle records. | Temporarily serialize both APIs. If the symptom disappears, inspect ownership, waits and slot reuse. Verify again without readback. |
| Corruption appears after changing rooms | Force frequent resource recycling in a diagnostic build. Repeat once with command reuse disabled. | Check descriptor lifetime, references to old images, mesh age and mip invalidation. |
| A fast path changes a few pixels | Compare matched captures within one API with a single optimization enabled. | Check depth precision, packed defaults, orientation, blend constants and dynamic state before accepting a tolerance. |
| Good mean FPS, uneven motion or broken audio | Plot flip gaps, missing queued IDs and audio reserve around the same guest records. | Separate withheld poses, skipped presentations and slow draws. Compare the next DSP write, frame queue occupancy and the recovery window. |

## Reference results for a new comparison

The [eight full runs][final] of 2026-12-22 used the same recordings as the
previous full catalogue. The old player compiled both stages on ARM64 with
three pipeline workers. The new one embedded host fragments and used four
workers with the reordered queue.

| Measure | Previous | Retained |
| --- | ---: | ---: |
| Cold Kokiri preparation | 197.180 s | 153.223 s |
| Cold Boss Rush preparation | 197.586 s | 156.501 s |
| Six warm preparations | 3.589–3.635 s | 3.328–3.359 s |
| Kokiri upper FPS | 59.475 | 59.475 |
| Boss Rush upper FPS | 58.884 | 58.787 |
| Menu and song upper FPS | 57.447 | 57.135 |
| Audio underruns across all routes | 36 | 33 |
| Inserted silence across all routes | 11,391 samples | 8,918 samples |
| Live pipeline creations | 367 | 367 |
| Stage misses during play / guest or app timeouts | 0 / 0 | 0 / 0 |

All 239,704 records completed. The snapshot payloads matched after removing
the CRC and build identity. The longest live creation took 7.673 ms. Boss
Rush still spent 372.878 ms in live pipeline creation versus 137.796 ms
previously. Its upper rate fell slightly below the 58.8 FPS target. One run
per route cannot resolve small differences. The main remaining startup
cost is the driver. On cold Boss Rush the four workers accumulated about
609 seconds inside pipeline creation over 156.5 seconds of preparation.

## Sources

| Work to adapt | Implementation in this repository |
| --- | --- |
| Display and timing | [Linux KMS](../../app/linux/kms.cpp), [ALSA](../../app/linux/audio_alsa.cpp), [guest capture](../../runtime/hle/capture.cpp) |
| Translation and draws | [Live decoder](../../tools/linux/vulkan/replay-native.cpp), [GLSL conversion][converter], [stage compiler](../../tools/linux/vulkan/play-shader.cpp), [draw layout](../../tools/linux/vulkan/scene.h) |
| Submission and lifetime | [Queue and recordings](../../tools/linux/vulkan/boss-vk.c), [game loop](../../tools/linux/vulkan/game.inc), [DMA-BUF](../../tools/linux/vulkan/dmabuf.h), [geometry](../../tools/linux/vulkan/geometry.h) |
| Preparation | [Material exporter](../../runtime/pica/replay/shaderlist.cpp), [candidate selection](../../tools/linux/vulkan/rom-recipes.py), [embedding](../../tools/linux/vulkan/recipes.py), [worker queue][queue], [snapshot][cache] |
| Reproduction | [Build](../../tools/linux/vulkan/game-build.sh), [launcher](../../tools/linux/vulkan/play.sh), [synthetic checks](../../tests/tools/rom-recipes-check.py), [experiment log][log], [open points](../open-points.md) |

[log]: ../../tools/linux/vulkan/README.md
[panel]: ../../tools/linux/vulkan/README.md#native-results-on-the-plus-2026-12-21
[driver]: ../../tools/linux/vulkan/README.md#device-attempt-2026-12-21
[draw]: ../../tools/linux/vulkan/README.md#ganondorf-draw-replay-on-the-plus-2026-12-21
[external]: ../../tools/linux/vulkan/dmabuf.h
[gpu]: ../../tools/linux/vulkan/README.md#gpu-time-by-pass-on-the-plus-2026-12-21
[idle]: ../../tools/linux/vulkan/README.md#idle-records-and-extra-pictures-on-the-plus-2026-12-21
[direct]: ../../tools/linux/vulkan/README.md#rendering-directly-to-the-shared-images-on-the-plus-2026-12-21
[two]: ../../tools/linux/vulkan/README.md#both-screens-and-displaytransfers-on-the-plus-2026-12-21
[fixed]: ../../tools/linux/vulkan/README.md#full-encounter-with-the-same-build
[final]: ../../tools/linux/vulkan/README.md#shorter-cold-preparation-on-the-plus
[dma]: ../../tools/linux/vulkan/README.md#dma-buf-handoff-on-the-plus
[indices]: ../../tools/linux/vulkan/README.md#indexed-draw-diagnosis-on-the-plus-2026-12-21
[geometry]: ../../tools/linux/vulkan/README.md#reusing-expanded-geometry-across-frames
[packing]: ../../tools/linux/vulkan/README.md#compact-native-vertex-formats-on-the-plus-2026-12-21
[instances]: ../../tools/linux/vulkan/README.md#adjacent-instances-on-the-cached-sequence
[specialize]: ../../tools/linux/vulkan/README.md#vertex-specialization-and-command-reuse-on-the-plus-2026-12-21
[first]: ../../tools/linux/vulkan/README.md#first-use-of-a-shader-pair-on-the-plus-2026-12-21
[cpu]: ../../tools/linux/vulkan/README.md#hot-cpu-runs-on-the-plus
[boot]: ../../tools/linux/vulkan/README.md#pipeline-preparation-on-the-plus-2026-12-22
[converter]: ../../tools/linux/vulkan/play-glsl.h
[cache]: ../../tools/linux/vulkan/play-cache.h
[controls]: ../../tools/linux/vulkan/README.md#cache-controls
[derive]: ../../tools/linux/vulkan/README.md#derivation-and-boundaries
[coverage]: ../../tools/linux/vulkan/README.md#coverage-and-cost
[routes]: ../../tools/linux/vulkan/README.md#complete-rom-catalogue-replays-on-the-plus
[queue]: ../../tools/linux/vulkan/play-resources.h
[rom]: ../../tools/linux/vulkan/README.md#rom-recipe-experiment-on-the-plus-2026-12-22
[play]: ../../tools/linux/vulkan/README.md#free-play-on-the-plus
[pace]: ../../tools/linux/vulkan/README.md#pacing-the-guest-renderer-and-audio-on-the-plus
[guest]: ../../tools/linux/vulkan/README.md#guest-work-before-the-next-dsp-write-on-the-plus
[rush]: ../../tools/linux/vulkan/README.md#boss-rush-and-local-shader-snapshots-on-the-plus-2026-12-22
