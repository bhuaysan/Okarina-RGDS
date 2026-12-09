<p align="center">
  <img src="docs/images/logo.png" alt="Okarina RGDS" width="640">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/device-Anbernic%20RG%20DS-8b8ed8?style=flat-square" alt="Device: Anbernic RG DS">
  <img src="https://img.shields.io/badge/status-pre--release-a5a7ae?style=flat-square" alt="Status: pre-release">
  <img src="https://img.shields.io/badge/frame%20rate-30%20fps-8b8ed8?style=flat-square" alt="Frame rate: 30 fps">
  <img src="https://img.shields.io/badge/game%20data-none%20included-a5a7ae?style=flat-square" alt="Game data: none included">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0--or--later-8b8ed8?style=flat-square" alt="License: GPL-3.0-or-later"></a>
</p>

A native port of *The Legend of Zelda: Ocarina of Time 3D* for the Anbernic RG DS.

The game code runs directly on the device. It is not an emulator. This project contains no game data.

## Features

- Both screens. The bottom screen is a touch screen.
- 30 fps.
- 2× resolution.
- The top screen uses the full panel.
- Save states.

## What you need

- An Anbernic RG DS. Other devices are not supported.
- Your own copy of the game: the US version (Rev 1), decrypted, as a `.cci` or `.3ds` file.
- 1.5 GB of free storage.

## Install

1. Download the builder APK from the Releases page.
2. Install the builder on the RG DS.
3. Make a folder with the name `OoT3D-Native` in the device storage.
4. Copy your game file into this folder.
5. Open the builder. Tap **Build and install**.
6. Confirm the install. The game is now an app.

You can remove the builder after the install.

To change a setting, build again. The game installs as an update. Your saves stay.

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
- `adb`, and USB debugging on the RG DS.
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

3. Optional: do a check of your game file:

   ```bash
   ./build/romtool verif game.cci
   ```

4. Build the game APK:

   ```bash
   python3 builder/oot3d-builder build --rom game.cci --out okarina.apk
   ```

5. Install the game APK on the RG DS:

   ```bash
   adb install -r okarina.apk
   ```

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

A game that the builder APK on the device installed has a different key. Remove that game before you install your own build. Your saves stay.

### Tests

Run the full test gate before you send a change:

```bash
sh tools/preflight.sh
```

More information: [docs/development.md](docs/development.md).

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).
