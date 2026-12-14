# ROM layout — verified against the user's dump

File: `Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci`
Size: 536 870 912 bytes (512 MiB, power-of-two padded media size).
`sha256 = a12d30e6c2c2e81618ac595ead12d02abe59b0725e1ef788cf74cf02091554cb`

All multi-byte fields are little-endian. NCSD offsets/sizes are in **media units
of 0x200 bytes**.

## NCSD header (file offset 0x000)

| Offset | Field | This dump |
| --- | --- | --- |
| 0x100 | magic `NCSD` | ok |
| 0x104 | media size (units) | `0x00100000` -> 512 MiB |
| 0x108 | media id | `0004000000033500` (the little-endian value `romtool verif` prints; the same as the program id below) |
| 0x110 | partition fs type | 0 |
| 0x118 | partition crypt type | 0 |
| 0x120 | partition table, 8 x {offset u32, size u32} | see below |

| Partition | Offset (units) | Size (units) | Bytes | Use |
| --- | --- | --- | --- | --- |
| 0 | `0x20` | `0x0E347C` | 454.6 MiB @ 0x4000 | game NCCH |
| 1 | `0x0E349C` | `0x0410` | 0.5 MiB | manual NCCH |
| 7 | `0x0E38AC` | `0xF0E9` | 30.1 MiB | update partition |

Confirmed on a second card image of the same title (`ROMFILE/… (Europe).3ds`,
`CTR-P-AQEP`): same field offsets, media size `0x00100000`, game partition at
`0x4000` (460.0 MiB), manual at `0x1CC0B800` (1.2 MiB), update at `0x1CD43800`
(33.9 MiB). Two independent card images reproducing the offsets is what promotes
this table from "read once" to `verified` (`docs/assumptions.md` A27). Note the
magic sits at **0x100**, not 0 — byte 0 is the header signature, so a parser that
tests `"NCSD"` at 0 reports every card image as unknown.

## Game NCCH (file offset 0x4000)

| Offset | Field | Value |
| --- | --- | --- |
| 0x100 | magic | `NCCH` |
| 0x104 | content size (units) | `0x0E347C` |
| 0x108 | partition id | `0035030000000400` |
| 0x110 | maker code / version | `01` / `0x0002` |
| 0x114 | reserved (0) | — |
| 0x118 | program id | `0004000000033500` |
| 0x150 | product code | `CTR-P-AQEE` |
| 0x160 | exheader sha256 | — |
| 0x180 | exheader size | `0x400` |
| 0x190 | plain region | off 5 units, size 1 unit |
| 0x1A0 | ExeFS | off 6 units, size `0x17BE`, hash 1 unit |
| 0x1B0 | RomFS | off `0x17C4` units, size `0x0E1CB8` units |
| 0x1C0 | ExeFS superblock hash | — |
| 0x1E0 | RomFS superblock hash | — |

**Decryption check** (use this as the import gate):
`sha256(bytes[0x4200 .. 0x45FF]) == header[0x160 .. 0x17F]` -> true.

## ExeFS (file offset 0x4C00)

Header at 0x4C00, 10 entries of **`{ char name[8], offset u32, size u32 }`** (name FIRST —
this is verified against the dump and contradicts the common `{offset,size,name}`
assumption; a parser using the latter silently reports every name one slot off);
file data starts at header + 0x200.

| File | Offset in data | Size | Notes |
| --- | --- | --- | --- |
| `.code` | 0x000000 | **2 784 928 B** (2.66 MiB) | sha256 `53d792af…`. **LZrev-compressed**; it decodes to the 4 567 040 B program image — see "The `.code` payload" below |
| `banner` | 0x2A8000 | 303 392 B | CBMD |
| `icon` | 0x2F2200 | 14 016 B | |
| `logo` | 0x2F5A00 | 8 192 B | |

The ExeFS extent is 6 078 media units = 3 111 936 B, of which the first 0x200 is
the header: the **data area is 3 111 424 B** and the four files above fill
3 110 528 B of it. Nothing else fits in there.

The header also stores a sha256 per file, and GBATEK's ExeFS page fixes the
layout: *"File hashes are stored in reverse order, i.e. the hash at offset 0x1E0
corresponds to the first ExeFS section."* So entry `i` owns `0x200 - 32*(i+1)` —
`.code`'s hash sits at header +0x1E0, i.e. **file offset 0x4DE0**. `romtool verif`
now checks all of them (4/4 match on this dump), which is what makes "the bytes
we extracted are Nintendo's" a fact rather than an assumption.

