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
| `.code` | 0x000000 | **2 784 928 B** (2.66 MiB) | plaintext ARM11 code, **not** BLZ-compressed (entropy ~7.2), sha256 `53d792af…` |
| `banner` | 0x2A8000 | 303 392 B | CBMD |
| `icon` | 0x2F2200 | 14 016 B | |
| `logo` | 0x2F5A00 | 8 192 B | |

`.code` layout is the standard 3DS one: `.text` at the segment base (ARM), then
`.rodata`/`.data`, with the CRT startup at the entry point from the exheader.
**The payload is not ARM code** — see the finding below. Do not start
recursive descent on it.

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

* `romtool verif` must check both the exheader hash and the ExeFS/RomFS
  superblock hashes before anything else runs.
* Every extraction writes a `manifest.json` with `path -> sha256, size`, and CI
  re-runs the pipeline twice to prove determinism.
* Nothing extracted from the ROM is ever written outside `build/`.
