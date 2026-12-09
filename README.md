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

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).

For developers: [docs/development.md](docs/development.md).
