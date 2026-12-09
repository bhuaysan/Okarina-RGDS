# Okarina RGDS

Clean-room native port of **The Legend of Zelda: Ocarina of Time 3D**
(Nintendo 3DS, `CTR-P-AQEE` Rev 1) to the **Anbernic RG DS** — both screens, no
emulator and no recompiler: the device's CPU executes the game's own 32-bit ARM
code directly.

Our own stack: a loader that maps the game's program where the 3DS maps it, a
hand-written HLE layer for the 3DS kernel and services, and a PICA200 command-stream
translator targeting GLES 3.1. It is written from hardware documentation and from
behaviour notes. No 3DS recompilation or decompilation project is used, and nobody who
writes the port's code reads emulator source: a separate oracle agent may read Azahar's
and hands on only notes in its own words (`AGENTS.md` §1, `ROADMAP.md` D54).

---

## Status

Phases P0 to P5 are done; P6 (the product) is under way. The live state, with the evidence for
each row, is `ROADMAP.md` ("State at a glance", "Phases") — this section only says what exists.

- **The game plays on the RG DS.** A small 32-bit process maps the decoded program at the
  addresses the 3DS uses and runs it (`docs/guest-process.md`); our implementation of the 3DS
  kernel calls and services carries it, and the app draws both screens through our PICA200
  translation (`runtime/pica`), with buttons, touch, circle pad, motion, sound, saves and
  savestates (`docs/savestate.md`).
- **30 fps locked** in the owner's three scenes, accepted on the device on 2026-12-02 (P5's gate,
  `docs/perf.md`). The default is 2x internal resolution with the top screen on its whole panel.
- **Two ways onto the device** (`docs/builder.md`): a builder on the player's computer packages
  their own dump into an APK (command line only for now), or the shell APK imports the dump on
  the RG DS.
- **Not finished:** places and events no run has reached yet (the sweeps of `ROADMAP.md` item
  149), fragment lighting beyond its first slices (item 136), other regions and file kinds (only
  `CTR-P-AQEE` Rev 1 as `.cci` is accepted today, item 145), and the rest of P6.

## Try it

Requires `cmake`, `ninja`, a C++20 compiler, and your own legally obtained
decrypted dump (`.cci`). The guest and the app also need the Android NDK and SDK
(`docs/toolchain.md`); without them the gate names those parts as skipped.

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build

sh tools/preflight.sh              # the full gate: build, every test area, guard, the APK, the ROM stage
sh tools/install-hooks.sh          # optional: the fast stage on commit, the full stage on push

ROM="Legend of Zelda, …(Rev 1).cci"
./build/romtool verif   "$ROM"                       # container + hash verification
./build/romtool list    "$ROM"                       # partitions, ExeFS, RomFS inventory
./build/romtool extract "$ROM" --out build/import    # .code/.banner/.icon/.logo + manifest
./build/romtool elf     "$ROM" --out build/import    # build/import/code.elf, the guest's program
./build/romtool romfs-range "$ROM"                   # <rom>:<offset>:<size>, the guest's --romfs
./build/romtool tree    "$ROM"                       # RomFS FST walk + its acceptance checks
./build/romtool get     "$ROM" CmbVShader.shbin --out build/import/CmbVShader.shbin

# the real program on the host (under qemu-arm), 60 frames:
sh tools/run-guest.sh build/import/code.elf 60 build/guest/guest \
  --romfs "$(./build/romtool romfs-range "$ROM")" --save-dir "$(mktemp -d)" --frames 60