The decoded `.code` is a flat program image: `.text` at the segment base (ARM), then
`.rodata`/`.data`, with the CRT startup at the exheader's entry point. The stored bytes
are that image compressed — see below. Analyse the decoded image (`romtool elf`), never
the stored bytes.

## The `.code` payload — LZrev-compressed

The stored `.code` (2 784 928 B) is compressed. ExHeader+`0x0D` bit 0 is the documented
"compressed `.code`" flag and it is set on this dump; the scheme is GBATEK's "LZrev - Reverse
Decompression", a reverse LZSS read from the high end down, whose header is a footer.
`romtool decode` undoes it and `romtool elf` wraps the result. One command shows the numbers:

```
build/romtool payload <rom.cci>
  exheader flag  .code compressed (ExHeader+0x0D bit 0 set) -> LZrev decoded
  .code decoded  4567040 B (4.36 MiB)
  decoded vs exheader page-aligned span 4567040 B: exact match (+0 B)
  ok    words with cond == 0xE             72.98 % (uniform random 6.25 %)
  ok    STMDB sp!,{...,lr} prologues       8881 (2039 per MiB)
VERDICT: .code looks like an ARM program image
```

It exits 1 when the decoded `.code` is not a program image (gate: AL at least 60 %, at least
1000 prologues per MiB), so a dump that is not fine is refused by name.

Until 2026-11-25 this section argued that the payload was neither code nor a known codec: every
measurement in it had been made on the compressed bytes. That misreading and its numbers are
history: `docs/reviews/001-payload-r10.md`, `docs/reviews/007-codec-resolved.md`,
`docs/spikes/S5-code-payload-codec.md`, the retro `docs/retros/P0.5-compressed-payload-misread.md`
and the ledger rows A2, A17, A21 and A28 (invalidated).

**Same-build containers agree byte for byte (2026-11-25).** A third container, an
NCSD card image of the EUR build, holds a `.code` identical to the decrypted EUR
`.cia`'s: 2 784 916 B, `fe5830b1b147…`, and `banner`/`logo` identical as well.
The two ExeFS regions differ in 36 bytes, and **none of them are in `.code`**: 32
at `0x1A0` — which is the hash slot of entry 2 under the reverse-order rule, i.e.
the hash of `icon` — and 4 inside `icon` itself, at `icon+0x2018`, the SMDH
region-lockout field. The icon hash slot differs *because* the icon differs; that
is a consistent container, not a spurious difference. The pair also differs in one
exheader bit (`+0x0D`, xor `0x02`, SD application) and in the two derived NCCH
header hashes, so the two are not untouched copies of one dump.

**Do not conclude that a hash slot for a nonexistent entry is free space.** The
ExeFS superblock hash covers bytes `0..0x1FF`, slots included, so rewriting one
without rehashing makes `verif` fail. Compare per-file data and per-file hashes,
never the raw ExeFS blob as a unit.

So the encoding is deterministic and container-independent: the decoder needs no key and no
per-container state.


## Function seeds in the analysis ELF

`romtool elf` writes `.symtab` + `.strtab` + `.shstrtab` after the `PT_LOAD`
segments: one `STT_FUNC` symbol per prologue decoded **in the executable
segment's bytes** — one per address. Only that segment is scanned: the exheader's
split says `.rodata` is not executable, so a prologue-shaped word there is data
that happens to decode. A **seed** is an address where a function begins:

* ARM `STMDB sp!, {…, lr}` is `0xE92D4xxx` with register bit 14 (LR) set and bit
  15 (PC) clear; Thumb-1 `PUSH {…, lr}` is `0xB5xx`, i.e. `1011 010M
  register_list` with M=1 (ARM ARM, load/store-multiple and 16-bit encodings).
* `st_size` is **0: a prologue does not tell you where the function ends**. The
  analyser follows the control flow; a length guessed by looking for the next
  prologue is wrong for every function not immediately followed by one.
* The name derives from the address (`sub_<hex>`), never from a ROM string table.
  A Thumb seed sets bit 0 of `st_value`, the Arm ELF ABI's "decode as Thumb";
  without it an analyser reads the bytes as ARM.

The entry point stays at the image base, and that is not a gap being papered over:
the ExHeader carries code-set **extents** (the `{address, page count, size}` triples
at `+0x010`/`+0x020`/`+0x030` above) and no entry field, and neither the NCCH header
nor the ExeFS entry table names one. If a real entry is ever found, name its offset
here; do not infer one from the base.

