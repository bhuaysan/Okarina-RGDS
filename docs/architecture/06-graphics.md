# Graphics

This chapter explains how the game gives its pictures to the PICA200 and how the port draws them
on the Mali-G52 of the RG DS. The guest process draws nothing. It records what the game gives to
the GPU and sends that record over the boundary. The renderer in the app process converts it into
GLES calls. The app's render thread is the largest cost of the port, so most of the performance
work is here too (see [Performance](09-performance.md)).

## How the game talks to the PICA200

The game never writes GPU registers itself. It sends requests to the service `gsp::Gpu` and puts
GPU work into a queue in memory that it shares with that service.

### The GSP shared memory

The game maps a 0x1000-byte block that `gsp::Gpu` shares with it. Three parts of it matter here:

| Offset | Content | Who writes it |
| --- | --- | --- |
| `+0x000` | the interrupt queue: a list of interrupt ids that the service raised | service |
| `+0x200`, `+0x240` | the framebuffer info of the top screen and of the bottom screen, 0x40 bytes each | game |
| `+0x800` | the GX command queue: a 0x20-byte header, then 15 entries of 8 words | game |

The game writes a command into the next free entry of the GX command queue. Then it sends the
service request `TriggerCmdReqQueue`. The service runs the queued commands in order. When a
command is done, the service puts an interrupt id into the interrupt queue and signals the
game's event.

### GX commands

The first byte of entry word 0 selects the command:

| Id | GX command | What it does | Interrupt when done |
| --- | --- | --- | --- |
| 0 | RequestDMA | copies memory, for example from the linear heap into VRAM | DMA |
| 1 | ProcessCommandList | starts a command list (address and size) on the PICA200 | P3D |
| 2 | MemoryFill | fills up to two memory ranges with a value | PSC0, PSC1 |
| 3 | DisplayTransfer | copies a tiled colour buffer into a linear framebuffer, with format change and optional 2x1 downscale | PPF |
| 4 | TextureCopy | copies bytes line by line, with a gap after each line, no format change | PPF |
| 5 | FlushCacheRegions | flushes up to three ranges from the CPU's data cache | none |

The game uses all of these except MemoryFill. The port's `gsp::Gpu` handler stops with a guest
STOP line if MemoryFill ever comes. VBlank reaches the game as the interrupts PDC0 (top screen)
and PDC1 (bottom screen).

### Command lists

A command list is a sequence of PICA200 register writes. Each command is a parameter word, then a
header word, then extra parameters, padded to a multiple of 8 bytes. The header gives:

| Header bits | Meaning |
| --- | --- |
| 0-15 | register id (the PICA200 has 0x300 register ids) |
| 16-19 | byte mask: bit `16 + i` set means byte `i` of the parameter is written |
| 20-27 | number of extra parameters |
| 31 | consecutive mode: the register id goes up by one after each parameter |

Some register writes are triggers. A write to `DRAWELEMENTS` (0x22F) draws, a write to
`FRAMEBUFFER_FLUSH` writes the colour buffer back to memory, and a write to `FINALIZE` ends the
list. Other registers hold state: textures, the vertex shader, the combiner, fog, lighting and
the framebuffer layout. Some registers are transfer ports. The game
uploads the vertex shader's code, its float uniforms, the fog table and the lighting tables
through them, one word after the other.

### Memory the GPU reads

The PICA200 reads two memory regions:

| Region | Guest address | Physical address | Size |
| --- | --- | --- | --- |
| VRAM | `0x1F000000` | `0x18000000` | `0x600000` bytes |
| linear heap | from `0x14000000` | FCRAM from `0x20000000` | as the game allocates |

GPU registers hold physical addresses. The game maps VRAM read-only and never writes it. Only
RequestDMA writes VRAM. The colour and depth buffers live in VRAM. Textures, vertex arrays and
index lists live in both regions.

Each screen shows a linear RGB8 framebuffer in the linear heap. The game draws into a tiled RGBA8
colour buffer in VRAM. A DisplayTransfer then converts it into the screen's framebuffer. The 3DS
screens are mounted turned by 90 degrees, so every colour buffer is 240 pixels wide along its
first axis. The top screen's buffer is 240x400 in its own axes, the bottom screen's 240x320.

The game draws the top screen at twice its size along the 240 axis: a 480x400 colour buffer.
A DisplayTransfer with the 2x1 downscale then halves it. This is the game's own supersampling.

## Two processes: the guest process records, the app process draws

The Mali GPU driver of the RG DS exists only as a 64-bit library. The game code runs in a 32-bit
process (see [Native execution](04-native-execution.md)). So the guest process cannot call GL.
We split the work:

```
guest process (32-bit)                           app process (64-bit)
  game code  --GX queue-->  gsp::Gpu handler       render thread
                             |                       |
                             v                       v
                          frame record  --boundary-->  renderer (runtime/pica)
                          (deltas)       3 slots        GLES 3.2 on Mali-G52
```

### The frame record

At the end of each frame the guest process builds one frame record. It holds the records below,
in the order the events happened (`docs/pica-capture.md`):

| Record | Content | Written when |
| --- | --- | --- |
| `GX` | the 8 words of a GX command, as the game wrote them | before the command runs |
| `LIST` | the words of a command list | after the `GX` record of ProcessCommandList |
| `MEMORY` | an address, a size and the bytes the GPU sees there from now on | at a DMA, a flush, or a change found by write tracking |
| `FBINFO` | the 0x80 bytes of both screens' framebuffer info | after DisplayTransfer and TextureCopy, and at the end of every frame |

The guest process does not decode one PICA200 register for this. It only knows which memory the
GPU can read. The renderer starts from VRAM and the linear heap filled with zeros. It applies
every `MEMORY` record in order. When it reaches a `LIST` record, its memory equals the guest process's memory at the moment the game submitted that list.

### Why flushes are not enough

The first form of the recorder wrote only the ranges that the game flushed. A review found vertex
buffers that the game rewrites for every use without a flush. So the recorder now keeps its own
copy of the linear heap, as a replay sees it. Before every GX command that reads memory, it
compares the heap with that copy and writes one `MEMORY` record per run of changed 32-byte
blocks.

The 32-byte block keeps the records small. The game has many vertex buffers of about 60 bytes. A
whole-page record would carry 4 KiB for each of them. A 32-byte block keeps a 16-byte record
header at a third of the record.

### Write tracking

Comparing the whole heap before each command costs too much. So the recorder compares only pages
that the game wrote since their last compare:

