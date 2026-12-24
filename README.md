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
| RG DS | Android builder APK | 2× | 30 FPS |
| RG DDS | Android builder APK | 3× | Up to 60 FPS |
| RG DS Plus | Okarina.sh for BananaOS | 2× | 30 FPS |

In source builds, all three regions support interpolation. Choose **Pictures a second** in the in-game menu to switch between 30 and 60 FPS. The top screen can show an extra frame between game updates. The game still runs at its original speed. On RG DS Plus, adaptive interpolation skips extra frames to protect audio playback. For steadier pacing in demanding scenes, choose 30 FPS. The v0.0.3 release supports 60 FPS only with US Rev 1.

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
- 1.5 GB of free storage for the build on Android.

`.cia` and `.cxi` files are not accepted. The game uses the language of your device if your version has it: English, French or Spanish in the US version; English, French, German, Italian or Spanish in the European version. If your version does not have it, the game is in English. The Japanese version is always in Japanese. The builder can set a fixed language instead, and "Game language" in the in-game menu changes it on either handheld; a change takes effect the next time the game starts. On the RG DS Plus the game is in English until you choose another language there.

## Install

> **Updating from Android builder v0.0.1 or v0.0.2?** Back up the entire `Okarina-RGDS` folder first. Follow the [one-time reinstall instructions](#upgrading-from-builder-v001-or-v002) before removing the old builder.

### RG DS and RG DDS

1. Download the builder APK from the Releases page.
2. Install the builder on the handheld.
3. Make a folder with the name `Okarina-RGDS` in the device storage.
4. Copy your game file into this folder.
5. Open the builder and grant **All files access**. If it finds several game files, choose one.
6. Tap **Build and install**. Allow **Install unknown apps** for the builder when Android asks.
7. Confirm the installation. Tap **Play** or launch **Okarina RGDS** from the app list.

The US Rev 1 game uses Vulkan at the default resolution (2× on RG DS, 3× on RG DDS).
Allow a few minutes on first start for graphics preparation. Later starts reuse the
cache. Other regions, 1× and the RG DS panel resolution use GLES. To load a Vulkan
save state, use Vulkan at the same resolution again.

Keep the builder and your game file for [Game settings](#settings) and updates.
The builder stores your game's signing key in its private app data. With that key,
**Rebuild with these settings** updates the installed game in place.

If you uninstall the builder or clear its data, the game still runs and its in-game
menu still works. You lose the signing key. Reinstalling the builder restores access
to **Game settings** with your game file, but the next build uses a new key.
Android then requires a one-time reinstall of the game. You can cancel and keep playing
the installed version.

Before choosing **Reinstall**, back up the entire `Okarina-RGDS` folder and leave it in
place. Your saves and save states stay in that shared folder. Reinstalling the game
resets its private settings.

#### Upgrading from builder v0.0.1 or v0.0.2

Builder v0.0.3 uses a new signing key. Android requires a **one-time reinstall**
of the builder when moving from either older version. If you only want to play,
you can keep the installed game and builder.

1. Back up the entire `Okarina-RGDS` folder, including your saves and save states.
   Make sure you still have your game file.
2. Uninstall the old **builder**. Leave the game installed. Removing the builder
   deletes the separate key it used to sign your game.
3. Install the new builder and grant the permissions again when prompted.
4. When you next build the game, the new builder uses a new game key. Android
   requires reinstalling the game too. Confirm the replacement only after checking
   your backup. Keep the shared `Okarina-RGDS` folder in place.

From v0.0.3 onward, install builder updates over the existing version. Keep its
app data so it can use the same game key for future updates.

### RG DS Plus

1. Download `Okarina.sh` from the Releases page.
2. On a computer, copy `Okarina.sh` and your game file into the folder `roms/3ds` on the handheld's card.
3. On the handheld, open the "Nintendo 3DS" shelf, start "Okarina" and press A when it says it is installed. The menu restarts.
4. Start your game from the "Nintendo 3DS" shelf. The first start checks the whole file.

At the default resolution the US version uses Vulkan. Other regions and custom resolutions use GLES. Vulkan can load older GLES save states. To load a state saved with Vulkan, use the default resolution and Vulkan again. On the first Vulkan start, allow several minutes for the handheld to prepare graphics from your game. Later starts reuse the shader cache. An effect outside the prepared set can still pause the game briefly.

Hold the home key for 1.5 seconds to go back to the menu. Save in the game first.

To update, copy the newer `Okarina.sh` over the old one and start "Okarina" again. Your saves stay. To uninstall, start "Okarina" and press Y; your saves stay in `/data/okarina`.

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

On the RG DS and RG DDS, the game has one app-list entry, **Okarina RGDS**.
Open **Game settings** from the builder in either of these ways.

- Just after installation, tap **Game settings** on the screen with **Play**.
- Later, open the builder with your game file in `Okarina-RGDS`. Choose the file
  if asked. Tap **Game settings** on the screen with **Rebuild with these settings**.

Tap **Done** when finished. Changes take effect the next time you start the game.
You can change the following without rebuilding.

- Resolution. The RG DS has 2×, the panel's size and the 3DS size; the RG DDS has 3×, which is its panels' size, and the 3DS size.
- Top screen, on the RG DS only: full panel (4:3), or the 3DS shape. The RG DDS's top panel has the 3DS shape (5:3).
- Aim by motion: on or off, sensitivity, direction.
- Frame counter at start.
- Game language.

Use **Build settings** to choose defaults for the next APK you build.

Even without the builder, press the key with Anbernic's mark during play to change
controls, game language or frame rate and to save or load states. R3 toggles the
frame counter.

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
   signed with another key, including the Android builder's, back up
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

Open the builder APK or the game template as a ZIP and look in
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
to the download or check out the release tag. Only the game-free builder
and Plus installer are release downloads. Keep locally generated game APKs
private.
