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
| 0x108 | media id | `0035030000000400` |
| 0x110 | partition fs type | 0 |
| 0x118 | partition crypt type | 0 |
| 0x120 | partition table, 8 x {offset u32, size u32} | see below |

| Partition | Offset (units) | Size (units) | Bytes | Use |
| --- | --- | --- | --- | --- |
| 0 | `0x20` | `0x0E347C` | 454.6 MiB @ 0x4000 | game NCCH |
| 1 | `0x0E349C` | `0x0410` | 0.5 MiB | manual NCCH |
| 7 | `0x0E38AC` | `0xF0E9` | 30.1 MiB | update partition |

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
| `.code` | 0x000000 | **2 784 928 B** (2.66 MiB) | sha256 `53d792af…`. **Not ARM code and not a known codec** — see "The `.code` payload" below |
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

`.code` would normally be a flat program image: `.text` at the segment base
(ARM), then `.rodata`/`.data`, with the CRT startup at the exheader's entry
point. On this dump it is none of those — see below. Do not start recursive
descent on it.

## The `.code` payload — measured, not assumed

One command reproduces every number here, on the real dump:

```
build/romtool payload <rom.cci> --scan
```

It exits 1 when `.code` is not a program image, so a future dump that is fine
does not need anyone to remember this section.

**Structural impossibility first.** The exheader's code-set info (three
`{address, page count, size}` triples at exheader +0x010, +0x020, +0x030, each
self-consistent because `page_align(addr + size)` equals the next address) sizes
the program image at text 3 971 496 + rodata 189 256 + data 397 856 =
**4 558 608 B (4.35 MiB)**. The ExeFS stores 2 784 928 B — **61.1 %** — and the
entire ExeFS data region is 2.97 MiB. The container physically cannot hold the
described image uncompressed. So the payload is either compressed or is not the
program image; the two possibilities are separated by the measurements below.

| Measurement | This dump | What real ARM code gives |
| --- | --- | --- |
| words with `cond == 0xE` (AL) | **7.30 %** | 60–95 % (uniform random 6.25 %) |
| `STMDB sp!,{…, lr}` prologues | **89** (34 per MiB) | thousands (~1000+ per MiB) |
| `BX lr` epilogues | 22 | hundreds+ |
| Thumb `B5xx`/`BDxx` push/pop | 4 747 / 5 744 | above chance (5 439 here) — **below** chance |
| printable runs ≥ 8 B | 674, all noise | format strings, paths |
| byte entropy | **7.21** bits/byte, flat 7.01–7.28 per 64 KiB | ~6.0–6.5, varying by segment |
| documented codec header | **none** (BLZ@+4, LZ10/11, Yaz0, LZ4, zlib, gzip) | a codec would leave one |
| headerless LZSS search | 90 flag/match variants: best output **33 B** of a declared 4 558 608 | a real variant would decode the image |
| zlib −9 self-compression | **89.6 %** | 99.7 % for a zlib stream, 100.0 % for `urandom` |
| whole-media sweep, 2 KiB windows | 262 144 windows: 56 reach AL ≥ 60 %, **0** also carry a prologue density | code would light up thousands |

Two things are worth stating because they were nearly mistakes:

* **AL fraction alone is not a code test.** Windows reach AL 100 % with zero
  prologues because 16-bit little-endian sample data (~−6656) puts `0xE_` in
  every fourth byte; the sweep therefore requires an AL fraction **and** a
  function layout, and it counts the AL-only windows separately so the false
  positive stays visible.
* **Flat entropy is not proof of a codec, and a bad compression ratio is not
  proof against one.** Local entropy never moves across 2.66 MiB (6.99–7.28 per
  64 KiB where a compressed stream swings between literal- and match-heavy
  runs), and zlib −9 still removes 10.4 %. But that ratio only rules out
  *entropy-coded* formats: a pure LZ/LZSS stream without entropy coding normally
  sits at 85–95 %. The load-bearing evidence is the decoder search — no
  documented header, and 90 hand-written flag-byte LZSS variants (8- and 16-bit
  flag words, both bit orders, five match encodings, start offsets 0–8) never
  get past 33 output bytes.

Also tested and rejected as transforms of real code: 1–7 bit stream offsets,
nibble swap, bit reverse, `NOT`, an 8×8 bit transpose, even/odd byte
de-interleaving, and a repeating-key XOR (falsified because all four byte
positions inside a word share one distribution — real ARM puts 0xE in the top
byte of most words). Best alternative AL fraction was 12.1 %; the gate wants 60 %.

**The payload is not random filler either.** It carries authentic OoT3D build
paths in plaintext — `d:\home\queen\dailyBuild\game_us\sources\z_en_elf.cpp`,
plus `z_player`, `boss_fd`, `boss_tw` — and scene names (`GORON`, `KOKIRI_SHOP`,
`BOSS`), with a NUL inserted every 8 characters. So it is *derived from* the real
program but mangled; the residue classes mod 2…17 are uniform, so no simple
interleave explains the mangling. Combined with the per-file hashes and the
superblock hashes all verifying, the container vouches for these exact bytes:
this is not an extraction error on our side.

