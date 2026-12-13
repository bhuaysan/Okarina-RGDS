# Okarina RGDS

A native port of *Ocarina of Time 3D* (3DS, `CTR-P-AQEE` Rev 1) to two handhelds: the Anbernic
RG DS (Android) and the RG DS Plus (BananaOS, Linux). The device's CPU runs the game's own
32-bit ARM code. We write the 3DS kernel and services, and a PICA200 to GLES renderer.

The goal is a game a player can install, start and play without trouble: a steady 30 pictures
a second, no crashes, no picture errors, no stutter. The RG DS Plus comes first.

Talk to the maintainer in German. Code, comments, commit messages and docs are English.

## Rules that do not bend

1. **Clean room.** Nobody who writes port code reads emulator source (Citra, Azahar, Panda3DS),
   3DS recompilers, Zelda decompilations, or leaked SDK and PICA documents. Allowed: 3dbrew,
   GBATEK, ARM, Khronos, Mesa and Linux documentation, our own ROM, and Azahar as an unchanged
   program whose output we look at. `docs/architecture/10-method.md` has the full rule.
2. **No game data in git.** ROMs (`romfile/`), saves (`savefiles/`), anything extracted, and all
   of `build/` stay out. `sh tools/guard-repo.sh` checks it. The signing key (`*.pem`) too.
3. **Stop by name, never guess.** What the port does not implement ends the run with a line that
   names it (`pica: STOP ...`). Do not paper over a STOP with a plausible default.
4. **Commit only when asked**, on a branch, never on `main`.

## Layout

| Path | What it is |
| --- | --- |
| `runtime/guest`, `runtime/hle` | the 32-bit process: loader, kernel calls, services, DSP |
| `runtime/pica` | the PICA200 command processor and its GLES renderer (`replay/`) |
| `runtime/shared/boundary.h` | the shared file between the guest and the app |
| `app/jni` | the 64-bit app's core, shared by Android and Linux |
| `app/linux` | `okarina-linux`: KMS/GBM, ALSA, evdev |
| `tools/linux` | cross-build, package, and `play.sh` for the Plus |
| `romtool`, `builder`, `builder-apk` | ROM import, the APK builder |
| `docs/architecture/` | how it works and how we know; read the chapter before changing its area |

## Build and check

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo && cmake --build build
sh tools/preflight.sh --fast     # before a commit: build, guard, the areas the staged change touches
sh tools/preflight.sh            # before a merge: everything, about 6 minutes
sh tests/run.sh app tools        # single areas: romtool pica docs app builder builder-apk guest boundary tools
```

`docs/toolchain.md` lists what the host needs. The Android SDK and NDK are in
`~/Tools/android-sdk`, not on `PATH`. `tests/builder` fails without PySide6; that is known.

## The RG DS Plus

Reached with `ssh banana`. RK3568, 981 MB RAM, no swap, Mesa Panfrost GLES 3.1, two 1024×768
panels. Memory is the tight resource.

```bash
sh tools/linux/build.sh && sh tools/linux/package.sh   # build/linux-release/Okarina.sh
sh tools/linux/play.sh install                         # unpack it on the device over SSH
sh tools/linux/play.sh status
sh tools/linux/play.sh start NAME                      # the maintainer plays; home key 1.5 s ends
sh tools/linux/play.sh replay build/plus-runs/RUN NAME [okarina-linux options]
```

- Recordings and replays land in `build/plus-runs/`. Three played scenes from 2026-12-13 are
  there: `kokiri`, `hyrule`, `boss`. A replay needs nobody at the device.
- Never stop BananaOS's menu or any process we did not start. `play.sh` starts the game by
  writing its path into `/run/banana/launch`, which the menu reads.
- Experiments run in `/data/okarina/replay/<tag>/`. The player's folder `/data/okarina/<build>/`
  (saves, caches) is not for experiments. Keep a save before replacing it: `play.sh save`.
- A played run needs the maintainer at the device. Say so before you start one.

The RG DS is reached with `~/Tools/android-sdk/platform-tools/adb`.

## How we work

- A finding on the device decides the next step. Reproduce it with a replay, change one thing,
  replay again, and report both numbers.
- A comment that states a number says where it was measured. A choice that rests on a guess is
  marked `ASSUMPTION:` with what would prove it wrong.
- Tests keep yesterday's behaviour. They do not show that the game plays well; the device does.
- Small commits that say what changed and why. No round numbers, no new process files.
- Older text names `ROADMAP.md`, `AGENTS.md`, review files and round numbers. They are not in
  this repository. Fix such a reference when you touch its file, not in a sweep.

## Open points (2026-12-13)

1. The Plus shows 26 to 28 pictures a second in the boss fight and on Hyrule Field. About one
   picture in ten comes a refresh late; the verdict tool names the app's swap.
2. A first start with empty shader caches waits about 50 seconds behind the progress text
   (26.8 s of links, 23.0 s for the two vertex programs), then plays without a freeze. That is
   a replay's result; the maintainer has not played a first start on the device yet.
3. The Linux build is a developer build: a renderer STOP ends the game.
4. The pictures are scaled to the Plus's panels by 1.28 and 1.6. `--native 1` renders at the
   panels' size and is not judged yet.
5. The Plus has no motion sensor, so there is no aiming by motion on it. Measured on the device
   on 2026-12-14: no chip answers on I2C buses 0, 2 and 5, and none on the free I2C-capable
   pins (GPIO1_A0/A1, GPIO2_B1/B2, GPIO0_B5/B6), which carry no pull-ups either. The RG DS
   has its sensor on bus 2 at 0x68.
6. The RG DS needs a check that it still behaves as before.
