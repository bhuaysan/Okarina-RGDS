# The APK builder (design, ROADMAP item 138, D50)

Status: **planned, nothing built yet** (owner 2026-12-04). This file is the design the four slices of
item 138 are briefed from; each slice updates it with what it actually built.

## Goal

A player with their own decrypted dump of `CTR-P-AQEE` Rev 1 gets a playable APK for the RG DS
without SDK, adb, Java or a terminal: open the builder, pick the dump, choose a few settings, press
"Build APK", copy the file to the device, install it. Linux AppImage first; Mac and Windows follow
from the same code (PyInstaller), a later queue item.

Owner's choices (2026-12-04): Python + Qt (PySide6), `cryptography` for signing; the game data goes
into the APK; the RG DS is the only target device.

## What the builder does

```
dump.cci ─► romtool verif / elf / romfs-range ─► assets/game/code.elf     (deflated; unpacked to files/ on first start)
            settings.properties (from the UI)  ─► assets/game/romfs.bin    (STORED, 4-byte aligned; read in place from base.apk)
            template APK (shell, no game data)  ─► assets/settings.properties
            ─► zip + align ─► APK Signature Scheme v2 with the player's key
```

1. **Check the dump.** `romtool verif` must pass; the title must be `CTR-P-AQEE` Rev 1 (H17); an
   encrypted dump is refused by name, using the check in `docs/rom-layout.md` (exheader hash). The
   builder never touches keys (D7).
2. **Extract.** `romtool elf` gives `code.elf`; `romtool romfs-range` gives the RomFS's offset and
   size, which the builder copies into `romfs.bin` as a stream (never whole in memory, ~470 MB).
3. **Settings.** One schema drives the window, the CLI and `settings.properties`:

   | Setting | Values (default first) | App key |
   |---|---|---|
   | Resolution | 2x, native, 1x | `native` = 2 / 1 / 0 |
   | Top picture on the whole panel | on, off | `lever` bit 8 |
   | HUD at 1:1 | on, off (needs the whole panel) | `lever` bit 16 |
   | Sound | on, off | `audio` |
   | Aim by motion | on, off; sensitivity; inverted | `gyro`, `gyrosens`, `gyroinvert` |
   | Frame counter on R3 | off, on | `counter` |

   Pacing, placement and debug values (`interval`, `skip`, `place`, `profile`, …) are not offered.
   The defaults are D46/D47's.
4. **Assemble.** Copy every entry of the template, add the three assets (`romfs.bin` STORED and
   aligned to 4 bytes through the extra field, as zipalign does). Zip64 is refused, not written:
   v2 wants the end record right after the central directory (slice 2).
5. **Sign.** APK Signature Scheme v2 (minSdk 26, so v2 alone suffices): 1 MiB chunks, SHA-256,
   RSA PKCS#1 v1.5. The source is the public specification on source.android.com, saved to
   `docs/reference/` before code relies on it. On first use the builder makes an RSA-2048 key and a
   self-signed certificate in the user's config directory (`~/.config/oot3d-builder/` on Linux) and
   reuses it, so a new build installs as an update and keeps the saves. The window tells the player
   to back that key up: without it, a new build installs only after an uninstall, which deletes the
   saves.

## What changes in the app