sh app/build.sh build/app          # the development APK; running it on the device: app/push-game.sh
```

Everything ROM-derived lands in `build/` and stays out of git by design.

### Checking your work

`tools/preflight.sh` is the single definition of "green", in two stages. `--fast` (the commit
hook) builds, runs the guard and the test areas the staged change touches. Without an argument
(before a merge) it runs every test area (`tests/run.sh`: synthetic fixtures and synthetic guest
programs only — **no ROM needed**), `tools/guard-repo.sh`, the app's APK build and, when the
owner's ROM is present, the ROM stage (`tests/rom/`). It asserts each gate's verdict line as well
as its exit code, because a check that exits 0 without printing anything is its own failure
class, and its verdict names every part it skipped. `.github/workflows/ci.yml` calls the same
script, so CI is a backstop rather than a second, weaker copy.

## Build the game APK with the CLI

The steps are in the [README](../README.md#for-developers-build-with-the-cli). This section gives the options and the signing key.

### Settings

Add these options to the `build` command. Use `--help` to see all options.

| Option | Values | Default |
| --- | --- | --- |
| `--resolution` | `2x`, `native`, `1x` | `2x` |
| `--aspect-4-3` / `--no-aspect-4-3` | top screen on the full panel, or the 3DS shape | on |
| `--gyro` / `--no-gyro` | aim by motion | on |
| `--gyro-sens` | sensitivity in percent, 1 to 1000 | `100` |
| `--gyro-invert` | `none`, `yaw`, `pitch`, `both` | `none` |
| `--counter` / `--no-counter` | frame counter at start (R3 toggles it) | off |

### Signing key

The first build makes a signing key in `~/.config/oot3d-builder/`. Keep this key. A new build with the same key installs as an update.

A game that the builder APK on the device installed has a different key. Remove that game before you install your own build. Your saves stay:

```bash
adb uninstall dev.oot3dnative.game
```

## Where to read next

| File | What it gives you |
| --- | --- |
| **`docs/architecture/`** | the technical reference: how the 3DS, the RG DS and the port work, and how we know it |
| **`ROADMAP.md`** | the live queue, phase gates, decisions already taken — **start here** |
| `PLAN.md` | design: architecture, dual-screen mapping, RG-DS performance plan, risk register |
| `AGENTS.md` | binding rules for humans and agents (clean-room, legal, code, device) |
| `docs/guest-process.md` | the 32-bit process that runs the game: loader, rewriting, memory map, threads |
| `docs/hle-services.md` | what the game sends each kernel call and service; status: `python3 tools/hle-status.py` |
| `docs/pica-capture.md` | the recording of a run's PICA200 commands that `pica-replay` renders |
| `docs/savestate.md` | savestates: what is written, how a state is loaded |
| `docs/builder.md` | the APK builder and the import on the device |
| `docs/device-rgds.md` | measured hardware facts: RK3568, Mali-G52, **two independent 640×480 displays** |
| `docs/rom-layout.md` | verified `.cci` offsets, ExeFS/RomFS/FST structure |
| `docs/toolchain.md` | what is installed and how each tool must be invoked |
| `docs/rea-setup.md` | the REA analysis backend, and what it needs to be useful |
| `docs/perf.md` | the measurement log — one row per run, no claim without one |
| `docs/oracle/` | behaviour notes from the oracle, the second team of the clean room (`AGENTS.md` §1) |
| `docs/reviews/README.md` | how a round of work is closed and falsified (the numbered files beside it are history) |
| `docs/findings.md` | non-blocking findings not yet scheduled |
| `docs/learnings.md` | ≤10 rules distilled from past milestones, read at every session start |
| `docs/retros/` | one 20-line retro per closed phase — why the rules exist |
| `docs/spikes/` | timeboxed questions and their keep/kill verdicts |
| `docs/assumptions.md` | the closed ledger of load-bearing claims (no new rows; `ASSUMPTION:` comments and checks instead) |

## Handover

There is no `START.md` to go stale. `AGENTS.md` carries the rules (loaded
automatically), `ROADMAP.md` the live queue, `docs/learnings.md` the rules
retros merged. A session reads them at its start.

## Target hardware

Anbernic RG DS (`rk3568_u`, Android 14): RK3568 4×Cortex-A55, Mali-G52 2EE,
GLES 3.2, 2.9 GiB RAM, and two 640×480@60 Hz panels exposed as separate Android
displays. By default the top screen is rendered at 2x with the game's view widened to
fill its 640×480 panel (letterboxed 400×240 → 1.6×, 640×384, by a setting); the bottom
screen is 320×240 → 2.0× (640×480, fullscreen, and it is the touch surface).

## Legal

This repository ships **tooling only**. It contains no ROM, no extracted assets,
and no recompiled or decompiled game code — those are derivative works and stay
outside version control. You must supply your own copy of the game: the builder
packages it into an APK for your own use, or the shell APK imports it on the device;
neither starts the game without it. Not affiliated with or endorsed by Nintendo.

## Licence

GPL-3.0-or-later, see [LICENSE](../LICENSE). The game itself is not part of this repository.
