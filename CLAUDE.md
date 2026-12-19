# Okarina RGDS

A native port of *Ocarina of Time 3D* (3DS) to three Anbernic handhelds: the RG DS and the RG DDS
(Android) and the RG DS Plus (BananaOS, Linux). The CPU of the RG DS and the Plus runs the game's
own 32-bit ARM code; the RG DDS has no 32-bit CPU state, so our translator turns that code into
64-bit code there. We write the 3DS kernel and services, and a PICA200 to GLES renderer.

We work with the USA version, `CTR-P-AQEE` Rev 1. The builder takes the European and the Japanese
one too, but the picture in between and the boots on the d-pad work in the USA version only: their
game addresses are not looked up for the others (`runtime/guest/title.cpp`).

The goal is a game a player can install, start and play without trouble: a steady 30 pictures
a second (60 by default on the RG DDS, with a picture in between), no crashes, no picture errors,
no stutter. The RG DS Plus comes first.

Talk to the maintainer in German. Code, comments, commit messages and docs are English.

## Rules that do not bend

1. **Clean room.** Nobody who writes port code reads emulator source (Citra, Azahar, Panda3DS),
   3DS recompilers, Zelda decompilations, or leaked SDK and PICA documents. Allowed: 3dbrew,
   GBATEK, ARM, Khronos, Mesa and Linux documentation, our own ROM, and Azahar as an unchanged
   program whose output we look at. `docs/architecture/10-method.md` has the full rule.
2. **No game data in git.** ROMs (`romfile/`), saves (`savefiles/`), anything extracted, and all
   of `build/` stay out. `sh tools/guard-repo.sh` checks it. The signing key (`*.pem`) too.
3. **Stop by name, never guess.** What the port does not implement gives a line that names it
   (`guest: STOP ...`, `pica: STOP ...`). Do not paper over a STOP with a plausible default. A guest
   STOP ends the run. A draw the renderer cannot make ends it only in the developer's tools and app:
   `okarina-linux` and the release APK leave the draw out and play on. So `END ok` does not prove a
   run without one: search its log for `pica: STOP`.
4. **Commit only when asked**, on a branch, never on `main`.

## Layout

| Path | What it is |
| --- | --- |
| `runtime/guest`, `runtime/hle` | the 32-bit process: loader, kernel calls, services, DSP |
| `runtime/guest64` | the translator of the 64-bit guest, for devices without a 32-bit CPU state (RG DDS) |
| `runtime/pica` | the PICA200 command processor and its GLES renderer (`replay/`) |
| `runtime/shared/boundary.h` | the shared file between the guest and the app |
| `app/jni` | the 64-bit app's core, shared by Android and Linux |
| `app/linux` | `okarina-linux`: KMS/GBM, ALSA, evdev |
| `tools/linux` | cross-build, package, and `play.sh` for the Plus |
| `romtool`, `builder`, `builder-apk` | ROM import, the APK builder |
| `site` | the download page; `.github/workflows/pages.yml` publishes it with each release |
| `docs/architecture/` | how it works and how we know; read the chapter before changing its area |

## Build and check

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo && cmake --build build
sh tools/preflight.sh --fast     # before a commit: build, guard, the areas the staged change touches
sh tools/preflight.sh            # before a merge: everything, about 6 minutes
sh tests/run.sh app tools        # single areas: romtool pica docs app builder builder-apk guest guest64 boundary tools
```

A change to documentation only (for example one `.md` file) needs no preflight, neither `--fast`
nor the full one, before a commit or a merge. As soon as code, a test, a script or a build file
changes too, the lines above hold.

No state of the files needs the same check twice:
- The full stage covers the fast one. When it runs right before or after the commit anyway, as on a
  branch of one commit, skip `--fast`.
- A merge needs no second full run when `git diff --quiet BRANCH main` says that merged `main` equals
  the branch's tip, and the full stage passed on that tip. When `main` had moved, run it again.
- A release always gets a full run of its own.

`docs/toolchain.md` lists what the host needs. The Android SDK and NDK are in
`~/Tools/android-sdk`, not on `PATH`. `tests/builder` needs PySide6.

## The RG DS Plus

Reached with `ssh banana`. RK3568, 981 MB RAM, no swap, Mesa Panfrost GLES 3.1, two 1024×768
panels. Memory is the tight resource.

```bash
sh tools/linux/build.sh && sh tools/linux/package.sh   # build/linux-release/Okarina.sh
sh tools/linux/play.sh install                         # unpack it on the device over SSH
sh tools/linux/play.sh status
sh tools/linux/play.sh start NAME                      # the maintainer plays; home key 1.5 s ends
sh tools/linux/play.sh replay build/plus-runs/RUN NAME [okarina-linux options]
python3 tools/boss.py                                  # a window: pick a boss, fight it on the Plus
sh tools/linux/accept.sh rate                          # acceptance P1: 12 replays, about an hour
sh tools/linux/accept.sh report                        # P1 to P7: pass, fail or not measured
```

- Recordings and replays land in `build/plus-runs/`. Three played scenes from 2026-12-13 are
  there: `kokiri`, `hyrule`, `boss`. A replay needs nobody at the device.
- Never stop BananaOS's menu or any process we did not start. `play.sh` starts the game by
  writing its path into `/run/banana/launch`, which the menu reads.
- Experiments run in `/data/okarina/replay/<tag>/`. The player's folder `/data/okarina/<build>/`
  (saves, caches) is not for experiments. Keep a save before replacing it: `play.sh save`.
- A played run needs the maintainer at the device. Say so before you start one.

## The RG DS and the RG DDS

Both are reached with `~/Tools/android-sdk/platform-tools/adb`, each over USB or Wi-Fi.
`docs/architecture/03-rg-ds.md` has their facts and differences.
The maintainer's serials are in `CLAUDE.local.md` in the main checkout, which stays out of git: this
repository is public, so no serial or address goes into a tracked file.

- Over Wi-Fi the serial is `<address>:<port>`. The port changes, so read both from
  `adb mdns services`, then `adb connect <address>:<port>`.
- Both are often attached at once. Name the device in every call: `adb -s <serial>`, or
  `ANDROID_SERIAL=<serial>` before a script. `adb -s <serial> shell getprop ro.product.model` says
  which one it is (`RG DS`, `RG DDS`).

## How we work

- A finding on the device decides the next step. Reproduce it with a replay, change one thing,
  replay again, and report both numbers.
- A comment that states a number says where it was measured. A choice that rests on a guess is
  marked `ASSUMPTION:` with what would prove it wrong.
- Tests keep yesterday's behaviour. They do not show that the game plays well; the device does.
- A change a player sees or does (features, settings, controls, install, devices, a number the
  README quotes) updates `README.md` in the same change.
- Several sessions may work at once, each in its own worktree (`git worktree list`). Leave another
  one's changes alone. From a worktree, set `PLAY_OUT` to the main checkout's `build/plus-runs`.
- Small commits that say what changed and why. No round numbers, no new process files.
- Older text names `ROADMAP.md`, `AGENTS.md`, `docs/perf.md`, `docs/assumptions.md`, review files
  and round numbers. They are not in this repository. Fix such a reference when you touch its file,
  not in a sweep.

## Open points

`docs/open-points.md` lists what is open. Read it before picking the next step, and update it
when a point changes.