- `app/build.sh --template <out>` builds the release shell: package `dev.oot3dnative.game` (the
  developer build `dev.oot3dnative.app` and the owner's saves in it stay as they are), not
  debuggable, without the synthetic program, unsigned, with its version in `assets/template.json`
  so the builder can refuse a template it does not know.
- `Main.java` takes its defaults from `assets/settings.properties` when present, else from today's
  constants; intent extras still override both, so the device tools and perf runs work unchanged.
- With `assets/game/` present, `Main.java` unpacks `code.elf` once (its checksum kept in `files/`)
  and passes the guest `--romfs <sourceDir>/base.apk:<offset>:<size>` from
  `AssetManager.openFd("game/romfs.bin")` plus the RomFS's own range — the format `--romfs` reads
  today. `app.cpp`'s `plain_name` accepts only names in `files/`; the packaged case gets its own
  checked path (exactly the app's `sourceDir`), never a path taken from the extras.

## Slices

| # | Slice | Done when |
|---|---|---|
| 1 | The app reads packaged data and settings; the template build | an APK built by hand (`zip` + the SDK's `apksigner`) installs on the RG DS fresh and plays into the village without `push-game.sh` or extras, logcat shows the file's `native`/`lever`; one D31 scene, 3 runs, as a `docs/perf.md` row (RomFS from the APK) |
| 2 | Builder core + CLI (`builder/oot3d_builder/`: `rom.py`, `settings.py`, `apk.py`, `sign.py`, `cli.py`) — a seam: the signature is a format only `apksigner` checks; Claims and one falsifier | `oot3d-builder build --rom … --out …` makes an APK from the real dump that `apksigner verify` passes; it plays on the RG DS from a clean install; a second build installs as an update with the save kept. Tests in `tests/builder/` on a synthetic NCSD fixture: alignment, STORED, properties, refusal of an "encrypted" fixture, a wrong digest order fails `apksigner` |
| 3 | The window (`gui.py`, PySide6): dump → check result, settings with one line of help each, output path, build with progress in a worker thread, the own-use and key notes, how to install; optional "Install over USB" when `adb` is found; English and German | the owner builds an APK by the window on his Linux machine and plays it on the RG DS |
| 4 | The AppImage (`tools/package-builder-linux.sh`): romtool (release), the template APK, Python with PySide6 and `cryptography`, `appimagetool`; a `.desktop` entry and an icon of our own; a "For players" section in the README | the AppImage starts on a clean Fedora container (no SDK, Java or Python packages) and builds an APK that `apksigner verify` passes |

## Rules this design keeps

- No game data in the repository, the template or the AppImage (AGENTS.md §1); `*.apk` is already
  ignored, `*.AppImage` joins it in slice 4. Test fixtures stay synthetic.
- The builder accepts only decrypted dumps and handles no keys (D7).
- The built APK is for the player's own use; the window says so and the README repeats it.
- Publishing the AppImage is H17's question and not part of item 138.

## Not in item 138

Mac and Windows packages; other Android devices or one-screen layouts; other regions or revisions
(H17); the savestates' menu (D43).

## Slice 1 built (round 220)

Differs from the design above:

- `app/build.sh --template <out>` writes `<out>/oot3d-template.apk`; its `assets/template.json` is
  `{"template": 1, "package": "dev.oot3dnative.game", "versionCode": 1}` (`template` is the format
  number the builder checks). The release manifest is made from `app/AndroidManifest.xml` by `sed`
  (package, no `debuggable`, the activity by its full class name), not a second file.
- `settings.properties` is checked: a value outside its range, not a whole number, or a key that
  is no setting refuses the start by name on the lower panel (the run does not start). Ranges:
  native 0-2, lever 0-255, audio 0-1, gyro 0-1, gyrosens 1-1000, gyroinvert 0-3, counter 0-1.
  Extras keep their old leniency.
- `code.elf` is unpacked to `files/game-code.elf`; its stamp (`game-code.elf.stamp`) holds the
  package's update time, size and CRC-32, so a new APK or a damaged file unpacks again.
- A packaged run passes the guest no `--frames` (the guest has no limit without it); an extra
  `--ei frames N` still limits it, and `--ei frames 0` on the developer build is now "no limit".
- The hand-built path is `tests/app/hand-build-apk.sh <template> <code.elf> <romfs.bin>
  <settings.properties> <out.apk>` (zip, `zip -0` for `romfs.bin`, zipalign, apksigner with the
  SDK's debug key), tested by `tests/app/check-template.sh` with synthetic data.

## Slice 2 built (round 221)

`builder/oot3d_builder/` (`python3 builder/oot3d-builder build …` in a checkout; `pyproject.toml`
for an install). Differs from or adds to the design above:

- The dump is checked in `rom.py` before romtool runs: NCSD magic, product code `CTR-P-AQEE`,
  the exheader hash (an encrypted dump is named so), the revision as NCSD title version 16
  (ASSUMPTION, read on both Rev 1 cards). Then `romtool verif`, `elf`, `romfs-range`. The RomFS is
  never copied to a file: `romfs.bin` is streamed from the dump's range into the zip.
- Zip64 is refused, not written (v2 wants the end record right after the central directory); the
  game's APK is ~474 MB. STORED entries are 4-aligned, `.so` 4096 (the RG DS's page).
- The key and its self-signed certificate share one file, `signing-key.pem`, in
  `OOT3D_BUILDER_HOME` or the platform's config directory (`~/.config/oot3d-builder/` on Linux);
  it is made once (a hard link, or O_EXCL where there are none) and never replaced, a damaged one
  stops the build.
- The APK is written beside the output and renamed into place only once signed; the output never
  replaces the dump, the template or the key. The same inputs and key give the same bytes.
- Defaults without `--template`/`--romtool`: `build/template/oot3d-template.apk` and
  `build/romtool` of the checkout (romtool on PATH otherwise).
- Settings: `--resolution 2x|native|1x`, `--panel/--no-panel`, `--hud/--no-hud` (the 1:1 HUD
  without the panel is refused), `--sound`, `--gyro`, `--gyro-sens 1-1000`, `--gyro-invert
  none|yaw|pitch|both`, `--counter`; all seven keys are always written.
- Tests: `tests/builder/` (area `builder`, needs the SDK's apksigner and zipalign).

## The launcher icon (round 222)

- The template is format 2: the activity is MAIN/LAUNCHER, the application's icon is
  `res/mipmap-mdpi-v4/ic_launcher.png` (STORED, `aapt2 compile --no-crunch`), a placeholder of our
  own (`builder/oot3d_builder/icon.py`), and `assets/template.json` names it (`"icon"`). The
  developer build `dev.oot3dnative.app` stays without a launcher entry.
- The builder replaces that entry with the dump's own Home Menu icon: ExeFS `icon` (SMDH), the
  large 48x48 RGB565 icon as a PNG (owner 2026-12-05: the APK is built from this dump, so its icon
  may be used; nothing of it is in the repository). A dump without one keeps the placeholder.
- The label stays "OoT3D-Native".