**Conclusion.** Route (a) of `ROADMAP.md` queue item 1 is exhausted: there is no
documented codec to try, no headerless variant that decodes, and no transform to
undo. The remaining test is route (b), and it costs 32 bytes: compare the
ExeFS `.code` hash field at **file offset 0x4DE0** (`dd bs=1 skip=$((0x4DE0))
count=32`) against a second, independently obtained dump. Until then the payload
is unusable and no decompressor work is justified.


## RomFS (file offset 0x2FC800, 451.6 MiB)

Header `IVFC` at `0x2FC800`. The Level-3 metadata (`FST`) begins around
`romfs+0x1100`; directory names are **UTF-16LE with a u32 byte-length prefix**
(an 8-bit-name parser produces garbage, which is the first trap here).

**Partially decoded** (from the 3dbrew RomFS page, now checked in as
`docs/RomFS - 3dbrew.html`). The Level-3 header sits at `romfs+0x1000`; it was
found by requiring the four tables to be sequential, which only one candidate
satisfied:

| Field | Value (relative to `romfs+0x1000`) |
| --- | --- |
| header length | `0x28` |
| Directory HashKey table | `0x28` + `0xD4` |
| Directory Metadata table | `0xFC` + `0x794` |
| File HashKey table | `0x890` + `0x1E74` |
| File Metadata table | `0x2704` + `0x20DE4` |
| File data | `0x234F0` |

Directory metadata entry: `{parent u32, nextSibling u32, firstChild u32,
firstFile u32, nextInBucket u32, reserved u32, name utf16 at +0x18}`. Walking
that recovered **50 directories and 1944 files** with real paths — `/sound`,
`/scene`, `/message`, `/misc/.../english`, `/misc/hint/movie` — which settles
that the payload is genuine OoT3D data.

File metadata entry header is `0x20` bytes then the name at `+0x20`, with the
name length in **bytes** at `+0x1C` (this is why a null-terminated reader
produced garbage tails):

```
+0x00 containing dir   +0x04 data offset   +0x10 data size (u64)
+0x18 next in hash bucket (0xFFFFFFFF = none)   +0x1C name length (bytes)
```

First entry decodes cleanly: `CmbVShader.shbin`, data offset `0x40`, size
`0xC48` (3144 B), name length `0x20` (32 B = 16 UTF-16 chars).

**Still unconfirmed:** the sibling/next-file link that chains several files
inside one directory, and the padding rule between variable-length entries, so
`romtool` still emits a name inventory rather than a full tree. Do not merge
partial-tree code that trusts an unverified sibling field.

Root has **124 subdirectories, 10 files**. Verified top-level names:

```
actor  ending  kankyo  menu  message  misc  scene  sound  keep
00_JP_JAPANESE  01_US_ENGLISH  02_EU_ENGLISH  03_EU_GERMAN  04_EU_FRENCH
05_US_FRENCH    06_EU_SPANISH  07_US_SPANISH  08_EU_ITALIAN
map/{ bdan, Bmori, DDAN, fm, fm_l, hakadan, hakadan_ch, HIDAN, ice,
      jyasinzou, MIZUsin, YDAN  }  (+ *_i "interior" variants)
movie/{ english, french, spanish, stream }
```

Asset notes for later milestones:

* `*.zar` — Zelda archive (LZ-compressed bundles), e.g. `dk_board.zar`,
  `zelda_ahg.zar`. Needs a decompressor in `romtool`.
* `*.shbin` — **precompiled PICA200 vertex shaders** (`CmbVShader.shbin`,
  `profile.shbin`). These are static, so they get AOT-translated to GLSL at
  import time — this is the single biggest GPU-side win.
* `movie/` + the exheader's `Mobiclip Debocker/Dec/Demuxer` strings mean
  cutscene video is Mobiclip; treat it as a separate subsystem (risk R3).

## Tooling rules

* `romtool verif` checks the exheader hash, the ExeFS/RomFS superblock hashes
  (each a sha256 over the first 0x200 bytes of its region — confirmed on this
  dump, and what authenticates the ExeFS entry table `.code` is read through)
  and the ExeFS/RomFS extents before anything else runs.
* `romtool payload` decides whether `.code` is a program image, and exits 1 when
  it is not. Nothing downstream may treat the payload as ARM code unless this
  passes; the gate is in `tests/run.sh` in both directions.
* Every extraction writes a `manifest.json` with `path -> sha256, size`, and CI
  re-runs the pipeline twice to prove determinism.
* Nothing extracted from the ROM is ever written outside `build/`.