1. After a page is compared, the recorder makes it read-only with `mprotect`.
2. The game's first write to it causes a fault.
3. The fault handler marks the page as written and makes it writable again.
4. Before the next GX command that reads memory, the recorder compares only the marked pages.

The records are the same bytes as a full compare would give. On the device this tracking is a
large part of the guest process's own cost. A profile from 2026-12-01 put the write faults and
their handler at 23-25 % of the guest process's CPU time in one scene (measurement log).

We checked the result once over frames 0-1000 of the game. A separate decoder listed every
texture, index list and vertex array that each draw reads: 187,234 ranges over 2505 command
lists. Each range, rebuilt from the records, was equal to the guest process's memory at its list. Without
the change records, 1,179 vertex-array ranges were different.

### Sizes

A frame record is 42 KB at the median and 7.2 MB at the most, in frames 0-1000 of the game. The
largest one is frame 2, where the first compare records everything the game put into the heap.
A slot of the boundary holds 8 MiB. A larger record stops the guest process by name. It is never
split. The game submits GPU work on every second frame, so every other frame record holds only
its `FBINFO`.

The boundary has three slots. The guest process waits while all three are full. The app replays
every frame record, because each one is a delta on the ones before it. It shows only the newest
picture that is ready. [Boundary and app](08-boundary-and-app.md) explains the slots and their
wake-up.

## The renderer

The renderer is `runtime/pica`. The same library runs in the app process on the device and in the
host tool `pica-replay`. It uses GLES 3.2 and GLSL ES 3.10. We chose GLES over Vulkan because the
RG DS's Mali Vulkan driver is version 1.1 and less tested, and Android's own UI already uses GLES.

