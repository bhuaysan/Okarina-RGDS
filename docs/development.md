# Okarina RGDS

Clean-room native port of **The Legend of Zelda: Ocarina of Time 3D**
(Nintendo 3DS, `CTR-P-AQEE` Rev 1) to the **Anbernic RG DS** and **RG DDS** (Android) and **RG DS Plus**
(BananaOS, Linux). Both screens, no
emulator: the CPU of the RG DS and the RG DS Plus executes the game's own 32-bit ARM
code directly. The RG DDS's CPU cannot, so our own translator turns that code into 64-bit ARM code
there.

Our own stack: a loader that maps the game's program where the 3DS maps it, a
hand-written HLE layer for the 3DS kernel and services, and a PICA200 command-stream
translator targeting GLES 3.1. It is written from hardware documentation and from
behaviour notes. No 3DS recompilation or decompilation project is used, and nobody who
writes the port's code reads emulator source: a separate oracle agent may read Azahar's
and hands on only notes in its own words (`docs/architecture/10-method.md`).

---

## Status

- **The game plays on the RG DS.** A small 32-bit process maps the decoded program at the
  addresses the 3DS uses and runs it (`docs/guest-process.md`). Our implementation of the 3DS
  kernel calls and services carries it, and the app draws both screens through our PICA200
  translation (`runtime/pica`), with buttons, touch, circle pad, motion, sound, saves and
  savestates (`docs/savestate.md`).
- **30 fps** in three measured scenes on the RG DS, accepted on the device on 2026-12-02. The
  default is 2x internal resolution with the top screen on its whole panel.
- **Two ways onto the RG DS** (`docs/builder.md`): a builder on the player's computer packages
  their own dump into an APK (command line only for now), or the shell APK imports the dump on
  the device.
- **The RG DDS plays the same APK** at 3x and, by default, 60 pictures a second, with savestates
  (checked on the device on 2026-12-19, `docs/savestate.md`). Its CPU has no 32-bit state: the app
  picks the 64-bit guest there (`docs/architecture/04-native-execution.md`).
- **The RG DS Plus runs the game, but not yet well enough.** One file, `Okarina.sh`, installs
  it from BananaOS's menu. Until 2026-12-13 the app ran out of memory within minutes in heavy
  scenes; separable shader programs fixed that (`docs/architecture/06-graphics.md`). Still open:
  the picture rate is 26 to 28 a second in a boss fight and on Hyrule Field where it should be
  30, and a first start with empty shader caches has not been measured.
- **Not finished:** places and events no run has reached yet, fragment lighting beyond its first
  slices, and other regions and file kinds (only `CTR-P-AQEE` Rev 1 as `.cci` is accepted
  today).

## Try it

Requires `cmake`, `ninja`, a C++20 compiler, and your own legally obtained
decrypted dump (`.cci`). The guest and the app also need the Android NDK and SDK
(`docs/toolchain.md`); without them the gate names those parts as skipped. The Linux build
for the RG DS Plus needs `podman`.

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build

OKARINA_JOBS=4 sh tools/preflight.sh   # fewer compilers at once; default: half the threads (tools/jobs.sh)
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

There are two levels.

**Fast**, before a commit: `sh tools/preflight.sh --fast` builds, runs the guard and runs the
test areas the staged change touches (`tools/test-areas.sh` maps paths to areas). A docs-only
change takes seconds.

**Full**, before a merge: `sh tools/preflight.sh` runs every test area (`tests/run.sh`:
synthetic fixtures and synthetic guest programs, no ROM needed), `tools/guard-repo.sh`, the
app's APK build and the ROM stage (`tests/rom/`). The ROM stage looks for the USA dump in
`romfile/` and is a named skip without it. On the development host the full level takes about
six minutes.

The same files need no second run. The full level covers the fast one, so leave the fast one out
when the full one runs right before or after the commit. After a merge, `git diff --quiet BRANCH main`
tells whether `main` now equals the branch's tip; if it does and the full level passed there, the
merge is checked. If `main` had moved, run the full level again. A release always gets its own run.

The script checks each gate's verdict line as well as its exit code. A check that exits 0
without printing anything once passed here while testing two files that never existed.
`.github/workflows/ci.yml` calls the same script. It does not start for a push or a pull request
that changes Markdown files only, except `docs/hle-services.md`, which a check reads.

A test proves the code does what it did yesterday. It does not prove the game plays well. For
that we measure on the device, and a finding there decides what we work on next.

## The RG DS Plus

The Plus is reached over SSH (`ssh banana`; the host name is `PLUS=` in the scripts).

```bash
sh tools/linux/build.sh --image    # once: the arm64 Debian 12 container
sh tools/linux/package.sh          # build/linux-release/Okarina.sh, the one file a player copies

sh tools/linux/play.sh status      # what is installed, the saves, the recordings
sh tools/linux/play.sh install     # copy the package to roms/3ds and start it; press A on the device
sh tools/linux/play.sh save DIR    # keep the device's save, then put DIR's save files in
sh tools/linux/play.sh start NAME  # start the game as the menu does; play; hold home 1.5 s to end
sh tools/linux/play.sh replay build/plus-runs/RUN NAME [--lever 56]   # play a recording again
```

