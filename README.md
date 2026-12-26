<p align="center">
  <img src="docs/images/logo.png" alt="Okarina RGDS" width="640">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/devices-RG%20DS%20%C2%B7%20RG%20DS%20Plus%20%C2%B7%20RG%20DDS-8b8ed8?style=flat-square" alt="Devices: Anbernic RG DS, RG DS Plus, RG DDS">
  <img src="https://img.shields.io/badge/status-pre--release-a5a7ae?style=flat-square" alt="Status: pre-release">
  <img src="https://img.shields.io/badge/frame%20rate-30%20%2F%2060%20fps-8b8ed8?style=flat-square" alt="Frame rate: 30 or 60 fps">
  <img src="https://img.shields.io/badge/game%20data-none%20included-a5a7ae?style=flat-square" alt="Game data: none included">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0--or--later-8b8ed8?style=flat-square" alt="License: GPL-3.0-or-later"></a>
</p>

A native port of *The Legend of Zelda: Ocarina of Time 3D* for the Anbernic RG DS, RG DS Plus and RG DDS.

The game code runs directly on the device. It is not an emulator. This project contains no game data.

## Status

Pre-release. The game runs on the RG DS, the RG DS Plus and the RG DDS with picture, sound and saves. Nobody has played it from start to end on this port yet, so some places and effects are not tested.

If the game uses a graphics effect that the port does not have yet, the port leaves that effect out and shows a short note. The game continues.

## Frame rate and resolution

| Handheld | Download | Resolution | Default frame rate |
| --- | --- | --- | --- |
| RG DS | Okarina.apk | 2× | 30 FPS |
| RG DDS | Okarina.apk | 2× | Up to 60 FPS |
| RG DS Plus | Okarina.sh for BananaOS | 2× | 30 FPS |

With v0.0.4, all three regions support interpolation. Choose **Pictures a second** in the in-game menu to switch between 30 and 60 FPS. The top screen can show an extra frame between game updates. The game still runs at its original speed. On RG DS Plus, adaptive interpolation skips extra frames to protect audio playback. For steadier pacing in demanding scenes, choose 30 FPS. The v0.0.3 release supports 60 FPS only with US Rev 1.

## Features

- Both screens. The bottom screen is a touch screen.
- The top screen uses the full panel. On the RG DS and the RG DS Plus the view is widened to 4:3; the RG DDS's top panel has the 3DS screen's own shape.
- Aim by motion (gyro) on the RG DS and the RG DDS. The RG DS Plus has no motion sensor.
- Item slots I and II on L2 and R2, and the Iron and Hover Boots on the D-pad. You can change these buttons in the in-game menu.
- Save states. A state loads only on the kind of device that saved it: the RG DS and the RG DDS cannot load each other's.
- On Android, saves and save states are in the `Okarina-RGDS` folder. They stay when you remove the game. On the RG DS Plus, saves are in `/data/okarina`.

## What you need

- An Anbernic RG DS or RG DDS with its Android, or an RG DS Plus with BananaOS. Other devices are not supported.
- Your own copy of the game, decrypted, as a `.cci` or `.3ds` file: the US version (Rev 1), the European version or the Japanese version. Make this file from your own game card with your own 3DS.
- On Android, allow 1.5 GB for the import. On RG DS Plus, leave 256 MiB free after copying both files for setup and initial caches.

`.cia` and `.cxi` files are not accepted. The game uses the language of your device if your version has it: English, French or Spanish in the US version; English, French, German, Italian or Spanish in the European version. If your version does not have it, the game is in English. The Japanese version is always in Japanese. Choose **Game language** in the in-game menu and restart to apply a change. On the RG DS Plus the game is in English until you choose another language there.

## Install

### RG DS and RG DDS