`romtool elf` applies the split only when the NCCH header's exheader `sha256`
authenticates the exheader it was read from, because an unverified split is a guess
about which bytes are code. When that check fails, when `--base` disagrees with the
address the exheader gives for `.text`, or when the triples do not fit the image, the
ELF carries one flat RX segment and **no seeds at all** and prints the reason. That
segment and the tool's entry share one value: the exheader's own code address once it
authenticated, `--base` only when no exheader address survived. A `--base` that
disagrees with an authenticated exheader therefore does not move the flat segment; it
only makes the split inapplicable.

A flat segment is executable because the real range is unknown, not because every
byte in it is code: in this path **no byte range is known to be code**, so no
symbol is placed at all — not one per candidate. A prologue-shaped word in it is
therefore an unresolved candidate, and the tool does not guess whether it begins a
function or is a constant wearing that shape.

What is measured about that shape, in bytes known **not** to be code: the 2 KiB
whole-media sweep finds 56 windows reaching AL ≥ 60 %, of which **0** also carry a
prologue density (262 144 windows swept), and this title's stored `.code` — compressed
bytes, so not code as they are stored (the measurement of the misreading, above) — carries
89 `STMDB sp!,{…, lr}` words in 2.66 MiB, 34 per MiB, against the 2039 per MiB of the
decoded image. So a prologue-shaped word is rare in the non-code
bytes this project has measured, at the unit it was measured in. That is a density
in those bytes; it is not an inference about the flat segment, where nothing here
separates the two populations — which is why the seed is refused rather than
filtered.

The one measurement of the *cost* of refusing is ledger A31, and it is about
discovery, not density: with the real three-segment split Ghidra reported
9 592 procedures against 9 589 for the flat RWX layout (+3, +0.03 %), so mapping
`.rodata` as code did not manufacture procedures there. Nothing promises a
procedure density in the flat path either way.


## RomFS (file offset 0x2FC800, 451.6 MiB)

Header `IVFC` at `0x2FC800`. Names are **UTF-16LE with a u32 byte-length field**
(an 8-bit-name parser produces garbage, the first trap here), and every node
length is padded to 4 bytes.

The IVFC header's *level-3 offset* (`+0x3C`, `0x389000` here) is **not** where the
tree starts — it describes level-3 hash data. The Level-3 partition begins at
`romfs+0x1000`, and the four tables there must be sequential; that is the test
that identifies the header, and only one candidate satisfies it:

| Field | Value (relative to `romfs+0x1000`) |
| --- | --- |
| header length | `0x28` |
| Directory HashKey table | `0x28` + `0xD4` |
| Directory Metadata table | `0xFC` + `0x794` |
| File HashKey table | `0x890` + `0x1E74` |
| File Metadata table | `0x2704` + `0x20DE4` |
| File data | `0x234F0` (16-byte aligned) |

Directory metadata entry (offsets in bytes, `0xFFFFFFFF` = none):

```
+0x00 parent (self for root)   +0x04 next sibling dir   +0x08 first child dir
+0x0C first file               +0x10 next dir in hash bucket
+0x14 name length (bytes)      +0x18 name, padded to 4
```

File metadata entry — **the field layout this file previously had wrong**:

```
+0x00 containing directory     +0x04 next sibling file
+0x08 data offset (u64, from the start of the file-data region)
+0x10 data size (u64)          +0x18 next file in hash bucket
+0x1C name length (bytes)      +0x20 name, padded to 4
```

The earlier version of this file recorded `+0x04` as the data offset and the
size as a u64 at `+0x10`, which made the "next sibling file" link look
undiscovered and made every second file unreadable. 3dbrew's RomFS page has the
layout; the tell is that `+0x08` holds a small ascending offset for the first
directory's files while `+0x04` chains them.

**The tree is now walked, not guessed.** `romtool tree` traverses from the root
directory (offset 0) through `firstChild`/`nextSibling` and each directory's
`firstFile`/`nextSibling` chain, and asserts the acceptance tests of queue item 2 (closed;
`docs/roadmap-archive.md`):

```
build/romtool tree <rom.cci>
  ok    level-3 tables sequential          4 tables + 16-byte-aligned file data
  ok    directory metadata                 50 entries, all reachable
  ok    file metadata                      1944 entries, all reachable
  ok    tree walk                          no cycles, no dangling links
  ok    file parent fields                 every file's +0x00 names its containing directory
  ok    data extents                       469654431 of 469667584 B, all inside
```