`start` asks BananaOS's menu to start the game, so the run gets the same clock profile and
launcher as a player's. It never stops the menu. While you play it prints one memory line every
10 seconds. When the game ends it copies the recording (`play.input`, the save the run started
from, `guest.log`), the run's log and the memory lines into `build/plus-runs/<time>-NAME/`.
That folder holds game data and stays out of git.

`replay` plays a fetched recording again without anyone at the device, with extra options for
an A/B comparison. It runs in its own folder on the device, so the player's saves and caches
are not touched, and it prints the same summary: the end line, the game's speed and the memory.

For a slowdown or sound dropout at a known point, use
[short replays from a savestate](architecture/09-performance.md#short-replays-from-a-savestate)
by default. [Save the approach once](savestate.md#replaying-recorded-input-from-a-savestate-on-the-plus)
and replay the same critical frames for each change.

The acceptance runs (`docs/architecture/09-performance.md`, "The ship gate on the RG DS Plus")
are replays too. They measure the version that is installed and install nothing:

```bash
sh tools/linux/accept.sh rate --room 21     # P1: 12 replays, about an hour
sh tools/linux/accept.sh first --room 21    # P5: a first start with empty shader caches
sh tools/linux/accept.sh heat --room 21     # P2, P3, P7: about 26 minutes; run it once on the
                                            # charger and once on battery
sh tools/linux/play.sh start accept-played  # P6: the maintainer plays for about 20 minutes
sh tools/linux/accept.sh report --played ok # P1 to P7; --played keeps the player's word on P6
sh tools/linux/accept.sh report             # the same, later
```

`--room` is the room's temperature in °C; leave it out when nobody read it. The runs are kept in
`build/plus-runs/accept/<time>-<kind>/`, with the conditions in `conditions.txt`. `first` saves
pictures of the panels there; look at them and write `yes` or `no` into `text-seen.txt`. From
another worktree, set `PLAY_OUT` to the folder that holds the recordings.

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
| `docs/architecture/` | the technical reference: how the 3DS, the two handhelds and the port work, and how we know it |
| `docs/architecture/10-method.md` | the rules: clean room, no game data in git, stop by name instead of guessing |
| `docs/guest-process.md` | the 32-bit process that runs the game: loader, rewriting, memory map, threads |
| `docs/hle-services.md` | what the game sends each kernel call and service; status: `python3 tools/hle-status.py` |
| `docs/pica-capture.md` | the recording of a run's PICA200 commands that `pica-replay` renders |
| `docs/savestate.md` | savestates: what is written, how a state is loaded |
| `docs/builder.md` | the APK builder and the import on the device |
| `docs/device-rgds.md` | measured hardware facts of the RG DS: RK3568, Mali-G52, two independent 640×480 displays |
| `docs/rom-layout.md` | verified `.cci` offsets, ExeFS/RomFS/FST structure |
| `docs/toolchain.md` | what a host needs and how each tool must be invoked |

Older text and code comments name `ROADMAP.md`, review files and round numbers.
Those belonged to an earlier way of working and are not in this repository. We fix such a
reference when we touch the file it is in.

## Target hardware

Anbernic RG DS (`rk3568_u`, Android 14): RK3568 4×Cortex-A55, Mali-G52 2EE,
GLES 3.2, 2.9 GiB RAM, and two 640×480@60 Hz panels exposed as separate Android
displays. By default the top screen is rendered at 2x with the game's view widened to
fill its 640×480 panel (letterboxed 400×240 → 1.6×, 640×384, by a setting); the bottom
screen is 320×240 → 2.0× (640×480, fullscreen, and it is the touch surface).

Anbernic RG DDS (`pineapple`, Android 16): Snapdragon SG6275P with 8 cores, Adreno 22, GLES 3.2,
7.2 GiB RAM, a 1200×720 upper and a 960×720 lower panel at 60 Hz. Both screens are drawn at 3x and
fill their panels (`docs/architecture/03-rg-ds.md`, "The RG DDS").

Anbernic RG DS Plus (BananaOS 0.7.0, kernel 7.2.7, read on 2026-12-13): the same RK3568, Mesa
25.0.7 Panfrost with GLES 3.1, 981 MB RAM without swap, and two 1024×768@60 Hz panels. The
game's pictures are scaled up to the panels by factors that are not whole numbers (1.28 and
1.6). The port reads no motion sensor there yet.

## Legal

This repository ships **tooling only**. It contains no ROM, no extracted assets,
and no recompiled or decompiled game code — those are derivative works and stay
outside version control. You must supply your own copy of the game: the builder
packages it into an APK for your own use, or the shell APK imports it on the device;
neither starts the game without it. Not affiliated with or endorsed by Nintendo.

## Licence

GPL-3.0-or-later, see [LICENSE](../LICENSE). The game itself is not part of this repository.