1. Download [Okarina.apk](https://github.com/bhuaysan/Okarina-RGDS/releases) on the handheld. Open the APK and confirm the installation. If Android asks, allow installation from the app that opened the file.
2. Open **Okarina**, grant **All files access** and return to the app. If a writable SD card is available on first launch, use **L/R** to choose internal storage or the card and **A** to confirm. Without a card, Okarina uses internal storage. It creates `Okarina-RGDS` there automatically.
3. Copy your decrypted `.cci` or `.3ds` directly into that folder. If the launcher was waiting for a ROM, it searches again when you return from the file manager. If you copied the file over USB while the launcher stayed open, press **A** or tap **Search again**.
4. If you have several games, use **L/R** to select one. Press **A** or tap **Install & Play**. Keep the handheld on while Okarina checks and imports your file.
5. After installation, press **A** to keep the original ROM and play. To free the space shown, choose **X / Delete ROM...** and confirm with **Y / Delete and play**. This permanently deletes the original file. Keep a backup for reinstalling. The first start can take several minutes while Okarina prepares graphics.

Press **X** to change the launcher language. On later starts, press **SELECT** within two seconds to pause automatic play.

The storage picker shows free space on the device and card. Press **Y** there to refresh. After copying the ROM, leave **510 MB free internally** for an internal install, or **500 MB on the SD card and 10 MB internally** for a card install. Allow additional space for graphics caches and saves.

Press **Y** in the launcher to change storage. Each location has its own game installation, saves and save states. Switching leaves the previous installation in place. To install on a new volume, copy the ROM into its `Okarina-RGDS` folder and run **Install & Play** there. To carry over progress, close Okarina and copy `Okarina-RGDS/saves` and `Okarina-RGDS/states` to the new volume, backing up any existing saves first.

With SD storage, Okarina writes the large game data directly to its app folder on the card. The executable, settings and graphics caches stay on the device. Keep the card inserted during installation and play. If the card is missing at startup, reinsert it and press **Y** to refresh the list or choose another location.

If Okarina cannot identify the original file reliably, it skips the deletion prompt and keeps the file. Uninstalling the app removes the installation. Saves and save states stay in the shared `Okarina-RGDS` folder.

US Rev 1 uses Vulkan at 2× and at 3× on RG DDS. Other regions use GLES. To load a Vulkan save state, use Vulkan at the same resolution again.

### RG DS Plus

1. Download `Okarina.sh` from the Releases page on your computer.
2. Copy it and your decrypted `.cci` or `.3ds` game file to `roms/3ds` on the handheld's card. Leave both files there.
3. On the handheld, open **Nintendo 3DS → Okarina**. Press **A** for **Install & Play**. Keep the handheld on while it checks your file and prepares graphics. The game starts automatically.

| Check the file on the top screen | Press A on the handheld | Wait for verification |
| --- | --- | --- |
| ![Detected game and region](site/images/plus-top.png) | ![Install and Play, language and back controls](site/images/plus-bottom.png) | ![Game verification progress](site/images/plus-check.png) |

These screens were rendered on the host with a test file. If you have multiple compatible files, use **L/R** to choose. **X** switches the launcher between English, German, French, Spanish and Italian. The in-game menu controls the game language separately.

Next time, open **Okarina** again. Your last game starts after two seconds. Press **A** to skip the wait, **SELECT** to pause automatic start or **B** to return to the shelf.

At the default resolution the US version uses Vulkan. Other regions and custom resolutions use GLES. Vulkan can load older GLES save states. To load a state saved with Vulkan, use the default resolution and Vulkan again. On the first Vulkan start, allow several minutes for the handheld to prepare graphics from your game. Later starts reuse the shader cache. An effect outside the prepared set can still pause the game briefly.

Hold the home key for 1.5 seconds to go back to the menu. Save in the game first.

To update, replace `Okarina.sh` and open **Okarina**. Check the version change and press **A**.
To uninstall, open **Okarina**, press **Y** before automatic start and confirm with **A**. Then delete `Okarina.sh` from the card. Both operations keep your saves in `/data/okarina`. Older installations may still show separate game entries until the next reboot after uninstalling.

## Controls

The buttons, the stick and the touch screen work as on the 3DS. The port adds these functions:

| Buttons | Function |
| --- | --- |
| L2 | Use item slot I |
| R2 | Use item slot II |
| D-pad left | Put on the Iron Boots. Press again to take them off |
| D-pad right | Put on the Hover Boots. Press again to take them off |
| L3 + R3 | Save a state |
| SELECT + L3 + R3 (hold SELECT first) | Load the state |
| R3 | Show or hide the frame counter |

L3 and R3 are the stick clicks. These two button combinations use one save state. A new one replaces the old one. The in-game menu has four more slots and shows a picture of each on the top screen. While a state is being written, one more save or load can wait. The game shows a busy message if you ask again. Quitting finishes the current write and cancels the waiting request. If a save was interrupted while replacing a state, you can still load the previous state from the menu or with the stick clicks. You can use the menu with the buttons or by touch. If you press a menu button while touching a row, the button takes over. Lift your finger and tap again to use touch.

If you open the menu while touching the lower screen or holding L2 or R2, the game releases that touch. After resuming, lift your finger or release the trigger before using it again.

The game checks both parts of a state before loading it. If either part is incomplete or they come from different frames, the game tells you and you can keep playing. Loading a state keeps your current in-game saves. If a file was open when you saved the state, the game can load that state only if the file still exists and is at least as large as it was then.

When you quit, the game waits up to 30 seconds for an in-game save or a save state to finish. Leave the device on until the game closes. If you see an in-game save warning, check your progress the next time you start.

The game goes on while a state is saved. Leave the device on until the bottom screen says "Saved". On the RG DS Plus that takes a few seconds, because its memory card is slow.

To change L2, R2 and the D-pad, open the in-game menu with the key that has Anbernic's mark and select **Controls**. L2 and R2 can also open the Ocarina or the View. The boots on the D-pad work in the US version only, and only when Link is an adult and has the boots.

## Settings

Press the **Anbernic key** during play to change controls, game language or frame rate and to save or load states. **R3** toggles the frame counter.

On Android, Okarina starts at 2× with motion aiming enabled. The RG DS uses 4:3 and the RG DDS keeps its 5:3 panel shape. Use left or right on **Top screen size** to choose a resolution and screen shape. Restart the game to apply the change. **Game language** is independent of the launcher language.

## Problems

Open an issue. Tell us where in the game the problem occurred and what you did.

## Legal

This project contains no game data and no Nintendo code. You must use a copy of the game that you own.

Not affiliated with or endorsed by Nintendo.

## For developers: build with the CLI

You can build the game APK on a Linux computer. Then you install it with `adb`.

### What you need

- `cmake`, `ninja` and a C++20 compiler.
- Python 3.11 or newer, with the package `cryptography`.
- The Android SDK and NDK. See [docs/toolchain.md](docs/toolchain.md).
- `adb`, and USB debugging on the RG DS or RG DDS.
- Your game file, as given in [What you need](#what-you-need).

### Steps

1. Build the tools:

   ```bash
   cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
   cmake --build build
   ```

2. Build the template APK. The template contains no game data:

   ```bash
   sh app/build.sh --template build/template
   ```

3. Build the game APK. The builder does a check of your game file first:

   ```bash
   python3 builder/oot3d-builder build --rom game.cci --out okarina.apk
   ```

4. The CLI keeps its own signing key on your computer (by default in
   `~/.config/oot3d-builder/`). Keep it for updates. If the installed game was
   signed with another key, back up
   `Okarina-RGDS` and [uninstall the game](docs/development.md#signing-key) first.
   Leave the shared folder in place for your saves and save states.

   Install the game APK on the handheld:

   ```bash
   adb install -r okarina.apk
   ```

Vulkan builds its own caches on the device. For GLES, shader preparation on the RG DS
takes about 20 seconds. The game builds the rest while you play and keeps it for
later starts. You can take the GLES cache to a later installation
on an RG DS with the same graphics driver. Get it from the device with `sh tools/shader-cache.sh pull`. Then build the APK with `--shader-cache build/shader-cache`.

The options of the `build` command and the signing key: [docs/development.md](docs/development.md#build-the-game-apk-with-the-cli).

### Tests

Run the full test gate before you send a change:

```bash
sh tools/preflight.sh
```

More information: [docs/development.md](docs/development.md). How the port works, from the 3DS hardware to the renderer: [docs/architecture/](docs/architecture/README.md).

For developers porting a renderer to another device, [Vulkan on a small Linux handheld](docs/architecture/12-vulkan.md)
explains how the experimental Plus backend shares images, prepares pipelines and measures frame pacing and audio.

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).

Open Okarina.apk, the builder APK or the game template as a ZIP and look in
`assets/licenses/` for `LICENSE` and `THIRD-PARTY.txt`. On the Plus both files
are in `/data/okarina/` after installation.

- [Android runtime notices](licenses/Android.txt) apply to the template, the
  builder (including its embedded template) and the Plus guest. Packaging
  copies the NDK's `sysroot/NOTICE` and LLVM `NOTICE` from
  `toolchains/llvm/prebuilt/linux-x86_64/`. Keep the build NDK available
  when packaging prebuilt programs with `tools/linux/package.sh --bin`.
- The Plus also includes [GCC runtime notices](licenses/Plus.txt) and the
  [runtime library exception](licenses/GCC-exception.txt). BananaOS provides
  glibc, EGL, GLES, GBM, DRM and ALSA dynamically. Android provides its
  platform APIs. Neither package ships these system libraries.

For the matching build scripts and sources, follow the source link next
to the download or check out the release tag. Only the game-free Android launcher
and Plus installer are release downloads. Keep locally generated game APKs
private.