So: **50 directory entries (root included, so 49 subdirectories), 1944 files,
every entry reachable, no cycles, no dangling links, and every `(offset, size)`
inside the file-data region.** Independently re-checked: 0 files whose `+0x00`
parent disagrees with the directory that reaches them, 0 duplicate names
(case-insensitive), 0 overlapping extents, all data offsets 16-byte aligned, and
Nintendo's own IVFC hash tree verifies on all 114 701 + 897 + 8 blocks — so this
metadata describes the real payload, not our reading of it. Paths are real —
`/sound/stream/STRM_QUEEN_ROLL.bcstm`, `/scene/bdan.zar`, `/CmbVShader.shbin`.
Composition by extension: 724 `.zsi`, 576 `.ctxb`, 461 `.zar`, 136 `.moflex`,
15 `.qly`, 8 `.qan`, 8 `.qsp`, 2 `.shbin`.

`romtool get <rom.cci> <path> --out FILE` extracts one file from that tree; the
two `.shbin` shaders came out with a `DVLB` header, confirming they are PICA200
shader binaries rather than data files.

**What the RomFS is *not*:** "four tables then file data" is too simple a model,
and assuming it mis-locates the end of the container. In this dump:

| Region | Size | Note |
| --- | --- | --- |
| header + 4 tables | `0x1028`–`0x234E8` | contiguous, zero gaps; tables are 4-aligned |
| gap to file data | 8 B | file data is 16-byte aligned |
| file data | 469 667 584 B | *derived*: IVFC level-3 size (`+0x44` = 469 812 208) minus `fileDataOff`; not a stored field |
| ↳ actually used by files | 469 654 431 B | the remaining 13 153 B is inter-file 16-byte alignment |
| IVFC hash tree after the level-3 area | 3 709 968 B | level-2 array 3 670 432 B, level-1 array 28 704 B, 3 680 B spare |

The level-3 area ends exactly where the last file ends; the hash tree lives
*beyond* it.

**The hash tree verifies.** `romtool verif` walks all three levels and reports
`RomFS merkle chain  114701 + 897 + 8 hashes, all match` in about 1.7 s on the
451 MiB payload, so "this is the user's own dump, byte for byte" is now a command
rather than a claim. The layout it uses, all three determined by verification
rather than by the field names:

```
master hash array      at 0x60, one sha256 per level-1 block
level 3 data           at 0x1000, size = IVFC +0x44
level 1 array          at align(0x1000 + level 3 size)
level 2 array          at align(level 1 array offset + level 1 size)
block size             1 << IVFC +0x4C (0x1000 here), same for all three levels
hashing                each block zero-padded to the full block size, tail included
```

That last line is the one that costs an afternoon: the final short block of each
level is hashed *padded to 4096 bytes*, not truncated to its real length. With
truncation every level reports exactly one mismatch — its last block — which
looks like corruption rather than a padding mistake.