The [experimental Vulkan backend on the Linux Plus](12-vulkan.md#follow-one-submission)
consumes the same ordered records. It shares the PICA decoder and shader translation with
this path and hands the rendered images to GLES for the final panel blit.

### The parts

| Part | File | What it does |
| --- | --- | --- |
| register state machine and command parser | `pica.cpp`, `pica.h` | stores every register write under its byte mask; runs trigger handlers |
| draw decoding and vertex fetch | `draw.cpp`, `replay/pipeline.cpp` | decodes indices, attribute arrays and fixed attributes; fills the stream buffers |
| vertex shader | `vsh.cpp`, `replay/vshader.cpp` | translates the uploaded shader program into GLSL |
| combiner and texture units | `combiner.cpp`, `texunit.cpp`, `replay/fshader.cpp` | generate the fragment shader in GLSL |
| fragment lighting | `lighting.cpp` | the lighting part of the fragment shader |
| fog | `fog.cpp` | the fog part of the fragment shader |
| textures | `texture.cpp`, `replay/textures.cpp` | decode to RGBA8 and keep a cache of GL textures |
| framebuffers | `replay/targets.cpp` | hold the colour and depth buffers in GL as a cache of VRAM |
| transfers | `transfer.cpp` | DisplayTransfer and TextureCopy |
| GL call list | `replay/calls.cpp` | lists a pass's GL calls and makes them back to back |

The files in `runtime/pica/` contain no GL. They decode registers and make GLSL text. Each part also has a CPU reference: a vertex shader
interpreter, a combiner evaluator, a fog evaluator and a lighting evaluator. Tests compare the GLSL output with these references. The GL code is in
`runtime/pica/replay/`.

### Register state and STOP lines

The renderer stores every register write, with its byte mask, in a register file. A write by
itself never stops the renderer. The game writes about 300 registers per frame, many for features
that no draw turns on. Writes with a mask of 0 change nothing.

The renderer stops at a trigger. A draw, a flush or a transfer checks the state it uses. If that state turns on a feature that we did not make, the renderer writes a STOP
line. The line names the register that turns the feature on:

```
pica: STOP DRAWELEMENTS (0x22F) frame 3
pica: STOP vertex shader IFC (0x28) at word 2 frame 3
pica: STOP list without FINALIZE frame 3
```

The renderer never draws with a default value in place of a missing feature. A wrong colour has
no trail. A named stop tells us the next work. The section
[Effects the renderer does not have](#effects-the-renderer-does-not-have) tells what the player's
app does with a STOP.

### Cache allocation failures

A draw already has the vertex data it needs when it tries to keep the stream offsets.
If either table allocation fails, the next draw copies its arrays again. Without texture
page counts every write scans the entries. Counting can start again only with an empty
cache, so an older texture can never escape invalidation.

A deferred draw can still name an earlier GL object. The renderer reserves space for
its owner before creating or loading it. If tracking a linked pair or retaining its old
pipeline fails, the separable pipeline still draws. If a necessary texture, vertex shader
or program entry cannot be stored, the draw reports the cache by name through the normal
STOP path. The host tests `g_cache_alloc` and `g_textures` force these failures.

On the Plus (issue #18, 2026-12-20), the first 1800 frames of Kokiri with measurement
off reached 86512 KiB app VmHWM before and 87244 KiB after (sampled every 200 ms).
With the same 5 s warm-up and 20 s measurement as #17, the frame time p50/p95 was
33.331/33.715 ms before and 33.335/33.740 ms after. Both runs averaged 29.87 fps.
Neither build logged a renderer STOP. Both panels matched byte for byte at frame 540
of the warm-up replay. One run per build and mode, without forcing memory pressure.

### Vertex fetch and draws

The game uses `DRAWELEMENTS` with 16-bit indices, triangle lists and triangle strips. Up to 12
vertex attributes come from vertex arrays (byte, unsigned byte, short or float, 1-4 components)
or as a fixed value. Other primitive modes, 8-bit indices, immediate mode and the geometry stage
stop by name.

The indices of a draw and the vertices they name go into two stream buffers of 16 MiB each. The
renderer writes them with `glMapBufferRange` and the unsynchronised flag. No range is written twice
before the stream gets new storage. Earlier, each draw made new GL buffers with `glBufferData`. On
the device those uploads and the draw call were most of a draw's CPU time.

Since 2026-12-19 a draw copies only what the streams do not hold yet. Most meshes stay as they are
from picture to picture, so the renderer remembers where it put a draw's indices and arrays
(`runtime/pica/replay/kept.h`) and draws the next one that names them from there. In three replays on
the Plus 95 to 96 % of the draws copied nothing ([Performance](09-performance.md),
"Vertex data kept"). A draw copies again when:

- one of the streams got new storage since,
- a page of 4 KiB that the indices or the vertices lie on was written since,
- a colour buffer, a depth buffer or a TextureCopy held in GL still owes its bytes there.

So whoever writes VRAM or the linear heap must tell `Pipeline::written()`, or the targets' watcher
(`targets.h`), after the write. The texture cache needs the same. A write nobody tells leaves an old
mesh on the screen. Lever bit 12 (`--lever 4152` on the Plus, `PICA_REPLAY_NO_KEEP=1` for
`pica-replay`) copies for every draw as before, for A/B.

The Adreno driver of the RG DDS does not keep such a write cheap. There each stream is a ring of
three buffers, mapped once for good (`GL_EXT_buffer_storage`, `runtime/pica/replay/persist.h`),
with a fence for each buffer left behind. Only that driver gets it; the RG DS and the Plus write as
before. Measured
on the RG DDS on 2026-12-17 with one build, a played recording of 325 s whose guest frames
17020-17680 draw many instanced effects:

| Streams | A draw call in that scene | Silence | Top pictures on time |
| --- | --- | --- | --- |
| mapped per write | 140 µs | 0.72 % | 97.69 % |
| ring | 28 µs | none | 99.46 % |

The boss replay (200 s) had 99.43 % on time and no silence with the ring, 98.97 % and 0.06 % in the
build before it. The ring costs memory: the app's RSS was 364 MB against 291 MB.
Lever bit 9 (`--ei lever 512`) turns the ring off, for A/B.

The renderer makes one GL draw call per PICA200 draw, with one exception. The game sometimes
draws the same thing many times in a row, and only the vertex shader's float uniforms change. The
light ball and light arrow hits in the Ganondorf fight draw about 250 such quads per picture. The
renderer joins these repeats into one instanced draw, up to 32 instances. Each instance reads its
own float uniforms from a uniform buffer. Up to four such draws are held at once, so repeats that
come in turn (A B C A B C) join too; since 2026-12-18 also with the Plus's separable programs
([Performance](09-performance.md), "The lightning on the RG DS Plus").

### Vertex shaders, translated at run time

The game uploads its vertex shader program through the shader registers: up to 512 instruction
words, 128 operand descriptors and 96 float uniforms. The renderer translates the program from
this uploaded memory into GLSL ES 3.10. It keys the result by a hash of the code and the
descriptors, plus the configuration the source depends on.

The first plan translated every `.shbin` file of the RomFS at import time. We dropped that. The
uploaded program is the one that the game runs, and nothing needs translating at import. The game
uses one vertex program for nearly everything.

The translator supports the 16 opcodes that the game's program uses: `ADD`, `DP3`, `DP4`, `MUL`,
`MAX`, `RCP`, `RSQ`, `MOVA`, `MOV`, `NOP`, `END`, `MAD`, `CALL`, `IFU`, `IFC` and `CMP`. Every
other opcode stops by name. Some float uniforms come in a 24-bit float format: 1 sign bit, 7 exponent bits
with bias 63, 16 mantissa bits. The renderer converts them to 32-bit floats at upload.

The shape of the GLSL decides how long the driver takes to link a program, and the Mali takes
long. Three things in the translation are there for that (`runtime/pica/vsh.cpp`):

- The PICA's product of 0 and an infinity is 0, not NaN. The test for it wraps a product only
  where a factor can be infinite at that point of the program. The translator follows the
  program's paths for that: only `RCP` and `RSQ` make an infinity, and a register written from
  finite values is finite again.
- Where only one factor can be infinite, the test looks at that factor alone.
- `if (a) X else { if (b) X else Y }` is written as `if (a || b) X else Y`. The game's program
  calls its main function from both places, and the driver compiled it twice.

| Vertex program text, one linked pair on the RG DS (2026-12-15, six pairs, one idle thread) | Time |
| --- | --- |
| one set of maybe-infinite components for the whole program (before) | 5.5 s |
| the set follows the paths | 2.9 s |
| and one `IF` for two | 1.66 s |
| and the one-sided test (measured on a hand-edited text) | 1.35 s |
| no test at all (wrong picture, the floor) | 0.9 s |

The RG DS Plus gains too. Its two vertex programs, loaded and drawn before play, took 845 ms and
607 ms after this change (2026-12-15, the Mesa cache did not hold them), against the 21.0 s and
22.6 s in the table under "Mesa's own cache on the RG DS Plus".

### Combiner and texture units

The combiner has six stages. Each stage has an RGB half and an alpha half. Each half takes three
sources with an operand each, a combine mode and a scale of 1, 2 or 4. The sources are the primary colour, textures 0-2, the stage's constant colour, the previous stage
and the previous buffer. Two more sources are the fragment primary and secondary colours from
fragment lighting.

The renderer generates one fragment shader per combiner configuration. The texture units add
their sampling functions to it, and fog and the alpha test follow the combiner. The generated
text is the key of a program cache. A draw with the same configuration takes the cached program.

The texture units 0-2 support the wrap modes clamp to edge, repeat and mirrored repeat, linear or
nearest filtering, and mipmaps with a level bias. Clamp to border, texture unit 3, procedural
textures, cube maps, shadow textures and projected textures stop by name.

When lighting is off, sources 1 and 2 read (0, 0, 0, 0), alpha included. A texture source of a
unit that is off reads the same (oracle note).

### Fragment lighting

The title screen uses no fragment lighting, but the game itself does. The renderer has the
subset that the game's scenes use:

- The normal comes from a quaternion that the vertex shader outputs per vertex. The fragment
  shader normalizes the interpolated quaternion as a 4-vector first, then rotates the local
  normal (0, 0, 1) with it. Normalizing the rotated normal afterwards gives a different result
  (oracle note).
- A normal map can replace the local normal. Its z can be computed again from x and y.
- Primary colour: the global ambient colour, plus each light's ambient colour, plus each
  directional light's diffuse colour times `max(L·N, 0)`. The sum is clamped once, not per light
  (oracle note).
- Secondary colour: per directional light, specular 0 times the D0 table, plus specular 1. Each
  term can have its geometric factor `min(L·N / |H|², 1)`. Here `H` is the unnormalized sum of
  the unit view and light vectors (oracle note). "Clamp highlights" sets a light's specular to 0
  where `L·N` is 0.
- The D0 table has 256 entries. Its input is one of `N·H`, `V·H`, `N·V` or `L·N`, signed or
  absolute. Each entry holds a value and a delta to the next entry, and the output has a scale
  of 0.25x to 8x.

These parts stop by name: positional lights with a diffuse colour, spot lights and distance
attenuation. The other lookup tables, Fresnel, shadows, tangent maps and two-sided diffuse stop
too.

Fragment lighting has no saved public description of its arithmetic. Here the oracle team wrote
a behaviour note in its own words. The renderer's code cites that note. The notes stay in the
private working repository. [Method](10-method.md) explains the two teams.

### Fog, alpha test, depth, blend

| Feature | What the renderer has | What stops |
| --- | --- | --- |
| fog | fog mode 5: a 128-entry table read at the fragment's depth, the fog colour, Z flip | linear fog, gas (mode 7) |
| alpha test | all eight functions, the 8-bit reference | |
| depth | test with all functions, depth write, the depth map `depth = scale × z / w + offset` | W-buffer mode, a depth test without depth read enabled |
| blend | equations add, subtract, reverse subtract; min and max with factors One and One; the 14 documented factors; the blend colour | other equations and factors, logic operations |
| colour write mask | per channel | |
| stencil, scissor, clip plane, early depth | none: the game does not turn them on | any draw that turns one on |

The fog table read is on neither saved page. The renderer reads it at `gl_FragCoord.z`, which
holds the PICA200's depth.

### Textures: decoded on the CPU

The renderer decodes every texture format on the CPU into linear RGBA8, then uploads it with all
its mipmap levels. The decoders take the 8x8 tiled layout of the PICA200 and the 14 formats from
RGBA8 to ETC1A4. A cache keys each GL texture by address, format, size and mipmap levels.

The cache must know when memory changes. Every writer of the renderer's memory tells it: the
`MEMORY` records, the destinations of DisplayTransfer, and the framebuffer write-back. The cache
then drops each texture made from those bytes. The texture is decoded again at its next use.

ETC1 and ETC1A4 are compressed formats. On the title screen 58 % of the bound textures use them.
GLES can sample ETC1 directly, so we tried to keep it compressed:

1. The PICA200 stores texture rows in the opposite order to GL. A compressed upload needs each
   4x4 block turned upside down. Of 179 ETC1 textures in one scene, 157 held a block whose rows
   cannot be turned in the compressed format.
2. An upload as compressed ETC2 plus a compute pass that wrote the turned RGBA8 gave identical
   pictures. It was slower on the Mali: each dispatch cost about 0.5 ms.
3. Sampling the compressed texture with the t coordinate mirrored needed no pass. Its pictures
   were not proven equal to the CPU path, and at that time a speed change had to give identical
   pictures. We dropped it.
4. A worker thread that decoded ETC1 ahead of the draw saved 5-10 ms per burst of new textures.
   It also showed that the GL upload, not the decode, was the burst's main cost. It was not
   merged.
   Threads that also upload were tried on the RG DS Plus on 2026-12-18 and taken out too
   ([Performance](09-performance.md), "Textures made ahead on two threads").

What remains is a faster CPU decoder: it decodes each ETC1 block's eight colours once, straight
into the image. That made the ETC1 decode 4.3 times faster (measurement log, 2026-12-01). On arm64
it uses NEON since 2026-12-16, and every format is decoded with its rows already in GL's order.

**On Panfrost the upload was the main cost.** The driver keeps a `GL_RGBA8` texture in AFBC, Arm's
framebuffer compression. On the RG DS Plus a bench of 41 textures with 172 levels took 39.7 ms to
upload, and 10.0 ms with `PAN_MESA_DEBUG=noafbc`. That switch also takes the render targets out of
AFBC, which had cost pictures in the boss replay. So the renderer makes only the game's textures
without it (`runtime/pica/replay/textures.h`, `Storage`): the storage is `GL_RGBA8UI`, which the
driver does not compress, and the draws sample a `GL_RGBA8` view of it (`GL_EXT_texture_view`).
The bits are the same. The bench took 11.0 ms this way, with every level read back equal. Other
ways tried in the same bench on 2026-12-16: a pixel buffer 61-63 ms, `GL_BGRA8_EXT` 45.6 ms, an
array texture with a view 43.4 ms, binding the texture as an image first 19.9 ms.

**Spare textures.** Of those 11-12 ms about 8 are the kernel's fresh pages and the storage's
creation. The renderer therefore keeps spare textures, made and written once while it waits for the
next frame (`Cache::idle`, one millisecond a frame, 8 MB at most). For each size it holds as many
as one frame has needed so far. The bench's burst took 3.5 ms into spares.

Both apply on Panfrost only. The RG DS keeps the plain `GL_RGBA8` path; whether its driver gains
from a view is not measured. Lever bit 7 (`--lever 184` on the Plus) is the plain path, for A/B.

### Framebuffers as a cache of VRAM

The colour and depth buffers live in GL: an RGBA8 texture and a DEPTH24_STENCIL8 texture on one
framebuffer object, the size that `FRAMEBUFFER_DIM` gives. They are a cache of VRAM:

- A draw that binds buffers the cache does not hold loads them from the renderer's image of VRAM.
- `FRAMEBUFFER_FLUSH` copies nothing. It marks the buffers that draws changed as owed to VRAM.
- The bytes go back to VRAM, in the PICA200's tiled layout, only when something reads or writes
  that memory: a texture, a transfer on the CPU, a buffer pair that shares bytes, the end of a
  replay.
- A reader gets only the buffer it reads. A texture over the colour buffer leaves the depth buffer's
  bytes owed (2026-12-19; before, both went back).

So VRAM stays the one truth for every reader, but the common path never reads pixels back from
the GPU. The first plan never read a framebuffer back at all. That is not enough: some readers
need VRAM to hold what was drawn.

Up to four pairs of buffers are held at once. The game draws the two screens into separate
buffers, and switching between them then neither writes back nor loads. A DisplayTransfer from a
held colour buffer runs in GL. Its output is a GL texture that the app shows on the panel
directly.

### Transfers

DisplayTransfer supports what the game uses: tiled RGBA8 in, linear RGB8 out, with optional crop
and the 2x1 box-filter downscale. TextureCopy is a raw copy line by line, with a gap after each
input line and each output line. Both have CPU code in `transfer.cpp` for the cases where the
source is not held in GL.

A TextureCopy of a whole held colour buffer runs in GL as well (2026-12-19, `targets.h`,
`texture_copy`). The game's ending needs it: the last picture, in the castle courtyard, turns sepia.
For each step the game draws the scene, copies the top screen's colour buffer (480x400, RGBA8)
into a 512x512 RGBA8 texture and draws that texture over the same buffer. On the CPU every step
waited for the GPU, read the buffer back and decoded a megabyte of texture
([Performance](09-performance.md), "The ending in sepia").

- The copy is a GL texture of the buffer's 1x pixels, the ones a write-back gives, also where the
  buffer is held at 2x. So the picture is the same as on the CPU path.
- A draw whose texture holds the copy as a rectangle of its tiles gets those pixels from GL, laid
  over the texture made from memory (`sync_texture`, `textures::Cache::bind`). Such a texture has
  plain `GL_RGBA8` storage on Panfrost too: Mesa's `glCopyTexSubImage2D` into a view of
  `GL_RGBA8UI` storage ("Textures: decoded on the CPU") writes wrong values. The first version did
  that and drew a flat orange picture on the Plus, with perfect timing (2026-12-19).
- Any other reader of that memory gets the bytes first, like an owed framebuffer. The gaps between
  the copy's lines keep what they held.
- Any other form (a part of the buffer, a gap that is not whole tiles, a buffer drawn into since its
  flush) takes the CPU path or its STOP, as before.

## Shader programs on the Mali

A GL program has to be compiled and linked before its first draw. On the device that takes
seconds. A cold link of one of the game's programs took 1.2-3.6 s, and the game's vertex shader
alone about 0.6 s to compile. A picture that waits for a link stops for that time.

### Separate stage programs, then linked pairs

First the renderer linked each vertex and fragment shader pair into one program. The game uses
one vertex shader with about 60 fragment shaders in the village alone. Each link compiled the
large vertex shader again. So we split them: each stage became a separable program, joined by a
program pipeline object. A new fragment shader then linked alone.

A later spike measured the draw call itself on the Mali. A draw with a program pipeline object
cost the driver 40-41 µs of CPU. A draw with one linked program cost 21-23 µs. So the default is
now linked pairs again on Android. A pair that has no saved binary is linked on a separate thread
the first time a draw asks for it, and the draw uses the separable programs meanwhile. That thread
has its own EGL context and runs at nice 19. The binary is saved, so a pair is linked once.

This was too slow once: the maintainer's first fight against Ganondorf linked 64 pairs in play,
3.4-10 s each, and counted 16.1 s of silence (2026-12-15). For a day the first start linked the
pairs before play instead, which took 9.4 minutes. Since the vertex program's text is quicker to
link and the list holds every fragment program that the runs drew, a pair takes 1.8 s beside the
game and the fight runs without a stutter. "The pairs, linked in play" has the measurement.

The RG DS Plus draws with the separable programs again (`app/linux/cli.h`, `kShipLever`). Under
Panfrost each linked pair held about 3.5 MB of the app's memory, and nothing ever freed a pair.
The Plus has 981 MB and no swap. A played boss fight grew the app to 544 MB, and the driver's
next buffer allocation failed. The same recording, played again with separable programs and no
preloaded pairs, ended at 76 MB. The draw cost did not rise on Panfrost: a replayed ride across
Hyrule Field took 2.9-3.1 ms of GL calls for 57 draws a frame, against 3.3 ms with linked pairs
(2026-12-13). A fragment program's binary loads in 1-2 ms in play; a pair's took 110-135 ms on
the render thread. `--lever 24` brings the linked pairs back for a comparison.

The Plus also loads fragment programs ahead (`fshader.h`, `hold_open`). At a run's end the app
writes the programs its draws took to `drawn.keys` in the shader cache. The next run loads them
while it waits for the guest's frames, most of them before the first one, and a draw takes the
loaded program. So this helps from the second visit to a place on; a first visit loads in the draw
as before. Frame 5108 of the boss replay is published about 31 ms after the app received it,
against 37 ms without (2026-12-16). The loading stops when `MemAvailable` falls under 400 MB
(`cli.h`, `kPreloadReserveMb`). Holding all 1078 programs of the cache took 114 MB, so only drawn ones
are listed. `--lever 312` turns it off for a comparison.

### The program binary cache

The renderer saves each linked program's binary in the app's private directory `shader-cache`.
The key is a 64-bit FNV-1a hash of the program's GLSL plus the driver's `GL_RENDERER` and
`GL_VERSION` strings. A later start loads the binary with `glProgramBinary` in about 1 ms. The
binaries are driver-specific, so the app makes them on
the device, not at build time.

### The program list, linked before play

The first start links the stage programs that the game can need before play starts:

1. The app walks the RomFS and decodes every material of every model.
2. It sends each material's register words through the renderer's own decoders, so each list
   entry is exactly what a draw of that material asks for.
3. It links the 1078 fragment programs into the cache on four threads, each thread with its own
   EGL context in one share group.
4. It deletes the binaries that this build cannot look up (see "After an update").
5. It writes a stamp with the build's identity and the driver strings.

No handheld links pairs here. `shader_link::Args::pairs` still turns that on, for a comparison.

An APK can carry the cache of an earlier start. Step 3 then copies each program from it, and the
pairs in it after the list, which took 5.4 s in all on the RG DS for a cache of 3188 programs
(2026-12-15). [The
builder's page](../builder.md) has the details ("The shader cache in the APK").

A spike measured the list against nine recorded plays. It held 125 of the 132 fragment programs
that the plays met (94.7 %). The link took 33.7 s on one thread and 12.0 s on four. A later start
with a matching stamp links nothing. A program that the list missed links in play, and the app
logs it.

On the RG DS, nine first starts with both shader caches empty (2026-12-16) took 18.1-18.6 s: the
list 2.5 s, the 1080 links 15.5-15.9 s. With the pairs before play the same took 9.4 minutes, and
16.9 minutes with every instanced pair. After such a start and one of the
replays below the shader cache has 7-9 MB; with the pairs before play it had 51 MB.

### The pairs, linked in play

The RG DS's developer app replayed three recordings, each three times, and each time as a first
start with both shader caches empty (2026-12-16, `--ei shaders 1 --ei profile 1`). "After 10 s"
leaves out the first ten seconds of the run. 32728 silent samples count as one second.

| Recording | Pairs linked in play | Seconds under 58 guest frames after 10 s | The worst second | Silence after 10 s |
| --- | --- | --- | --- | --- |
| the fight against Ganondorf, 498 s | 115, median 1.8-1.9 s, at most 3.1 s | 3, 1, 2 | 57 | 0.29, 0.27, 0.25 s |
| Hyrule Field, 235 s | 84, median 1.7-1.8 s, at most 2.8 s | 1, 2, 1 | 54 | 0.16, 0.19, 0.18 s |
| Kokiri Forest, 335 s | 71, median 1.7-1.8 s, at most 2.7 s | 0, 0, 0 | 58 | 0.09, 0.15, 0.08 s |

The same recordings with the cache that a run before had left, one run each: 1-8 pairs linked, no
second under 58 frames, and 0.05, 0.07 and 0.02 s of silence. So the first visit to a place costs a little that the
next does not. The longest silence in one second was 0.09 s. These are replays; nobody has played a
first start of this build yet.

Android has a blob cache of its own for each app, at most 2 MB (`com.android.opengl.shaders_cache`
in the app's device-protected cache folder). It survives the removal of `shader-cache`, and a pair
found in it "links" in 4 ms instead of 1.8 s. A measurement of a first start must remove both.

Before the vertex program's text was made quicker to link (see "Vertex shaders, translated at run
time"), a sample of 32 pairs took 64.5 s on four threads. The same sample took 15.5 s afterwards.

### After an update

A binary's key holds the GLSL and the driver's strings, so a changed translation or a new driver
never loads a wrong binary. Two things did go wrong until 2026-12-16:

- The stamp named the APK's `versionCode`, which is 1 unless `app/build.sh` is told otherwise. After
  an update the old stamp counted as current, and the new programs linked in play. The stamp now
  names the build by a hash of the app's own library (`shader_prep::build_id`), as `okarina-linux`
  did already with its own file.
- Nothing deleted the old files. Now the first start of a new build does, after the whole list is
  linked: it keeps each binary whose key belongs to a program of the list or to one of that
  program's two pairs, and deletes the other `<16 hex digits>.bin` files. So an update that leaves
  the shaders alone keeps the pairs that play has made.

On the RG DS the start after an update with unchanged shaders took 2.9 s and kept all 2252 binaries
(2026-12-16). That a changed translation's files go is checked in `tests/app/t_shader_link.cpp`;
the device had none. A program that the list does not hold and a run linked in play is deleted too,
and links once more after each update.

What a lit material says of its own lighting is part of its program: a normal map, its unit, and the
D0 table. The list takes it from the material (`light_words()` in `runtime/pica/replay/shaderlist.cpp`).
The stages that code sets, not a material, come from templates in `code.elf` (`List::add_code`).

### How many of the pairs the game draws

This count chose the pairs while the first start linked them before play. It no longer decides what
a player waits for, but it says how many pairs play can ask for.

The first start made 2124 pairs while nobody knew which ones the game draws. `pica-replay`
counts them on the PC: with `PICA_REPLAY_PAIR_LOG=<file>` each replay appends the pairs it drew,
and `tools/shader-usage.py` adds up the files and holds them against the list. The app's own
settings are `GUEST_LEVER=8 PICA_REPLAY_HUD=1 PICA_REPLAY_NATIVE=2`. The host's GL has room for 32
instances as the RG DS has, so both vertex programs have the hashes they have there.

The count is the device's. Three recordings played on the Plus with linked pairs (2026-12-13) name
243 pairs in their logs, and the replays on the PC drew every one of them.

`tools/scene-sweep.py` made 30 passes on 2026-12-15, 18,098 replays with the
five input scripts of `docs/input`: every entrance as a child
and an adult, the cutscenes, played at random, every actor, from the 100 % save and from a new
game. Two passes measured nothing (the sweep set Link's age wrongly; corrected since).

| Of the 1062 each that the list had then | Plain pairs | Instanced pairs |
| --- | --- | --- |
| drawn in the sweep | 455 | 85 |
| drawn in ten played recordings and the device logs | 238 | 51 |
| of those, drawn in the sweep too | 203 | 42 |

The sweep is not enough to shorten the list by. Its last eight passes brought 8 new pairs in 3822
runs, and still 45 pairs that were drawn in play are missing from it. They come from what random
play does not reach: the fights against Ganondorf and Ganon, the models in the Items and Gear menus,
and dungeon rooms that no entrance leads into. New kinds of run found more than more runs of the
same kind did: eight seeds from the 100 % save brought 8 pairs, the first pass from a new game 29.

One recording, 69 minutes long, was held back until the rules below were fixed. It drew 210 listed
pairs. The times are computed, not measured: 0.47 s a pair, 16 s for the fragment programs and 2.4 s
for the list. They count 14 fragment programs that the runs met and the list then did not hold.

| Linked before play | Listed pairs | First start | Pairs the recording drew that are missing |
| --- | --- | --- | --- |
| every pair | 2124 | 16.9 min (measured, without the 14) | 0 |
| every plain pair, the instanced ones seen | 1153 | 9.4 min | 2 |
| seen, and every plain pair of bosses, item models and rooms | 855 | 7.1 min | 4 |
| seen, and every plain pair of bosses and item models | 724 | 6.1 min | 8 |
| seen in the sweep or in play | 562 | 4.8 min | 19 |

The row with the rooms was added after the recording had shown that they are missing, so its 4 is
no independent result.

The app linked the second row's choice until 2026-12-16, with the 3 instanced pairs that the recordings replayed last
added: 94. The list has since got the 14 programs, so that it holds each of the 504 fragment
programs that any of these runs drew. With 1078 plain pairs a first start was 1172 pairs, and
it took 9.4 minutes on the RG DS. The fight against Ganondorf, replayed there after it, linked
nothing in play (2026-12-15). The device logs of that same fight are among the sources of the 94, so
it does not test the choice.

The table names programs by the hash of their GLSL. When the translation changes, the table no longer
fits. A start with `Args::pairs` then links every instanced pair and says so in its log, and
`tests/rom/checks/shader-list.sh` fails until the table is measured again.

### Mesa's own cache on the RG DS Plus

Under Panfrost a program binary is not the whole of it. Mesa keeps a shader cache of its own, in
`<files>/mesa-cache`. While that cache is cold, two things take long for each of the game's two
vertex programs (the plain one and its instanced variant):

| What, with Mesa's cache cold (2026-12-13) | Time |
| --- | --- |
| the first texture upload after a draw with the program | 21.0 s and 22.6 s |
| the same after a start that linked nothing (stamp current, cache folder removed) | 42.6 s and 45.3 s |
| every later upload | 1-2 ms |
| an upload in a context that has not drawn with the program, any size or levels | 0.1-15 ms |

In play this was a freeze of about 20 s with no sound, twice. It is not an upload shader of
Mesa's: only a draw with the vertex program before the upload makes it slow. What Mesa compiles
there we have not read; the measurement is all we have. `PAN_MESA_DEBUG=noafbc` removes the
freeze too, so it belongs to uploads into AFBC textures.

So `okarina-linux` pays it before play (`app/linux/prelink.h`). After the links it loads each
vertex program named in `shader-cache/vertex.keys`, draws once with it and a fragment program
from `fragment.keys`, uploads one 128x128 texture and waits for the GPU. The links write both
key files, and so does each run at its end. A program handled this way is named in
`mesa-cache/okarina-vertex.done`, and later starts skip it.

| Replay from a folder with only `code.elf` (2026-12-13) | Links | Vertex programs | Freezes in play |
| --- | --- | --- | --- |
| first start | 26.8 s | 23.0 s | none |
| second start | none (17 ms) | skipped | none |
| first start, 2026-12-15, with the vertex program's quicker text, both caches removed | 10.2 s | 0.9 s | none |

Android does not use this: the RG DS has the Mali driver, and the two key files are written
there but not read.

## Development on the host first

We built the renderer on the host before it ran on the device:

1. The guest process runs the game under `qemu-arm` with `--capture <dir>`. It writes the frame
   records of the run into `capture.bin` and `index.bin`. This is a frame recording.
2. `pica-replay replay <dir>` draws the recording through the same `runtime/pica` library,
   headless on Mesa's software renderer (llvmpipe), through a surfaceless EGL context.
3. Its last line is `pica: END after <n> frames`, or the STOP line of the first feature without
   an implementation. With a frame number it writes both screens as PNG files.

A run of the game is deterministic on the host, so a recording replays the same way every time.
Every renderer change is tested without the device. `tools/replay-same.sh` replays a recording
with two builds and compares a CRC-32 of both screens at every frame.

We learned three limits of this method:

- "No STOP" is not a right picture. The title replayed without a STOP but was still mirrored
  until the axes were settled.
- A picture is right for one GPU. Host goldens taken on one Mesa driver did not match the
  llvmpipe that the tests run. A golden names its GPU.
- The host does not show the device's costs. The first pictures on the device came at about
  5.6 fps, with a read-back cost that no host run could show.

So a renderer feature counts only when it shows on the device.

### Picture equality

A speed change in the renderer must keep the pictures. There are two tiers. *Identical* means the
replay gives the same CRC-32 values as main at every frame. *Equivalent* means some frames differ,
each under a threshold. An equivalent change needs the maintainer's look at the differing frames side
by side.

One accepted example: several held draws (below) can reorder opaque draws. Where two meshes meet
at equal depth, one or two pixels a frame can change. In the Ganondorf recording, 37 of 15451
frames differ. The maintainer accepted this after looking at them. The Plus draws this way since
2026-12-18; a played fight of 18001 frames has 268 such frames there, one pixel in each of the
fourteen compared.

## Screens and panels

The 3DS has a 400x240 top screen and a 320x240 bottom screen. The RG DS has two 640x480 panels.
The top screen goes to the upper panel, the bottom screen to the lower panel.

### Internal resolution

| Setting | Top screen in GL | Bottom screen in GL |
| --- | --- | --- |
| 2x, the default (`native 2`) | 800x480 | 640x480 |
| the panels' own size (`native 1`) | 640x384 | 640x480 |
| 1x (`native 0`) | 400x240 | 320x240 |

At 2x and at the panels' size, the renderer holds the screens' buffer pairs larger in GL than in
memory. Guest memory always holds the 1x bytes in the 1x layout. Viewports are scaled with
rounding so that neighbouring viewports meet without a gap. These modes drop the game's own 2x supersampling of the top screen. The buffer is held at the
target size, and the 2x1 downscale becomes a 1:1 copy in GL.

On the RG DS Plus (two 1024x768 panels) `--native 1` renders each screen at its place on its
panel: 1024x768 for both with the default levers. `--render TWxTH:BWxBH` gives other sizes, which
the app then draws on the same places. Neither is the default there: see
[Performance](09-performance.md), "A higher resolution on the RG DS Plus".

The RG DDS has larger panels, where the screens stand at 1200x720 and 960x720, exactly 3x. The app
knows it by these two sizes (`app/jni/app.cpp`, `rg_dds`). Its default there is `native 1`, and its
default lever is 0, because the top panel has the 3DS screen's own shape and leaves no bars. Twice
that size, each panel pixel the mean of 2x2, was tried on 2026-12-17: it cost 1.66 instead of
0.53 ms of GPU time a guest frame in the boss replay, with as many pictures on time, but the
maintainer played it and chose 3x.

At 2x the top screen's 800 columns do not fit the panel's 640. The app reduces them with a box
filter: each panel pixel shows the mean of the image pixels under it, weighted by area.

### The full-panel view

The top screen is 5:3. The upper panel is 4:3. A 1.6x scale fits the width and leaves 48-pixel
bars above and below. The default fills the whole panel instead, with two levers:

1. **Panel lever** (lever bit 3): a title patch changes three words of the game's camera code. The
   game's view then covers 1.25 times more height and squashes it into its 400x240. The app
   stretches the top screen onto the whole panel. The scene keeps its shape and shows 25 % more
   above and below.
2. **HUD lever** (lever bit 4): the game's 2D layer (HUD, text boxes, menus) keeps its 400x240
   layout, so the stretch makes it 1.25 times too tall. The renderer finds these draws and
   squashes them back to 1:1 in the vertex shader, anchored at their own edge.

A 2D draw is a draw into the top colour buffer whose projection is orthographic: its uniform `c3`
is (0, 0, 0, 1). Its box comes from running the vertex shader on its vertices on the CPU. A box
across the whole screen (fades, black backgrounds, the title logo) stays stretched. A box in one
half is anchored at that half's edge. A box across the middle is squashed about the centre. On the
host, a spike found no torn element in 31,766 2D draws.

Both levers together are the app's default value `lever 24`. `lever 0` gives the letterboxed top
screen at 1.6x. `lever 8` gives the full panel with a stretched HUD.

### Upscaling

Upscaling is nearest only. Each panel pixel shows the image pixel that its centre falls in. At
2.0x this is exact pixel doubling. There is no filter setting. A spike found that sharp sampling
of the 2D layer's linear textures gives 5-17 % more edge sharpness. It is not in the renderer
today.

The RG DS Plus scales by 1.28 x 1.6 and 1.6, so nearest gives image pixels of unequal width
there. `okarina-linux --smooth 1` draws each panel pixel as the mean of the image pixels under it,
weighted by area: a panel pixel inside one image pixel is unchanged, one across a border is a
blend. It is off, and since 2026-12-14 only this option turns it on (the in-game menu's entry is
gone); [Performance](09-performance.md) and [Audio](07-audio.md) have its cost.

The sharp picture costs one texture read per panel pixel: the fragment reads through a nearest
sampler at a coordinate the vertex shader gives (`app/jni/blit.h`). The DisplayTransfer's copy
before it costs one read per pixel too, into a texture cleared first
(`runtime/pica/replay/targets.cpp`). Both passes run for each screen and picture, on 1.57 million
panel pixels and 0.69 million image pixels at 2x, so their cost per pixel counts.

`okarina-linux --shot N` writes each panel's picture once, from guest frame N on, as the panel
gets it: `shot-top.ppm` and `shot-bottom.ppm` in the run's folder. It is for comparing the scaling's
variants by eye in a replay.

## Effects the renderer does not have

The app has two modes, and the build selects the mode:

| Build | A renderer STOP | A guest STOP |
| --- | --- | --- |
| developer build (`app/build.sh <out>`), `pica-replay`, the test tools | ends the run with the STOP line | ends the run |
| every release build, every game APK that the builder makes, and `okarina-linux` (`tools/linux/build.sh`) | leaves out that one draw; the game plays on | ends the run |

In the player's mode, a draw that would stop is left out, and the renderer goes on with the next
command. The first time a kind of STOP comes, the app does four things:

1. It writes the STOP line to logcat, with "(player mode: the draw is left out, the game plays
   on)".
2. It writes a log file into `Okarina-RGDS/logs/` on Android, into the game folder's `logs/` on
   the Plus.
3. It shows a short note on the screen for a few seconds: "Part of the picture is missing: the
   renderer cannot draw it yet; the game goes on." (Android only.)
4. It draws a line over the top screen for 2.5 seconds, as after a save: "Part of the picture is
   missing." On the Plus this line is the only sign. A longer line was cut off at the top
   panel's right edge (replay on the Plus, 2026-12-14).

`okarina-linux --pica-stop-frame N` (and the app's `--ei pica_stop_frame N`) makes the first draw
at or after frame N stop, to see the mode on the device with a replay.

A kind is the STOP line without its frame number, so each kind is told once. Only draws are left
out. Every other renderer STOP, and every GL failure, still ends the run.

A missing draw is a gap in the picture that the game never learns of. The game does not read its
pictures back, so its state and its save are not at risk. A guest STOP is different: the only way
on would be a made-up reply to the game, with effects nobody can predict. So a guest STOP stays a
hard stop in both modes.

## Lessons from the Mali driver

After the pictures were right, the render thread's CPU time was the largest cost. Most of it was
in the Mali driver, inside the GL calls of each draw. A series of spikes looked at why:

| Question | Finding |
| --- | --- |
| Is a state change expensive? | A change of a fragment program's uniform values cost the driver 100-150 µs on a bench. Moving them to one bound uniform buffer did not carry to the app. |
| What does a draw cost with no change? | A floor of about 41 µs per `glDrawRangeElements`, whatever changed. |
| Where in the driver? | About a third builds the GPU job and copies descriptors. Dependency tracking, the pipeline object's check and a log message formatted on every draw take most of the rest. The kernel takes nothing. |
| Which GL use lowers the floor? | One linked program instead of a program pipeline object: 40-41 µs down to 21-23 µs per call. |
| What else costs per draw? | Our own work between draws pushes the driver's code and data out of the CPU caches. The driver ran at 0.13 instructions per cycle in the app and 0.31 on a clean bench. |

From these we took three changes:

1. Linked programs instead of program pipeline objects (above).
2. Deferral: a draw does all its own work first (stream buffers, caches, texture decodes), and
   lists its GL calls instead of making them. At a flush point the renderer makes all listed calls
   back to back. The driver then runs with warm caches.
3. Repeats as instances, and up to four held draws at once, so that a repeat can join its held
   draw across other draws. Only commuting draws may be reordered: opaque, depth test Less with
   depth write, into one colour and depth buffer.

A flush point is any GL work outside the list, for example a read-back, a transfer or a load of
a buffer pair. New memory written and the end of a frame record are flush points too.

The result on the Ganondorf fight recording: the GL calls of a run went from 2.75 million to 1.85
million. The maintainer played the fight on the RG DS on 2026-12-08 and found it smooth. The draw cost
per draw is still the main lever that remains (see [Performance](09-performance.md)).

The GPU itself is not the limit. At 2x it is well under half busy. In one measurement it was
about 30 % busy at the panels' size with display composition (spike, 2026-12-02).

## Sources

- `docs/pica-capture.md`: frame record format, write tracking, completeness check, sizes
- `docs/hle-services.md`: the game's `gsp::Gpu` requests and GX commands
- `runtime/hle/ipc_gsp.cpp`: GSP shared memory layout, GX queue, MemoryFill status
- `runtime/hle/capture.cpp`: recorder and boundary publish
- `runtime/pica/pica.h`, `pica.cpp`: command header, register file, STOP lines, Renderer interface
- `runtime/pica/draw.cpp`: draw and depth decoding, what stops
- `runtime/pica/vsh.h`, `vsh.cpp`: vertex shader translation, supported opcodes
- `runtime/pica/combiner.h`, `combiner.cpp`: combiner, fragment operations, blend
- `runtime/pica/texunit.h`, `texture.h`: texture units and decoders
- `runtime/pica/lighting.h`, `lighting.cpp`: what of fragment lighting is built and what stops
- `runtime/pica/fog.h`, `transfer.h`: fog, DisplayTransfer, TextureCopy
- `runtime/pica/replay/targets.h`: framebuffer cache, lazy write-back, native and 2x scaling
- `runtime/pica/replay/pipeline.h`: stream buffers, repeats, held draws, levers
- `runtime/pica/replay/kept.h`: which draws' indices and vertices the streams still hold
- `runtime/pica/replay/fshader.h`, `vshader.h`, `pairlink.h`: linked programs, binary cache, pair thread
- `runtime/pica/replay/shaderlist.h`, `app/jni/shader_prep.h`, `app/jni/shaders.cpp`: program list linked before play
- `runtime/pica/replay/hud.h`: the 2D rule under the panel lever
- `runtime/pica/replay/calls.h`: the GL call list
- `runtime/pica/replay/main.cpp`, `egl.h`: `pica-replay` commands, headless Mesa context
- `app/jni/blit.h`: panel placement, box filter, nearest upscale
- `app/jni/app.cpp`: player's mode note and log
- `runtime/hle/ipc.h`: guest levers (panel)
