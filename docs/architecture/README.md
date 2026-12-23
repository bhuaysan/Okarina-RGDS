# How the port works

This folder is the technical reference of Okarina RGDS. It tells you how the Nintendo 3DS works,
how the Anbernic RG DS works, and how the port runs the game code of *Ocarina of Time 3D* on the
RG DS. It also tells you how we found these facts.

Read the chapters in order if you are new to the project. Use them as a reference after that.
Each chapter ends with a list of its sources in this repository. The terms have one meaning only;
[glossary.md](glossary.md) gives each meaning.

## Chapters

| Chapter | What it tells you |
| --- | --- |
| [01 Overview](01-overview.md) | What the port is, what runs natively and what is rebuilt, and how it is different from an emulator. |
| [02 The 3DS](02-3ds-hardware.md) | The parts of the 3DS that the game uses: CPU, memory, kernel, services, PICA200, DSP, screens and the ROM container. |
| [03 The RG DS](03-rg-ds.md) | The device: CPU, GPU, the two panels, the Android system and the conditions that make native execution possible. Also how the RG DDS differs. |
| [04 Native execution](04-native-execution.md) | How the guest process loads the game code, which instructions it rewrites, and how the safety net works. |
| [05 Kernel and services](05-hle-kernel-and-services.md) | How our HLE answers kernel calls and service requests, the thread model and the virtual clock. |
| [06 Graphics](06-graphics.md) | How the renderer converts PICA200 command lists into GLES on the Mali GPU. |
| [07 Sound](07-audio.md) | How the DSP work is done and how the sound gets to the speaker. |
| [08 Boundary and app](08-boundary-and-app.md) | The two processes, the boundary, input, savestates, and how a player gets the game onto the device. |
| [09 Performance](09-performance.md) | What "30 fps" means here, where the time goes, and which changes helped and which did not. |
| [10 Method](10-method.md) | The clean room, the oracle, the STOP line, reference frames, tests and measurement rules. |
| [11 Limits and risks](11-limits-and-risks.md) | What the port does differently from a 3DS, and what can break it. |
| [12 Vulkan on a small Linux handheld](12-vulkan.md) | How to build and measure a Vulkan backend, from a synthetic pass to two panels, live audio and pipeline preparation on the RG DS Plus. |

For a standalone case study, see [How a Vulkan renderer got close to 60 FPS](../vulkan-frame-pacing.md).
It follows a missed refresh from the display back to the simulation and shows
how to repeat the measurements in another engine.

## Before you read

- The addresses and Vulkan catalogue measurements in these chapters refer to USA Rev 1.
  See the [game requirements](../../README.md#what-you-need) for supported versions.
- This repository contains no game data. Numbers such as addresses, offsets and counts come from
  measurements on the user's own copy. The chapters show no bytes of the game.
- A measured number carries its date. The measurement log, the spikes, the decision record and
  the oracle notes stay in the project's private working repository. The chapters name them by
  kind and date, for example "measurement log, 2026-12-05", and do not link them.
- The "Sources" list at the end of each chapter names only files of this repository and public
  web pages.