The real tree (50 directories, walked — the previous "124 subdirectories,
10 files" was a heuristic artifact of the name scan, not a measurement):

```
/                     8 dirs + 2 files (CmbVShader.shbin, profile.shbin)
/actor    348 files   + /actor/keep
/ending   1 file
/kankyo   6 files
/menu     5 files + 10 language dirs (00_JP_JAPANESE … 08_EU_ITALIAN)
         + /menu/map/{bdan,Bmori,DDAN,fm,fm_l,hakadan,hakadan_ch,HIDAN,ice,jyasinzou,MIZUsin,YDAN},
           each with an interior variant (_i / ddan_i / hidan_i / mizusin_i / ydan_i …)
/message  7 files + /message/us
/misc     32 files + /misc/hint (and /misc/hint/movie) + /misc/us/{english,french,spanish}
/scene    830 files (bdan.zar, bdan_0_info.zsi, …)
/sound    2 files + /sound/stream (bcstm streams)
```

Asset notes for later milestones:

* `*.zar` — Zelda archive, 461 files, e.g. `dk_board.zar`; extracts to a `ZAR1`
  header, so it is a container with its own compression inside, not raw LZ data.
* `*.shbin` — **precompiled PICA200 vertex shaders**, 2 files
  (`CmbVShader.shbin` 3144 B, `profile.shbin` 664 B), both starting with `DVLB`.
  These are static, so they get AOT-translated to GLSL at import time — the
  single biggest GPU-side win.
* `*.ctxb` — one PICA texture each, all 576 of them HUD, menu, map-screen, message and
  title textures (`/menu`, `/menu/map`, `/misc`, `/message`, `/ending`; the menu atlases once per
  language under `/menu/NN_LANG/`). Header and format map: `tools/ctxb-decode.cpp`. Formats on
  this dump: RGBA4 354, ETC1A4 155, ETC1 30, RGBA8 14, RGB565 14, RGBA5551 6, IA8 3.
  `python3 tools/extract-ui-assets.py <rom.cci>` writes them as PNGs to `build/assets/ui/`
  (one language by default, `--all-langs` for all) with a `manifest.json` (path, sha256, size,
  format) — the starting point for upscaled HUD textures.
* `*.zsi` (724) and `*.ctxb` (576) dominate by count; `*.moflex` (136) under
  `/misc/hint/movie` plus the exheader's `Mobiclip Debocker/Dec/Demuxer` strings
  mean cutscene video is Mobiclip — a separate subsystem (risk R3).

## Regions

Three builds are accepted (ROADMAP D52); the tables above are the US Rev 1's.

| Region | Product code (NCCH +0x150) | Program id (NCCH +0x118) |
| --- | --- | --- |
| US Rev 1 | `CTR-P-AQEE` | `0004000000033500` |
| Europe | `CTR-P-AQEP` | `0004000000033600` |
| Japan | `CTR-P-AQEJ` | `0004000000033400` |

* The three builds share one segment layout (`.text`, `.rodata`, `.data` and the stack have the
  same addresses and sizes in the exheader), the same RomFS structure, and the same data
  addresses; only the code differs, moved in a few bands of a few dozen bytes up to about 1.2 KiB
  (`docs/spikes/S38-regions.md`). Every address the port patches or reads is therefore a row of
  `runtime/guest/title.cpp` per build, not a second port.
* The card's title version is 16 in the US and European dumps and 0 in a converted Japanese
  `.3ds`, and the program id does not tell two revisions of one region apart. A build is
  therefore named by the SHA-256 of its ExeFS `.code` (D62); `romtool` and the builder hold
  those hashes as identifiers, never content.
* Accepted containers: NCSD (`.3ds`, `.cci`), decrypted. `.cia` and `.cxi` are refused by name.
* Language: the guest answers cfg:u's language block from the build's row and the language the
  app passes (US en/fr/es, Europe en/fr/de/it/es, Japan Japanese; otherwise English): the
  in-game menu's choice, else the builder's, else the device's (`docs/builder.md`).

## Tooling rules

* `romtool verif` checks the exheader hash, the ExeFS/RomFS superblock hashes
  (each a sha256 over the first 0x200 bytes of its region — confirmed on this
  dump, and what authenticates the ExeFS entry table `.code` is read through)
  and the ExeFS/RomFS extents before anything else runs.
* `romtool payload` decodes `.code` when the exheader says it is compressed, decides whether
  the result is a program image, and exits 1 when it is not. Nothing downstream may treat the payload as ARM code unless this
  passes; the gate is in `tests/romtool/run.sh` in both directions.
* `romtool romfs-range <rom.cci>` prints one line, `<file>:0x<offset>:0x<size>`: the RomFS
  level-3 image (`romfs+0x1000`, IVFC `+0x44` bytes), which is what the game opens as archive
  `0x3` with an all-zero binary file path (`docs/reference/Filesystem services - 3dbrew.html`,
  RomFS). It prints only after the RomFS superblock hash and the whole IVFC chain verify; on
  this dump the range is `0x2fd800:0x1c00c3f0` (469 812 208 B). The line is the guest's
  `--romfs` argument. NCSD only, like every other subcommand.
* `romtool decode <rom.cci> --out DIR` writes the decoded program image (`code.image`);
  `romtool elf` wraps it as `code.elf`, which is what the guest and the analysis read.
* `romtool check <rom.cci>` and `romtool import <rom.cci> --out DIR` are the import (ROADMAP
  D50, D51): `check` prints `CHECK: <kind> …` and refuses anything but a decrypted, intact dump
  of the accepted title, `import` writes `romfs.bin` and `code.elf`. The app compiles the same
  core in (`romtool/src/romcore.h`).
* `romtool selftest` checks the sha256 against FIPS 180-4's examples.
* `romtool raw <blob> [--scan]` measures a file that has no container at all —
  a memory dump, an extracted region — and, with `--scan`, reports the longest
  contiguous run of code-like 2 KiB windows and where it starts. This is the tool
  that turns "we need a known decoded image" into a measurement: point it at a
  dump and it either finds a program image in it or says how many windows it
  found (zero is reported as a number, never as silence). It exits 0 whenever it
  produced numbers, because it is a measurement, not a verdict — `payload` owns
  the verdict.
* Every extraction writes a `manifest.json` with `path -> sha256, size`, and CI
  re-runs the pipeline twice to prove determinism.
* Nothing extracted from the ROM is ever written outside `build/`.
