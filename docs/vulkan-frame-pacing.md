# How a Vulkan renderer got close to 60 FPS on a small Linux handheld

In an early live comparison the display showed **38.95 pictures/s with
OpenGL ES and 37.99 with Vulkan**. We already had a faster Vulkan renderer
in a simpler test. Where had the time gone?

We found the answer by following a single missing picture backwards from the
display. Sometimes the GPU had finished drawing it and the presenter discarded
it. Sometimes the CPU was waiting for a GPU job whose result it did not yet
need. And in the last stretch, the missing pictures had never been drawn.
The producer had seen too little sound left in the audio buffer and declined
to draw a second view of the scene.

The changes that worked together were to make each draw cheaper on this
driver, eliminate a full-image round trip, prepare the next commands while
the GPU was busy, and control how far the producer could get ahead. Preparing
pipelines before playback tackled a different problem, long stalls on first
use. The distinction matters when deciding which change to try first.

| Question | Section |
| --- | --- |
| What does the FPS number count? | [Results](#what-reached-60) and [interpolated motion](#one-simulation-two-opportunities-to-show-motion) |
| Where did a picture disappear? | [Trace a missed refresh](#follow-one-missed-refresh) |
| Why was the first Vulkan version slow? | [Draws and shader work](#make-the-work-fit-the-gpu) |
| Which copies and waits can go? | [From draw to display](#shorten-the-path-from-a-draw-to-the-display) |
| How can sound affect the frame rate? | [Queue depth and pacing](#why-waiting-longer-made-pictures-arrive-earlier) |
| Why does a new scene still hitch? | [Preparation and caches](#keep-compilation-out-of-the-frame-deadline) |
| Does it hold up over time? | [Long runs](#what-remained-in-longer-runs) and [test procedure](#how-to-repeat-the-investigation-in-another-engine) |

## What reached 60

Device measurements from 21–23 December 2026. **FPS here counts completed
Linux KMS page flips on the main display.** The simulation advances 30 times
per second. An optional second view interpolates motion. The auxiliary
display normally receives 30 updates per second. The renderer is experimental.

| Workload | Main display | What the mean hides |
| --- | ---: | --- |
| Short stress test with known resources, eight repeats | 60.00 FPS | All 880 expected intervals took one refresh in the measured window. Startup still had gaps. |
| Fixed sequence, 9,435 input records, two runs with the same settings | 59.89 and 59.88 FPS | 17 and 18 double intervals. The slowest seconds had 54 and 52 new pictures. No logged audio loss. |
| General renderer, eight different inputs from boot, prepared catalogue | 55.788–59.475 FPS | One run per input. The longest input delivered 58.787 FPS with 185.792 ms of inserted silence. |
| Later build with colour readback support, same eight inputs | 55.677–59.439 FPS | The longest input delivered 58.685 FPS. None of these eight exercised a colour read. |

The two long fixed tests used a resource list tailored to that recording and
24 audio blocks. The general renderer uses 22 blocks and resolves resources
as they appear. It has to handle changing materials and destinations. Use the
fixed test to study a mechanism and the general tests to estimate what a user
might see. No equivalent long comparison isolates the API change alone.
Each before-and-after pair below has its own control. The experiments
use different builds, windows and amounts of optional work. Adding the
individual FPS gains would double-count changes.

The test system ran Linux on a Rockchip RK3568 with a Mali-G52, about
981 MiB RAM without swap and two 1024 × 768 panels. The scene targets
were 480 × 800 and 480 × 640
in rotated coordinates. The Vulkan graphics queue rendered both views.
OpenGL ES (GLES) still rotated and scaled the shared images, added overlays
and passed the result to the display system. This distinction matters for
both timing and synchronization.

## One simulation, two opportunities to show motion

At 60 Hz a refresh takes about 16.67 ms. A 30 Hz simulation has about
33.33 ms per step. Simply running the original update loop twice as often
would double the speed of a simulation that advances by a fixed amount per
call. Repeating the same image would leave motion at 30 Hz.

We kept two adjacent snapshots of the visible state. Once step N was
available, the renderer could draw a view halfway from N−1 to N, then the
view at N. Both views went through geometry, depth testing and shading.
This requires access to scene state. A backend fed only finished pixels
cannot implement this method by changing its presentation mode.

| Relative display opportunity | Main view | Auxiliary view | Simulation work |
| --- | --- | --- | --- |
| 0 | Pose N−1 | N−1 | Previous completed step |
| 1 | Halfway from N−1 to N, if eligible | Hold previous | Step N has already been computed |
| 2 | Pose N | N | Reuse the result of step N |
| 3 | Halfway from N to N+1, if eligible | Hold previous | Step N+1 has already been computed |

This is the desired sequence of poses. Actual display addresses and queued
flips can shift when each one appears. Interpolation also introduces a
dependency on the newer state. Measure its effect on latency.

- Keep previous and current camera and model transforms, including bone
  transforms. Match objects by stable identity. Interpolate translation and
  use quaternion interpolation for rotation. Averaging the elements of two
  rotation matrices can shrink a turning object.
- Suppress the intermediate view across camera cuts, missing cameras and
  missed deadlines. Use the current pose for a teleported or newly created
  object. Reset history after a load. An interpolated camera through a wall
  is a rendering bug even when the frame arrives on time.
- Audit draw functions for side effects. Queue sorting, UI updates and
  animation advances can hide inside draw calls. Run each once per step.
  Restore the true transforms before normal rendering, persistence or the
  next update. In this implementation, repeating updates caused a crash on
  a scene transition.
- Particle vertices computed by the simulation, some effects, texture
  animations and UI can still change at 30 Hz. Test temporal behaviour as
  well as individual screenshots. A second draw can consume random values.

For an engine that already simulates at 60 Hz, keep its normal updates.
The scheduling, resource lifetime and measurement techniques below still
apply. Only discard work explicitly designed to be optional.

## Follow one missed refresh

Carry a step ID, pose ID, output ID and destination through the whole chain.
A **record** is one ordered packet of commands and changed memory. It may
contain zero draws. A **submission** sends work to the GPU. A **flip** is a
completed display update. Their counts need not agree.

```text
30 Hz simulation ──┬── audio blocks ── source ring ── resampler ── ALSA
                   │                        │
                   │                 unread block count
                   │                        ↓
                   └── choose poses ── publish records into three slots
                                                ↓
                         decode state, resolve meshes and textures
                                                ↓
                         CPU records B while GPU executes A
                                                ↓
                         shared colour images, selected by address
                                                ↓
                         GLES composition ── KMS flips per output
```

Look at the first event that differs from a good run.

| Evidence for the missing pose | First place to investigate |
| --- | --- |
| Never requested | Camera discontinuity, CPU load estimate, audio reserve, backlog |
| Requested, late to publish | Busy slots, local copy, dirty memory scan, producer scheduling |
| Published early, submitted late | Pipeline creation, texture upload, command recording, premature waits |
| Submitted early, completed late | Vertex path, overdraw, transfers, GPU clock, earlier queued work |
| Completed in time, missing at the display | Destination selection, skip policy, ownership handoff, target refresh |
| Complete and punctual, visibly wrong | Stale inputs, repeated image, transform history, colour or depth mismatch |

An early 30 Hz control illustrated the last part of the chain. The presenter
could skip a changed image and its repeat under queue pressure. Vulkan then
showed only 15.47 pictures/s on the main panel. Preserving the changes
raised this to 30.41. Some intervals were now too short. Enforcing the
intended two-refresh spacing delivered 30.00 on both panels, with all 220
measured intervals per panel correct. Render processing averaged 10.65 ms
per step versus 15.94 for GLES, excluding presentation waits. The saved
5.29 ms gave headroom. It did not guarantee that the producer would make
every extra pose.

## Make the work fit the GPU

### Check the real device and the actual operation

On this system a private Vulkan loader and PanVK 26.1.6 ran alongside the
system Panfrost GLES driver. PanVK reported a non-conformance warning.
Launches from a shell could run the GPU at 200 MHz while the normal launcher
used 800 MHz. A translation-layer experiment even selected software
rendering. Log both renderer names, the active device and clock limits
inside the tested process. Use the normal launch path for comparisons.

Start with an asymmetric image, known corners, distinct red and blue
channels and nontrivial alpha. Rotate and scale it exactly as production
will. Compare every output pixel with a CPU reference. In the two-panel
test GLES took 2.216 ms and a Vulkan graphics pass took 1.776 ms through
completion. A storage-buffer compute version took 4.791 ms in a separate
series. This justified trying a graphics pass. It said little about a
scene with hundreds of draws, uploads or an audio deadline.

### Isolate an unexpectedly expensive indexed path

One captured frame contained 464 draws. We held topology, draw order,
shaders, textures and descriptors fixed. Each full trial had 20 warm-ups
and 100 timed frames. Repeated entries below average the run medians.

| Representation on the same frame | Time through completion |
| --- | ---: |
| GLES reference | 26.039 ms |
| Vulkan with original indices | 58.954 ms |
| Vulkan with vertices expanded once in index order, non-indexed draw | 25.932 ms |
| Same expanded vertices with linear indices 0, 1, 2, … | 60.568 ms |
| Expand on the CPU every frame and draw without indices | 29.961 ms |

The linear-index control was decisive. It kept the expanded data and
removed index reuse as an explanation. Reintroducing the indexed command
brought the cost back. In a separate sweep, using indexed commands for
0, 116, 232, 348 and 464 draws raised the median from 25.950 through
35.051, 43.673 and 52.375 to 60.668 ms. Meanwhile command recording
*decreased* from 4.502 to 2.661 ms. Following only CPU recording time
would have favoured the slow path.

This isolates an execution path on one driver. It does not identify a
driver implementation detail. Re-run the sweep on every target before
expanding meshes. Here expansion added 40,789 vertices, almost 5 MiB at
128 bytes per vertex. A different GPU may benefit substantially from
indexed reuse.

For a safe expansion, gather complete attribute tuples in primitive order.
Check primitive restart, base vertex, topology, instance attributes and
shaders reading the vertex index. If a shader uses the original index,
preserve that value explicitly or keep the indexed path. Compare the
resulting colours and depth-sensitive cases. All three sampled frames
matched the indexed Vulkan colour output byte for byte.

### Cache geometry separately from material state

A material or camera change can leave geometry reusable. Find candidate
meshes cheaply from selected words, then compare the complete relevant
vertex and index bytes, format and fixed attributes. Protect the old range
until its final GPU reader completes. On a write either allocate a fresh
range or wait for that specific range to become free.

A packed 36-byte input covered 90.2% of submitted vertices in one test.
Peak geometry storage fell from 5,033,472 to 1,817,152 bytes. Mean time
improved by only 0.178 ms. On a machine with no swap the storage saving
can justify the work on its own. Verify vertex format support and preserve
the difference between scaled integer values and normalized values.
Keep a validated full-precision path for layouts that cannot be packed.

### Let counters choose the next shader change

The graphics queue exposed no usable timestamp bits. We sampled Linux
DRM engine counters per client, identified the two APIs separately and
counted duplicate file descriptors only once. On the main pass, mean
fragment time was 7.076 ms for GLES and 7.074 ms for the Vulkan path.
Vertex plus tiler time rose from 5.020 to 6.392 ms. That counter combines
two stages. It was sufficient to choose an experiment.

Removing vertex outputs unread by the fragment shader cut mean elapsed
time from 26.998 to 24.136 ms in a fixed sequence. A later arithmetic
rewrite saved 0.017 ms and made p95 worse. Narrowing a texture coordinate
is safe only when all consumers use the retained components. Treat
constants inferred from a trace as hypotheses. Check them at runtime
or prove them from the program before specializing.

Counters can overlap. A fence measures remaining work when the CPU
arrives, including scheduling delays. A faster CPU can produce a longer
wait. Repeat tests without diagnostic fences between passes and compare
whole-frame time, CPU time and display intervals separately.

## Shorten the path from a draw to the display

### Share storage, then remove the intermediate pass

The first interop experiment replaced a CPU readback with a DMA-BUF shared
between Vulkan and EGL. Elapsed time dropped from 31.087 to 29.134 ms.
In a separate pair, exporting a semaphore as a sync file and queuing an
EGL wait reduced 29.327 to 28.227 ms. The GLES control took 26.200 ms.
Sharing alone still left a transfer pass and synchronization costs.

The next opportunity was in the transfer itself. For the approved formats
and scale, the transfer selected a destination, reversed rows and made
alpha opaque. The final display shader already had to sample each image
for rotation and scaling. It could also reverse the rows and set alpha.

```text
Before   shade → private colour → read, flip, set alpha → shared colour → compose
After    shade ────────────────────────────────────────→ shared colour → compose
```

At 480 × 800 × 4 bytes, avoiding one full write and one full read removes
3,072,000 bytes of logical image access per main update. The second view
saves 2,457,600 bytes per update. At 60 and 30 updates/s respectively that
is about **258 MB/s** in decimal units. This is a calculation from image
sizes. Tiling, caches, compression and actual update frequency determine
how much external memory traffic disappears.

In a four-run-per-arm comparison at equal scheduling margin, direct
rendering raised main delivery from **53.68 to 57.24 FPS**. The heavy
part alone went from 52.45 to 56.50. Mean publication-to-flip time fell
from 70.89 to 67.98 ms. In a separate correctness pass, all 358 selected
images matched after applying the display transform. A sample of both final
panels matched byte for byte between the two Vulkan paths.

**Conditions for combining passes**

1. Enumerate every consumer. If another pass reads intermediate colour,
   depth, original alpha or a region outside the panel crop, preserve those
   semantics. The display transform belongs at the last consumer that
   needs it. A presentation crop must never truncate the stored image.
2. Select the attachment by its logical destination. Keep crop and valid
   contents per address. The display can select an older address. Track
   both outputs even on records without draws.
3. Verify external image support for the exact usage, format and modifier.
   Query plane offsets and row pitches. This device accepted linear RGBA8
   exported to EGL as DRM ABGR8888 with a 1,920-byte pitch for width 480.
   Repeat with a padded width and an asymmetric pattern on another device.
4. Define ownership in both directions. Here Vulkan releases to the foreign
   queue family in GENERAL layout. Before GLES samples a pending destination,
   the live path checks Vulkan fence completion. Before Vulkan submits work
   that reuses the image it waits for GLES with `glFinish` and records an
   ownership acquire for the GPU. The queued EGL wait above was a separate
   test. An image layout transition by itself does not retire CPU buffers.
5. Check the result **after** the consumer. Reading it back just before
   handoff may force completion and hide a synchronization bug.

A later readback experiment exposed the cost of an exception. A copy could
request colour before the destination was known. The renderer executed
the pending draw prefix into a private target, synchronized colour writes
with a transfer read, copied to host-visible storage, synchronized and
invalidated the CPU mapping, then replayed the full pass for presentation.
Reads of already completed outputs could use the retained image. Keeping
that work conditional protects the common case. A dedicated host-cached
buffer and more efficient conversion reduced inserted silence in one
diagnostic window from 14.023 s to 0.938 s. Both runs included a screenshot
stall and underruns remained. Treat render-to-texture workloads as a
separate test class.

### Wait at the point of reuse

Consider a draw, an empty record and another draw. The empty record can
change display selection without submitting any GPU work. An unconditional
wait there idles the CPU. Advancing a resource ring there can also make
storage appear safe to overwrite while the GPU is still using it.

```text
Earlier    CPU   record A | wait for A | idle packet | decode and record B | submit B
           GPU            | execute A  |              idle                  | execute B

Overlapped CPU   record A | idle packet | decode and record B | check dependencies | submit B
           GPU            | execute A ....................... |                    | execute B
```

The diagram shows dependencies, not measured durations. Use a generation
per actual use of GPU storage. Keep a completion token for the last use of
each mapped range, command buffer and output. Apply all state changes in
order. Defer a wait only while the next operation is independent.

- Alternate two uniform banks and two command recordings. On a miss record
  into the available buffer while the other is executing. A hit can select
  an existing recording. Verify it is eligible for submission before reuse.
  Protect geometry and descriptors for the same lifetime.
- Submit the first ready view while preparing the second. Use disjoint
  input ranges. In this single-queue design the fence on the final
  submission covers both. Additional queues would require their own
  dependency handling.
- Drain affected work before recycling an upload area, evicting bound
  resources, reading an unfinished image or exiting. A held output can
  outlive many command packets.

Deferring idle waits alone raised **38.63 to 44.18 FPS** with the same
pose policy. Later, recording ahead cut elapsed render work per logic
step from 25.96 to 22.17 ms and p95 from 32.10 to 26.87 ms. Mean FPS
moved only from 57.39 to 57.94, with overlapping run ranges. Mean
publication-to-flip fell from 69.79 to 66.25 ms. Late targets fell from
94/836 to 2/846, though a single slip could make many subsequent pictures
late. Look at all four measures.

### Reuse work at the right level

| Reused object | What establishes a hit | What still runs |
| --- | --- | --- |
| Decoded draw state | Full relevant registers, program identity and active fog data | Live floats, texture contents, guards, mesh resolution, uniform packing |
| Texture | Format, dimensions, mip chain and unchanged source bytes | Check writes, including partial overlap |
| Mesh | Format, inputs, indices and fixed attributes | Select current material and transforms |
| Command recording | Ordered bindings, offsets, counts, dynamic commands, destination and ownership state | Update safe input ranges and submit all recorded work |
| Finished image | Same visible contents and valid storage for every reader | Display selection, synchronization and presentation |

The state lookup sampled a few registers to select one of 32 sets with
four entries each. It compared the entire key on a hit. For pure register
stores, only the last masked value may matter. Preserve checks for packet
length, masks and side effects such as triggers or transfers. Together,
fast stores and decoded-state reuse cut render CPU from 12.300 to
11.589 ms on matched regular records during the stress interval.

A texture page map marked each 4 KiB page touched by any mip level. A write
to unmarked pages could skip scanning textures. Marked pages still required
an exact overlap check. Geometry invalidation ran independently. On 375
regular records with matching sampled CPU limits, adding the filter to the
state table reduced 6.504 ms to 6.262 and 6.204 ms in two runs. This subset
excludes many demanding records.

In a fixed sequence two recent command recordings hit 77 times in 120
frames. Yet **the short live test that delivered all 880 intervals reused
zero main-view command buffers**. Changing offsets alone can break a
match. Keep recording cheap on misses. Similarly, adjacent instancing
reduced 46,404 draws to 24,682 calls in a fixed test. The general renderer
leaves it off. Never infer that a successful benchmark optimization was
required for every later result.

## Why waiting longer made pictures arrive earlier

The producer writes command packets into three shared slots. The renderer
releases each slot after consuming it. Filling all three immediately left
the producer nowhere to build the next record. It built the packet in
private memory, waited for a slot and copied it during publication. That
extra work competed with preparing the next view and supplying sound.

The solution was to keep one slot available **while enough sound remained**.
The producer could spend more time asleep at publication and then write
the next record directly into its slot. When the reserve dropped, the
producer could use all three slots again, so the frame limit would not
unnecessarily hold up work needed to feed the audio device.

### Three different thresholds

A source block holds 160 stereo sample frames at 32,728 Hz, about 4.89 ms.
The output runs at 48 kHz with a 40 ms ALSA buffer in the short comparison.
The source reserve and output buffer measure different parts of the path.

| Decision | Tested value | Reason |
| --- | --- | --- |
| Start playback once | 22 blocks ≈ 107.6 ms of source audio | Absorb initial variation. Stop waiting on pause, shutdown or 200 ms after the first block arrives. |
| Limit outstanding records to two | At least 14 unread blocks ≈ 68.4 ms | Leave one of three slots for direct construction. Recheck on wake-up. |
| Allow optional rendering during recovery | At least 11 unread blocks ≈ 53.8 ms, with spare render CPU | Protect the next audio deadline. Ten blocks or fewer trigger recovery. |

These durations describe queued samples. They do not predict acoustic
latency. The short Vulkan test needed 147.59 ms of wall time on average
to fill its initial reserve. Playback never waits for a full refill in
the middle of a stream.

The simplified publication logic below assumes one producer and an
ordered consumer. The slot holding an unpublished record is private to
the producer. The consumer must finish reading before releasing it.

```text
begin_record(sequence)
    slot = slots[sequence modulo 3]
    if sequence - acquire(completed) < 3
        build directly in slot
    else
        build in local scratch memory

publish(sequence)
    repeat
        check shutdown and pause
        limit = 2 if unread_audio_blocks() >= 14 else 3
        if sequence - acquire(completed) < limit
            break
        wait for progress with a bounded wake-up and recheck
    if built in scratch memory
        copy the completed packet into slot
    finish header and payload
    release_store(published, sequence + 1)
```

Use a consistent sequence origin for all three counters. The consumer
acquires the published count before reading and releases the completed
count afterwards. Have an explicit policy for counter wrap, restart and
wake-ups. Finishing a CPU packet and retiring the GPU inputs referenced
by that packet are separate events.

### The experiment that isolated the queue limit

With the same 22-block prefill, direct writes, vector comparisons and
pose policy, the following short comparison changed the publication limit.

| Metric | All three slots available | Reserve one when audio permits |
| --- | ---: | ---: |
| Main flips in measured window | 435/440 | 440/440 |
| Records built directly, including warm-up | 126/716 | 710/716 |
| Producer process CPU per heavy step | 31.38 ms | 27.73 ms |
| Waiting for a free frame per step | 0.22 ms | 6.87 ms |
| Regular step start to main flip | 77.50 ms | 73.44 ms |
| Main FPS | 59.86 | 60.00 |

The producer waited 6.65 ms longer, used 3.65 ms less process CPU in
the heavy steps and delivered the regular picture 4.06 ms sooner on
average. These clocks cover different work and overlap. Adding their
deltas would give a meaningless time budget. Measuring from step start
also checks whether moving a wait before publication merely made the
publication-to-flip number look better.

### Decide whether to generate the optional pose

The producer checks camera continuity and the simulated deadline first.
It also tracks three occupied slots, a render thread using at least 90%
of one core over four steps, and low audio reserve. Any of these pressure
signals starts recovery. Eight clear steps restore normal operation.
During recovery this experimental path tests every step for eligibility
when the audio reserve is ready and the render CPU has room. An earlier
policy tried only alternate steps. Discard CPU intervals whose initial
counter sample is missing. Counting initialization as one step produced
spurious readings above 250% for one thread.

The target refresh matters too. In a separate comparison reducing the
presentation margin from 11 to 4 ms raised 48.65 to 54.14 FPS and reduced
publication-to-flip from 78.39 to 69.76 ms. The margin affected both
skip decisions and the refresh chosen. Trying 2 ms later failed to improve
the result. Calibrate against real flip timestamps, under load.

### Compare the entire system

Eight interleaved runs per arm, 55 measured logic steps per run, same
input, scale, audio output and 4 ms margin. The pacing package combined
prefill, queue control, direct packet construction, vectorized memory
comparison and the CPU sample fix. The preceding experiment isolated
one part of that package.

| Renderer | Main FPS | Heavy section | Recovery | Slowest second | Delivered / expected | Mean inserted silence per complete run |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| GLES | 45.07 | 41.77 | 53.28 | 39 | 655/880 | 184.27 ms |
| GLES with pacing | 41.79 | 37.94 | 51.50 | 35 | 606/880 | 48.47 ms |
| Vulkan with fast stores and state reuse | 57.74 | 56.92 | 59.76 | 53 | 844/880 | 15.33 ms |
| Same Vulkan path with pacing | 60.00 | 60.00 | 60.00 | 60 | 880/880 | 0.00 ms |

With Vulkan, 27 omitted poses attributed to low reserve and one attributed
to CPU pressure disappeared. All 440 optional poses were generated. The
auxiliary panel held 30.00 FPS. All 4,848 source blocks were consumed.
Before the measured window, ten of 446 main intervals still spanned two
refreshes. Every arm had zero silence *inside* the warm window. Measuring
through shutdown exposed the difference.

The GLES arm hit the 200 ms prefill limit in all eight attempts with only
13 of 22 blocks ready. The same pacing package cost it pictures. This is
why the queue policy must be tuned with the actual renderer running.

## Keep compilation out of the frame deadline

A replay with a complete list of draws can prepare everything ahead of
time. A general renderer discovers new combinations while audio and
display clocks are running. At 60 Hz a 100 ms synchronous miss consumes
six refresh periods. Repeating a warm benchmark will systematically
hide that cost.

### Separate the layers of a cache hit

In a 721-record boot test, a cold driver spent 17.864 s creating
pipelines and playback accumulated 18.81 s of silence. Copying only
the warm Mesa cache cut creation to 62 ms. Playback still lost 1.89 s.
The application still compiled 49 shader stages. Preparing 77 known
layout variants before playback took 19.21 s and eliminated inserted
silence in that test. These are separate single-run controls.

| Layer | Key or identity | Work avoided on a hit |
| --- | --- | --- |
| Shader stage | Stage type, exact source, converter and compiler identity | Source translation and SPIR-V generation |
| Pipeline recipe | Stage identities, vertex layout, fixed state, compatibility inputs | Rediscovering what to build |
| Live pipeline | Full recipe within a compatible device and render context | Driver creation call |
| Material binding | Current images, samplers and descriptor layout | Descriptor setup while resources remain valid |
| Driver cache | Matching driver and device data | Some work inside pipeline creation |
| Recorded commands | Exact ordered calls and resources | Recording those calls again |

For example, one shader pair with depth writes on or off and two vertex
layouts can require four pipelines. A texture change alone can use a new
binding. A uniform value can change behind the same safe offset. A
dynamic viewport can change the command stream without changing the
pipeline. Include topology, culling, depth comparison, blend factors
and operations, colour masks, attachment formats, sample count, layout
compatibility and specialization constants wherever they vary. Persist
rebuild inputs. Process-local handles cannot serve as stable identities.

### Predict, retain and learn

1. Walk the material database before deduplicating source text. Join each
   material to possible mesh layouts, render states, overrides and effects
   assembled in code. The same source can have many valid pipeline keys.
2. Freeze the prediction, then score it on unseen inputs. In this study
   the frozen list covered 375 of 382 distinct observed variants across
   all inputs. After incorporating what the additional tests taught us,
   coverage rose to 378. Only 187 were in the resident subset. The second
   score includes tuning on the test data.
3. Budget live objects. Here 768 resident variants occupied 642 state slots
   because two layouts could share a slot. Another 2,876 transient
   pipelines were created and destroyed before use to warm the driver.
   Test whether the driver retains useful work after destruction. Of 3,644
   predicted variants, 3,266 never appeared in these recordings.
4. Precompile what is reproducible. All 1,073 used fragment binaries
   compiled on the host matched the device output byte for byte. One
   vertex binary differed and stayed on the device compiler. Schedule
   one job per distinct binary before repeats. Four preparation workers
   shared immutable input and each retained output had one writer.
   Join workers before starting real-time playback.
5. On a supported miss, build the exact variant, measure the stall and
   save its recipe for the next start. Report unsupported operations by
   name. Silently dropping them rewards incomplete rendering.
6. Version the local snapshot by executable, data revision, translator,
   compiler and driver. Bound lengths, counts and indices. Reject damaged
   entries before publishing them. Write a temporary file, flush, sync
   and rename after a successful session. Keep the previous good file
   available across interrupted writes.

The device had little memory to spare. Two uniform banks alone took
2 × 1,536 × 4,352 bytes, or 12.75 MiB. The general renderer reserved a
24 MiB geometry arena and 8 MiB of upload staging. A separate 16 MiB
snapshot limit allowed up to 256 additional learned recipes. At an
eviction boundary, drain GPU readers and invalidate recordings that
refer to old descriptor sets before resetting their pool. Keep independent
pipelines alive. Sample system memory during both preparation and play.

### Make the startup tradeoff explicit

In an earlier three-worker comparison on one input, preparing only the
resident subset took 56.110 s cold, then incurred 579 underruns, 5.692 s
of inserted silence and a 1,217 ms main gap. Warming the full catalogue
took 197.180 s, followed by zero underruns and a 117 ms maximum gap.

The later build with host fragments, reordered jobs and four workers took
**153.223 and 156.501 s cold** on two inputs. Six runs seeded from matching
caches took **3.328–3.359 s** to prepare. These times exclude playback.
The work moved to startup carries a real first-use cost. A project with a
short startup budget should test smaller scene-specific lists during
known loading windows and retain a correct miss path.

Two useful negative results follow.

- Restoring an explicit Vulkan pipeline cache on top of a warm Mesa cache
  and application snapshot saved about 39 ms net in one smaller boot
  comparison, with less available memory. On an empty Mesa cache the
  same mechanism had substantial value. Test both starting conditions.
- Combining fog variants through a uniform branch reduced distinct
  fragment binaries from 1,073 to 539. A reordered cold run finished
  preparation in 77.146 s, but one playback comparison fell from
  57.447 to 55.788 FPS. Optimizing compilation can charge every draw
  for a decision that used to happen once.

## What remained in longer runs

In the two 9,435-record tests, recent command-list writes guided how
many adjacent memory pages the producer could prepare on a write fault.
The producer still checked permissions, compared all exposed bytes
before the next GPU read and emitted changes at 32-byte granularity.
Fewer faults can mean more comparisons. A separate host check forced
the same poses and verified identical record indices, payloads and
audio output across the full sequence.

| Same-build fixed tests | Main FPS | Double intervals | Extra packet copies | Slowest second |
| --- | ---: | ---: | ---: | ---: |
| Control A | 59.61 | 61 | 201 | 54 |
| Control B | 59.67 | 52 | 136 | 54 |
| Recent list ranges A | 59.89 | 17 | 23 | 54 |
| Recent list ranges B | 59.88 | 18 | 20 | 52 |

The two improved runs averaged about 0.9% less producer CPU on matched
steps. Fewer copies and a larger audio reserve occurred together.
The logs cannot establish which changed first. Earlier configurations
already reached 59.90 and 59.91 FPS. Skip this optimization entirely
in an engine that does not track memory writes this way.

The slowest second matters more than the second decimal place. In
a separate 24-block comparison the same settings gave 59.90 FPS with
16 double intervals and 59.71 with 45. CPU cooling was active in 101
of 157 samples in the latter run. Sequential tests confound temperature
with other changes. Repeat with controlled thermal conditions.

### Eight inputs from boot

The following table uses completed main-panel timestamps from the
four-worker build with embedded fragment stages. Each row is one
different input. Cold runs A and B started empty. D used a copy of B's
caches. Other warm runs each used a separate copy of A's caches. The
p99 column is the sorted interval at zero-based index floor(0.99 × count).
The long-gap column counts intervals strictly over 50.5 ms.

| Input | Records | Main FPS | Auxiliary FPS | Main p99 ms | Long gaps | Main maximum ms | Inserted silence ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A | 20,172 | 59.475 | 29.907 | 16.745 | 21 | 116.75 | 0 |
| B | 123,399 | 58.787 | 29.932 | 33.334 | 70 | 200.04 | 185.792 |
| C | 14,103 | 59.079 | 29.884 | 33.323 | 19 | 133.34 | 0 |
| D | 13,184 | 57.304 | 29.817 | 33.366 | 29 | 133.34 | 0 |
| E | 21,591 | 57.135 | 29.884 | 33.363 | 30 | 116.67 | 0 |
| F | 15,392 | 56.438 | 29.834 | 33.365 | 34 | 116.67 | 0 |
| G | 14,956 | 57.603 | 29.849 | 33.346 | 28 | 133.35 | 0 |
| H | 16,907 | 55.788 | 29.845 | 33.374 | 30 | 133.34 | 0 |

Input B produced 120,907 main flips in 2,056.664 s between the first
and last event, about 34 minutes 17 seconds. Its median interval was
16.667 ms and p95 was 16.725 ms. **Even p95 looks excellent while the
longest gap lasts 200 ms.** Plot the individual gaps against pipeline
creation, queue pressure, audio reserve, loading and temperatures.

Across 239,704 records there were no live shader-stage misses, yet
367 pipeline creations still occurred during playback. The worst took
7.673 ms. In the later readback build the same eight inputs again made
367 calls and the worst took 125.495 ms. Total inserted silence across
the suite rose from 185.792 to 381.854 ms. None of the eight issued a
colour read. These single runs cannot assign the difference to the new
readback code. A cache-hit count cannot explain a stall on its own.

## How to repeat the investigation in another engine

### Capture the smallest useful trace

Use a common monotonic clock or record how to convert clocks. Buffer events
in memory and write them after the run. The list below is a suggested
schema. A project with a single display can omit the output selector.

```text
step      time, step_id, simulation_time, cpu_delta, unread_audio, backlog
pose      time, step_id, pose_id, generated, omission_reason
record    time, pose_id, record_id, direct_or_copy, bytes, published, consumed
pipeline  begin, end, stage_id, variant_id, hit_kind, preparation_or_live
gpu       begin, end, record_id, submission_id, bank, destination, wait_reason
display   time, output, destination, pose_id, target_refresh, completed_refresh
audio     time, written, consumed, unread, inserted_silent_frames, underruns
system    time, available_memory, clock_limits, temperature, cooling_state
```

For each display, sort by event sequence and reject missing or non-increasing
timestamps. With N consecutive flip timestamps in seconds, calculate

```text
FPS                 = (N − 1) / (last timestamp − first timestamp)
interval[i]         = timestamp[i] − timestamp[i − 1]
publication delay   = flip time − publication time for that picture
step to flip        = flip time − start time of its simulation step
inserted silence ms = 1000 × inserted output sample frames / output rate
```

For a bounded window, assign each interval to its incoming picture and
include the previous timestamp. Pool repeats by dividing total completed
intervals by their total duration. Keep the per-run range. For a fixed
60 Hz panel count new pictures in every sliding 60-refresh window and
report the minimum. Use actual refresh sequence numbers where available.
A variable-refresh display needs its own deadline model.

Check expected pose IDs independently. One short series measured 60.00
FPS while delivering only 436 of 440 expected records. The display clock
could catch up by omitting a picture. A flip can also show repeated pixels.
KMS timestamps do not measure light reaching the eye, and clean audio
counters do not measure speaker delay.

### Run three kinds of tests

1. **Correctness.** Force the same pose decisions in both paths. Compare
   command bytes, audio before resampling, selected images including held
   frames, and both final outputs. Exercise cuts, transparent edges, depth,
   changing destinations and read-after-write. In one 180-record comparison
   against GLES, 298 of 69,120,000 main pixel positions differed by more
   than two RGB levels, with a maximum difference of 246. Inspect such
   outliers. Matching two Vulkan variants alone cannot establish reference
   accuracy. The full eight inputs did not receive an equivalent pixel check.
2. **Mechanism.** Replay a short identical window with warm-up, pressure
   and recovery. Restore all render targets, outstanding state and timing
   history, or start from boot if that is impossible. Alternate A/B/B/A
   and B/A/A/B. Change one factor per pair. Time identical mandatory work
   separately so skipping an optional pose cannot masquerade as cheaper
   rendering. Disable screenshots and diagnostic waits for timing.
3. **Acceptance.** Use production launch conditions, live pose decisions,
   audio and real display events. Repeat long inputs, including unseen
   materials, empty caches and sustained heat. Check completed record
   counts, startup, shutdown drain, peak memory pressure, interval tails
   and input latency. Report failures and the slowest second alongside
   the average. Keep the previous path if the proposed change damages
   correctness or spends more latency than the project can afford.

If the producer omits poses, instrument its decision
before rewriting shaders. If the GPU finishes early but pictures are late,
trace ownership and presentation. If only new content stalls, separate
shader translation from pipeline creation. If every warmed frame is slow,
replay a representative draw stream and vary one representation at a time.
The useful result is a measured reason for each missed deadline.

## Measurement references

The article stands alone. The following local references contain the
original experiment descriptions and reporting methods.

- [Indexed draw controls](../tools/linux/vulkan/README.md#indexed-draw-diagnosis-on-the-plus-2026-12-21),
  [GPU counters](../tools/linux/vulkan/README.md#gpu-time-by-pass-on-the-plus-2026-12-21)
  and [vertex specialization](../tools/linux/vulkan/README.md#vertex-specialization-and-command-reuse-on-the-plus-2026-12-21)
- [Live baseline](../tools/linux/vulkan/README.md#player-results),
  [direct rendering](../tools/linux/vulkan/README.md#rendering-directly-to-the-shared-images-on-the-plus-2026-12-21)
  and [recording ahead](../tools/linux/vulkan/README.md#recording-while-the-gpu-runs-on-the-plus)
- [Queue isolation](../tools/linux/vulkan/README.md#isolating-the-queue-effect),
  [matched playback](../tools/linux/vulkan/README.md#matched-playback-comparison)
  and [short-window reporter](../tools/linux/vulkan/game-report.py)
- [Long-run comparison](../tools/linux/vulkan/README.md#full-encounter-with-the-same-build)
  and [interval calculations](../tools/linux/vulkan/fight-report.py)
- [Cold preparation and eight inputs](../tools/linux/vulkan/README.md#shorter-cold-preparation-on-the-plus).
  The later colour readback measurements come from a separate local
  experiment on 22–23 December 2026 using the same inputs.
