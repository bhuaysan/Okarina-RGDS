# The APK builder (design, ROADMAP item 138, D50)

Status: **slices 1 to 3 built** (rounds 220, 221, 224), then **frozen** by the owner (2026-12-05): on the
PC only the command line is offered (`oot3d-builder build`, `shell`); the window stays in the tree,
unoffered, and the AppImage (slice 4) is not pursued. This file is the design the slices of item 138
were briefed from; each slice updated it with what it actually built (the "built" sections below).

## Goal

As designed, and what the frozen window and AppImage were for (today the way without a terminal is
the import on the device, D51, and the builder is run as `oot3d-builder build --rom <rom> --out <apk>`):
a player with their own decrypted ROM (US Rev 1, Europe or Japan, `.3ds` or `.cci`) gets a playable APK for the RG DS
without SDK, adb, Java or a terminal: open the builder, pick the ROM, choose a few settings, press
"Build APK", copy the file to the device, install it. Linux AppImage first; Mac and Windows follow
from the same code (PyInstaller), a later queue item.

Owner's choices (2026-12-04): Python + Qt (PySide6), `cryptography` for signing; the game data goes
into the APK; the RG DS was the only target device then. The same APK runs on the RG DDS since
2026-12-17 (`docs/architecture/04-native-execution.md`, "The 64-bit guest").

## What the builder does

```
rom.cci  ─► romtool verif / elf / romfs-range ─► assets/game/code.elf     (deflated; unpacked to files/ on first start)
            settings.properties (from the UI)  ─► assets/game/romfs.bin    (STORED, 4-byte aligned; read in place from base.apk)
            template APK (shell, no game data)  ─► assets/settings.properties
            ─► zip + align ─► APK Signature Scheme v2 with the player's key
```

1. **Check the ROM.** `romtool verif` must pass; the product code must be `CTR-P-AQEE` (US), `CTR-P-AQEP` (Europe) or `CTR-P-AQEJ` (Japan) and the
   build one of the known three (D52, D62); a `.cia` or `.cxi` is refused by name; an
   encrypted ROM is refused by name, using the check in `docs/rom-layout.md` (exheader hash). The
   builder never touches keys (D7).
2. **Extract.** `romtool elf` gives `code.elf`; `romtool romfs-range` gives the RomFS's offset and
   size, which the builder copies into `romfs.bin` as a stream (never whole in memory, ~470 MB).
3. **Settings.** One schema drives the window, the CLI and `settings.properties`:

   | Setting | Values (default first) | App key |
   |---|---|---|
   | Resolution | 2x, native, 1x (the window says 2x/3x, Panel, 3DS) | `native` = 2 / 1 / 0 |
   | 4:3 aspect ratio (the top picture on the whole panel, the HUD at 1:1 with it) | on, off | `lever` 24 / 0 |
   | Aim by motion | on, off; sensitivity; inverted | `gyro`, `gyrosens`, `gyroinvert` |
   | Frame counter on R3 | off, on | `counter` |
   | Game language (if the version has it, else English) | the device's, English, French, German, Italian, Spanish | `lang` = 0 / 1-5 (cfg:u's byte) |

   `native` 2 and `lever` 24 mean the device's default to the app (`Settings.java`, `forStart`): 2x
   with 4:3 on the RG DS, 3x in the 3DS's shape on the RG DDS, whose top panel is 5:3. So 2x and 4:3
   cannot be had on the RG DDS by a setting; Panel is 3x there too, and 3DS is 1x.

   The window does not know the device the APK is for, so its words name both. The settings screen
   runs on the device and knows it by its panels (`Settings.rgDds`): on the RG DDS it offers 3x and
   3DS, and no 4:3, which would change nothing there. The values behind the choices are the same on
   both devices, and a `native` 1 or a `lever` the file has stays as it is until the player changes it.

   Pacing, placement and debug values (`interval`, `skip`, `place`, `profile`, …) are not offered.
   The defaults are D46/D47's.

   The HUD at 1:1 is no setting of its own (owner 2026-12-05): with 4:3 it is always on, without
   4:3 it cannot be. The window and the CLI offer one switch, "4:3 aspect ratio", which writes
   `lever` 24 (on) or 0 (off). Sound is no setting either (owner 2026-12-05: there is no reason
   to play without it): the builder always writes `audio` 1. Each setting in the window has one
   short line of help under its name. Aim by motion shows, while on, a sub-row with Sensitivity
   (a slider of 10-300 % in steps of 5, owner 2026-12-05; the CLI keeps 1-1000) and Invert (none,
   left/right, up/down, both). The window, the CLI and the build's messages call the player's
   card image the ROM, never the dump (owner 2026-12-05). The window as built: "Slice 3 built".
4. **Assemble.** Copy every entry of the template, add the three assets (`romfs.bin` STORED and
   aligned to 4 bytes through the extra field, as zipalign does). Zip64 is refused, not written:
   v2 wants the end record right after the central directory (slice 2).
5. **Sign.** APK Signature Scheme v2 (minSdk 26, so v2 alone suffices): 1 MiB chunks, SHA-256,
   RSA PKCS#1 v1.5. The source is the public specification on source.android.com, saved to
   `docs/reference/` before code relies on it. On first use the builder makes an RSA-2048 key and a
   self-signed certificate in the user's config directory (`~/.config/oot3d-builder/` on Linux) and
   reuses it, so a new build installs as an update. Without it, a new build installs only after an
   uninstall; since ROADMAP item 140 the saves outlive that (below, "Saves"), so the window's key
   panel is a calm note with an optional export, no longer a warning.

## What changes in the app

- `app/build.sh --template <out>` builds the template (signed as it is, it is item 144's release
  shell: "Slice 5 built"): package `dev.okarina.game` (the
  developer build `dev.okarina.app` and the owner's saves in it stay as they are), not
  debuggable, without the synthetic program, unsigned, with its version in `assets/template.json`
  so the builder can refuse a template it does not know.
- `Main.java` takes its defaults from `assets/settings.properties` when present, else from today's
  constants; intent extras still override both, so the device tools and perf runs work unchanged.
- With `assets/game/` present, `Main.java` unpacks `code.elf` once (its checksum kept in `files/`)
  and passes the guest `--romfs <sourceDir>/base.apk:<offset>:<size>` from
  `AssetManager.openFd("game/romfs.bin")` plus the RomFS's own range — the format `--romfs` reads
  today. `app.cpp`'s `plain_name` accepts only names in `files/`; the packaged case gets its own
  checked path (exactly the app's `sourceDir`), never a path taken from the extras.

## Saves (ROADMAP item 140)

A packaged game keeps its saves in shared storage, `Okarina-RGDS/saves` (on the RG DS
`/storage/emulated/0/Okarina-RGDS/saves/savedata/`), which an uninstall keeps; the owner chose
this (2026-12-05, option B) over a fixed public key and an in-app export.

- **Access.** API 30+: "All files access" (`MANAGE_EXTERNAL_STORAGE`). On the first start the app
  opens the system's setting for it; the run waits until it is granted (a line on the lower panel,
  a tap opens the setting again), so a run never starts with its saves elsewhere. API 26-29:
  `WRITE_EXTERNAL_STORAGE`, with `requestLegacyExternalStorage` for 29.
- **Path.** `Main.java` derives it from `Environment.getExternalStorageDirectory()`, never from an
  extra; `app.cpp` takes it only for a packaged game and only in the shape
  `/storage/.../Okarina-RGDS/saves`, and refuses a symlink or a non-directory
  (`app/jni/shared_save.h`). The round-128 checks of a private directory (0700, own uid) cannot
  hold on shared storage: any app with all files access can change these files. That is the
  price of a folder the player can see and keep.
- **Moving over.** Saves a packaged game kept in `files/save/savedata` before are copied once
  into the shared folder (through `savedata.tmp`, each file synced, renamed when whole); the private
  copy is renamed to `files/save-moved` and kept. If the shared folder already holds `savedata`,
  nothing is copied and the private saves stay.
- **Savestates** (owner 2026-12-05) live beside the saves, `Okarina-RGDS/states/`, and move over
  once from `files/states` the same way (kept as `files/states-moved`). Shared storage has no
  `RENAME_EXCHANGE`; the guest replaces a state through `<dir>.old` there (`docs/savestate.md`).
- **What stays private.** Recordings and the shader cache stay in the app's private storage and
  are lost with an uninstall. The developer build `dev.okarina.app` and runs with a `save`
  extra keep `files/<save>` and `files/states` as before.
- **On the RG DS (Android 14, 2026-12-05).** All files access is granted there by default
  (`appops`: default mode allow), so a player sees no prompt; with it denied the setting opens on
  the app's own page and the run waits with its line. Checked: an update over the old build moved
  the save (1 file, 5340 bytes) and the file select showed it; a new file written by the game
  landed in the folder; after an uninstall and a fresh install signed with another key both files
  were there and a third was written; after an update with the same key too. Savestates: a
  private `states/quick` (42.6 MB, 7 files) moved over at the update, two quicksaves in a row
  (the second replacing the first through `quick.old`) and a load from frame 1603 ran, no
  `quick.old` left.
- **On the RG DDS (Android 16, 2026-12-19).** A game built with the default settings starts without a
  prompt there too (`appops`: default mode allow) and found a save that was in the folder. Its
  savestates: `docs/savestate.md`, "Checked on the RG DDS".

## The second way: the import on the RG DS (ROADMAP D51, item 144)

Built (owner 2026-12-05; item 144, closed that day): see "Slice 3 built", "Slice 4 built" and "Slice 5 built" below; the paragraphs here are the design they were briefed from. Beside this builder, a player can install one
shell APK and import their own decrypted ROM on the RG DS itself, with no computer tool. The
builder stays; both ways are one app and one template.

- **Which way runs.** A template with `assets/game/` (built by this builder) plays as today.
  Without it, the app looks for `files/game/` (an earlier import, with a stamp); with neither it
  shows the import on the lower panel.
- **The import.** Find the ROM (a fixed place such as `Okarina-RGDS/`, which item 140's all files
  access reads, or the Storage Access Framework's picker: spike S27 decided for the fixed place, no picker) → the same checks as
  `rom.py` and `romtool verif`, from romtool's core built into the app → copy the RomFS's range
  to `files/game/romfs.bin` and write `code.elf` (each as `.part`, renamed when whole) → the
  guest reads `--romfs <files>/game/romfs.bin:0:<size>`. The data is copied, not read in place
  from the ROM (owner); the player may delete the ROM afterwards. Refusals use `gui.py`'s words
  and kinds.
- **Settings.** A small screen on the device writes `files/settings.properties` with the schema
  of the table above. `Settings.java` reads it where the APK has no `assets/settings.properties`.
- **Signing and updates.** The shell is the template signed with the owner's key; its updates
  keep `files/game/` and need no new import. It has the same package as a built APK but another
  signer, so moving between the ways needs an uninstall. The saves survive that ("Saves" above);
  an imported game counts as packaged for them.
- **What it gives up.** The launcher shows our own icon, not the ROM's (round 222 applies to
  built APKs only).
- **Not done here.** Nothing is built on the device: no zip, no signing, no package install.
  Publishing the shell is H17's question, as for the AppImage.

## Slice 3 built (item 144, the import on the RG DS)

- **Which way runs** (`Main.java`): the extras (`image`, `romfs`) > `assets/game/` > `files/game/`
  > the import screen. Only the package `dev.okarina.game` imports; the developer build
  `dev.okarina.app` keeps its extras and `push-game.sh`.
- **`files/game/`** holds `romfs.bin` (the RomFS's level 3, the range `romfs-range` prints),
  `code.elf` and `stamp` (`GameImport.stampFor`: romfs.bin's size, code.elf's size and CRC-32),
  written last, synced and renamed; without a matching stamp nothing there counts and the screen
  shows. The guest reads `--romfs <files>/game/romfs.bin:0:<size>`; `app.cpp` takes exactly that
  (`app/jni/game_romfs.h`), never beside an image, romfs or the APK's RomFS, and the image is
  `<files>/game/code.elf`.
- **The screen** (lower panel, touch and gamepad: the d-pad moves the focus, A presses it or the
  screen's default button, never Cancel): the ROMs (`.cci`/`.3ds`) in `Okarina-RGDS/` through item
  140's all files access, no picker (spike S27); none: one sentence where the file goes and
  "Search again"; one: imported at once; several: the player picks. Progress by the bytes hashed;
  a refusal with `gui.py`'s two lines for its kind, English or German by the system language
  (the app's own second line for `unreadable`, which shows why, and `encrypted`, which has no
  picker; own words for `write` and `stopped`); at the end that the ROM may be deleted, and Play.
  500 MB free are checked first.
- **The import** (`romcore::import_romfs`, `app/jni/import.cpp`): one pass over the ROM, rom.py's
  header checks, the ExeFS and superblocks, then the hash tree; level 3 is written to
  `romfs.bin.part` in runs of up to 1 MiB, each only once all its blocks matched; then
  `code.elf.part`; both synced, renamed, the directory synced. A refusal, a stop (Cancel, or the
  activity's end) or a failed write leaves none of the four files. A stop names its import, so a
  gone activity's stop cannot end the next one's. `romtool import <rom> --out DIR` runs the same
  from a shell. A refusal's detail is cut before any `expected <hex>` (no ROM bytes in logs).
- **Saves**: an imported game counts as packaged for item 140 (`Okarina-RGDS/saves`, `states`).
- Not in this slice: the signed shell ("Slice 5 built") and item 141's program list, which a packaged
  or imported game links into `files/shader-cache` before its first run (`app/jni/shaders.cpp`). The
  settings screen: "Slice 4 built".

## Slice 4 built (item 144, the settings on the device)

- **Where** (owner 2026-12-05): a second launcher entry (dropped 2026-12-12, see "The launcher icon"), "Okarina RGDS Settings" ("Okarina RGDS
  Einstellungen" in German, `@string/settings_label`), with its own task (`taskAffinity`), and a
  Settings button beside Play at the import's end. Changes take effect at the game's next start;
  the screen says so.
- **What** (`SettingsScreen.java`): resolution (2x, Panel, 3DS), 4:3, aim by motion with its
  sensitivity (10-300 % in steps of 5, a bar) and invert, the frame counter, the game's language;
  each one button that
  steps through its values, with `gui.py`'s words and help lines (EN/DE, compared by
  `tests/app/check-settings-words.py`). Every change writes the whole file
  (`Settings.fileText`: the eight keys of the table above, `audio=1`) through
  `settings.properties.tmp`, synced and renamed.
- **Which file counts** (`Main.settingsFile`): `assets/settings.properties` (a built APK), else
  `files/settings.properties`, read only by the package `dev.okarina.game`; the developer
  build keeps its extras. In a built APK the screen showed the builder's values, disabled; since
  item 155 step 5 it changes them through an override file (below, "Settings in a built game").
- **Gamepad**: the d-pad moves the focus (a ring since "The look on the device"), A presses it, or the
  first one while none has the focus (a launch by touch); left/right move the bar; B leaves.

## The look on the device (item 144, before slice 5)

The import and the settings screen follow a mockup the owner approved on 2026-12-05 (a private
design canvas: every state of both screens, English and German, 640x480). Our own style beside the
builder window's, nothing of the game's menus.

- **Ground.** A light stone, `app/ui/stone-light.jpg` (1024 px, repeated), made from the builder's
  `stone.jpg` by `tools/make-stone-light.py`; `app/build.sh` puts it at `assets/ui/` in both builds
  (the repository keeps it outside `assets/`, which `.gitignore` reserves for game content).
  See-through white panels over it, dark text, fir green as the accent (`#3F7A4A`, `#224E2B` for
  the ring and accent text). `Look.java` holds the colours and sizes; `tests/app/LookTest.java`
  checks every text colour at 4.5:1 and the ring and the bar at 3:1 on each panel over the stone's
  darkest and lightest pixel. `Ui.java` builds the views; the header's icon, the folder, the check
  and the lock are drawn in code.
- **Focus.** A 3 dp ring with a 2 dp white gap around the focused button or settings row; every
  button keeps the ring's room, so the focus moves nothing. Android's own focus highlight is off.
- **Import.** A header (icon, Okarina RGDS), one card: no ROM shows the folder in a dashed box;
  several ROMs are buttons; importing shows percent, MB and a bar; a ROM's refusal has gui.py's
  "rejected_title" over a red box with the kind's two lines (a failed write or a cancel keeps
  "Import the game"); done has a check, Play and Settings.
- **Settings.** One row per setting: the resolution's segments (2x, Panel, 3DS), switches, the
  sensitivity's bar, invert as `< value >`. The row is the gamepad's unit: left/right change it
  and stop at the ends, A steps it and wraps (`Settings.step`), B leaves; touch sets a segment, an
  arrow or the bar directly. Read only: the values dimmed, a lock beside the builder's line.
- **On the RG DS** (2026-12-05, build/accept/design/): every state of both screens in English and
  German (the app's language per app, `cmd locale set-app-locales`), the gamepad and touch paths
  of the settings, a builder APK's read-only screen, two imports of the test ROM (7.8 s, 8.8 s).

## Slice 5 built (item 144, the release shell)

- **One file, two uses.** `oot3d-builder shell --out <shell.apk> [--template T] [--key-dir D]`
  signs the template as it is (APK Signature Scheme v2, `sign.sign_in_place`), nothing added: a
  player installs it and imports the ROM on the device (slice 3). The same shell is a template the
  builder takes: entries are copied from their local headers, so the shell's signing block is
  dropped and a build from the shell equals, byte for byte, the build from the unsigned template.
- **The key.** The shell is signed with the key in the builder's config directory (the owner's,
  `~/.config/oot3d-builder/signing-key.pem`): a missing key is refused, never made, because every
  later shell must carry the same signer to install as an update. A built APK of the owner's
  therefore has the shell's signer too; a player's builds have their own key, so a player moving
  between the ways uninstalls first (the saves stay, item 140).
- **Template format 3** (`assets/template.json`): the template may come signed as the shell; the
  builder refuses format 2 (no import, no settings screen). `app/build.sh --template
  [--version-code N] <dir>`: N (default 1) is the APK's versionCode, which a shell replacing an
  installed one needs at least as high.
- **Tests.** `tests/builder` (the shell verifies with the builds' signer and holds the template's
  entries byte for byte, then the block; a build from it equals the template's; no key, an
  already signed shell, format 2 and game data refused, the older output kept);
  `tests/app/check-template.sh` signs the real template with a key made for the check.
- **On the RG DS** (2026-12-05, `build/accept/s144-5/`): the shell (versionCode 2, the owner's
  key) installed fresh with no extras, imported the ROM at once with progress (7.8 s), title on
  both panels, `village.input` into the village with a new save in `Okarina-RGDS/saves`; the shell
  of versionCode 3 installed as an update (same signer): no import, the save unchanged; the game
  started after the ROM was deleted; the builder's APK from the new template (and the same bytes
  from the shell as template) verified, installed and played without the import (`romfs apk`).
- Not here: publishing the shell (H17).

## Slices

| # | Slice | Done when |
|---|---|---|
| 1 | The app reads packaged data and settings; the template build | an APK built by hand (`zip` + the SDK's `apksigner`) installs on the RG DS fresh and plays into the village without `push-game.sh` or extras, logcat shows the file's `native`/`lever`; one D31 scene, 3 runs, as a `docs/perf.md` row (RomFS from the APK) |
| 2 | Builder core + CLI (`builder/oot3d_builder/`: `rom.py`, `settings.py`, `apk.py`, `sign.py`, `cli.py`) — a seam: the signature is a format only `apksigner` checks; Claims and one falsifier | `oot3d-builder build --rom … --out …` makes an APK from the real ROM that `apksigner verify` passes; it plays on the RG DS from a clean install; a second build installs as an update with the save kept. Tests in `tests/builder/` on a synthetic NCSD fixture: alignment, STORED, properties, refusal of an "encrypted" fixture, a wrong digest order fails `apksigner` |
| 3 | The window (`gui.py`, PySide6): ROM → check result, settings with one line of help each, output path, build with progress in a worker thread, the own-use and key notes, how to install; optional "Install over USB" when `adb` is found; English and German | the owner builds an APK by the window on his Linux machine and plays it on the RG DS |
| 4 | The AppImage (`tools/package-builder-linux.sh`): romtool (release), the template APK, Python with PySide6 and `cryptography`, `appimagetool`; a `.desktop` entry and an icon of our own; a "For players" section in the README | the AppImage starts on a clean Fedora container (no SDK, Java or Python packages) and builds an APK that `apksigner verify` passes |

## Rules this design keeps

- No game data in the repository, the template or the AppImage (AGENTS.md §1); `*.apk` is already
  ignored, `*.AppImage` joins it in slice 4. Test fixtures stay synthetic.
- The builder accepts only decrypted ROMs and handles no keys (D7).
- The built APK is for the player's own use; the window says so and the README repeats it.
- Publishing the AppImage is H17's question and not part of item 138.

## Not in item 138

Mac and Windows packages; other Android devices or one-screen layouts; other revisions, `.cia`/`.cxi` files and regions beyond US, Europe and Japan (D52); the savestates' menu (D43).

## Slice 1 built (round 220)

Differs from the design above:

- `app/build.sh --template <out>` writes `<out>/oot3d-template.apk`; its `assets/template.json` is
  `{"template": 1, "package": "dev.okarina.game", "versionCode": 1}` (`template` is the format
  number the builder checks). The release manifest is made from `app/AndroidManifest.xml` by `sed`
  (package, no `debuggable`, the activity by its full class name), not a second file.
- `settings.properties` is checked: a value outside its range, not a whole number, or a key that
  is no setting refuses the start by name on the lower panel (the run does not start). Ranges:
  native 0-2, lever 0-8191, audio 0-1, gyro 0-1, gyrosens 1-1000, gyroinvert 0-3, counter 0-1,
  lang 0-5. The key is `lang`, not `language`: `language` is the start's string extra, the
  guest's `--language` itself, and an extra of a settings key must be a whole number.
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

- The run's `guest: title <US|EUR|JPN> language <n>` line says which version the game took and the
  language byte cfg:u answers (0 Japanese, 1 English, 2 French, 3 German, 4 Italian, 5 Spanish; US en/fr/es,
  Europe en/fr/de/it/es, Japan Japanese, anything else English); the app copies it to logcat (tag `OOT3D`).
  Which code the guest gets: the in-game menu's "Game language" (`settings.txt`, `language=1-5`)
  wins; with Auto (`language=0`, or no file) the APK's `lang` setting, and with `lang=0` the
  device's `Locale.getLanguage()`.
- The ROM is checked in `rom.py` before romtool runs: NCSD magic, product code `CTR-P-AQEE`, `CTR-P-AQEP` or `CTR-P-AQEJ`,
  the exheader hash (an encrypted ROM is named so), the build as the ExeFS header's SHA-256 of `.code`, against a table of the three known builds
  (the card's title version is not used: a converted .3ds zeroes it). Then `romtool verif`, `elf`, `romfs-range`. The RomFS is
  never copied to a file: `romfs.bin` is streamed from the ROM's range into the zip.
- Zip64 is refused, not written (v2 wants the end record right after the central directory); the
  game's APK is ~474 MB. STORED entries are 4-aligned, `.so` 4096 (the RG DS's page).
- The key and its self-signed certificate share one file, `signing-key.pem`, in
  `OOT3D_BUILDER_HOME` or the platform's config directory (`~/.config/oot3d-builder/` on Linux);
  it is made once (a hard link, or O_EXCL where there are none) and never replaced, a damaged one
  stops the build.
- The APK is written beside the output and renamed into place only once signed; the output never
  replaces the ROM, the template or the key. The same inputs and key give the same bytes.
- Defaults without `--template`/`--romtool`: `build/template/oot3d-template.apk` and
  `build/romtool` of the checkout (romtool on PATH otherwise).
- Settings: `--resolution 2x|native|1x`, `--aspect-4-3/--no-aspect-4-3` (lever 24 or 0; slice 3
  replaced `--panel`, `--hud` and `--sound`), `--gyro`, `--gyro-sens 1-1000`, `--gyro-invert
  none|yaw|pitch|both`, `--counter`, `--language device|en|fr|de|it|es`; all eight keys are
  always written, `audio` always 1.
- Tests: `tests/builder/` (area `builder`, needs the SDK's apksigner and zipalign).

## The launcher icon (round 222)

- The template is format 2: the activity is MAIN/LAUNCHER, the application's icon is
  `res/mipmap-mdpi-v4/ic_launcher.png` (STORED, `aapt2 compile --no-crunch`), a placeholder of our
  own (`builder/oot3d_builder/icon.py`), and `assets/template.json` names it (`"icon"`). The
  developer build `dev.okarina.app` stays without a launcher entry. The launcher holds exactly two
  entries (D58): the builder and the game's Main. The game's SettingsScreen is no launcher entry
  (owner 2026-12-12); the builder's "Game settings" button opens it by class name in the game's
  process, where it writes `files/settings-override.properties` (the builder's "Build settings"
  are the defaults of the next build).
- The builder replaces that entry with the ROM's own Home Menu icon: ExeFS `icon` (SMDH), the
  large 48x48 RGB565 icon as a PNG (owner 2026-12-05: the APK is built from this ROM, so its icon
  may be used; nothing of it is in the repository). A ROM without one keeps the placeholder.
- The label stays "Okarina RGDS" (the project's name since D61).

## Slice 3 built (round 224)

**Frozen** (owner 2026-12-05): on the PC only the command line is offered (`oot3d-builder build`,
`shell`); no command prints the usage, and nothing opens the window. `gui.py` stays as built below,
its check (`tests/builder/gui_check.py`) still runs; the AppImage (slice 4) is not pursued.

`builder/oot3d_builder/gui.py` (PySide6, an optional dependency: `pip install .[gui]`). It opened
with `oot3d-builder` alone or `oot3d-builder gui [--rom …] [--lang en|de] [--adb …]`; the build
command needs no PySide6. The layout is the reviewed mockup's (v3): one screen, ROM, settings
and "Save to" on the left, the state and the console on the right, the actions in the footer;
system fonts. The background is the mockup's stone (`stone.jpg`, generated for this project, owner
2026-12-05; 1024 px at quality 88 from the 2048 px original), at 1:1 and repeated as the
mockup's CSS did; the panels are see-through over it (round 225).

- States: no ROM, checking, refused, ready, building (percent and bar), failed, done. The ROM is
  checked on pick in a worker (`rom.verify`, the same checks as the build), so "Your ROM passed
  every check" is true before the build; the build checks again (romtool verif twice, 3.4 s
  each on the real ROM). A ROM changed after the pick is refused at the build as a refusal.
- Each of `rom.py`'s refusals has a kind (`RomError.kind`: not_card, cut_short, no_game,
  foreign, encrypted, revision, verif, tool) and its own two lines in English and German; an
  unreadable file is a refusal too. Failures that are not the ROM's (template, key, writing,
  romtool) are a "Build failed" with "Try again" and the console to copy; a failure after the
  key was made says the key was kept, and the console keeps its line.
- While a build runs every input is locked; the worker gets a frozen `Settings` taken when
  Build is pressed and the console prints that snapshot (`settings:`), then `signing key:` and
  `BUILD: PASS/FAIL` as the CLI does.
- Progress: `build()` reports 0..1 by the steps' measured shares (check 70 %, extract 10 %,
  copy 12 %, sign 8 %; a 4.4 s build of the real ROM, 2026-12-05). Cancel and closing the window
  stop the build at its next report (a running romtool step is not interrupted); the older file
  at the output is kept and no temporary file is left. Closing waits for that stop.
- The key panel shows in the ready, done and failed states while the key in the config directory is not
  backed up: `key-backed-up` beside the key holds the key file's SHA-256, written by "Export
  key…" (a copy, mode 600, never over an existing file) or "I've backed it up". A new key is
  therefore never taken as backed up. The ready state says "This first build also makes your
  signing key" while no key file exists.
- The done state shows the path, the key panel, the four install steps (unknown sources
  included), that an update keeps the saves, and the own-use note (`cli.OWN_USE`'s words).
- "Install over USB" only when adb is found (`--adb`, PATH, `ANDROID_SDK`/`ANDROID_HOME`/
  `ANDROID_SDK_ROOT`, `~/Android/Sdk`). It runs `adb devices` on press, then `adb -s <device>
  install -r`; no device, an unauthorized one and several devices each get a hint (USB debugging
  in the developer options); the footer stays the own-use line.
- Language: English or German, from the system locale, switched by "EN · DE" in the header.
- Decisions taken here (the re-review left them open): "Try again" is offered for every failure
  that is not a refusal (a refusal goes to the refused state instead); the report place is the
  console's Copy, no address is named until there is one.
- Tests: `tests/builder/gui_check.py` (offscreen, 52 checks, screenshots of each state under
  `build/fixtures/builder/gui/shots/`) and `tests/builder/core_check.py` (the kinds, progress,
  cancel). Without PySide6 the area fails.
- Not done (docs/findings.md): toggles are announced as buttons, not switches; disabled buttons
  keep the pointer cursor; contrast is unmeasured; the console shows ~4 lines in the done
  state with the key panel; the window has not been run on a real desktop by the owner yet.
  From review 224 (non-blockers): a ROM made unreadable after the pick fails as "could not be
  written" (every OSError is "write"); a name typed without .apk gets it after the dialog's
  overwrite question; any non-zero exit of `romtool verif` is kind verif, even romtool's own
  failure; if marking the key as backed up fails after a good export, a retry under the same
  name is refused. CI (`.github/workflows/ci.yml`) installs neither `cryptography`, PySide6 nor
  the SDK, so its builder area cannot pass (since slice 2).
  From the re-review: the key panel also shows in the ready state before any build when the
  CLI made the key and it was never backed up (gui.py's `show_key_box` docstring says otherwise);
  no test covers the removal of a half-written export.

## Builder APK screens (item 155 step 4)

Built in round 272 (host only; the device run follows the merge).

- **The dump on the device.** The builder no longer needs a `code.elf` from the PC: its own JNI
  library (`builder-apk/jni/dump.cpp` → `lib/arm64-v8a/liboot3dbuilder.so`) runs romtool's core
  as the app's import does — `romcore::check` (the checks, the RomFS range, progress),
  `write_code_elf` and the new `romcore::read_exefs_file` for the ExeFS icon; `Dump.java` (core)
  holds the natives, `Icon.java` makes icon.py's PNG. A request without `elf` and `romfs` (both or
  neither) makes the builder read the dump itself; the screens send only that form. The game APK
  from a dump alone is byte-identical to the PC builder's whole build of that dump with the same
  key, given the core's deflate bytes, icon IDAT and settings comment line (`tests/builder-apk`
  (6), synthetic dumps with and without an icon; once on the real dump on the host, 474 MB,
  identical). A refused dump leaves no `code.elf` behind.
- **One engine.** `Engine.java` (from round 266's `Drive`) does the work for both faces: the adb
  driver `Drive` and the screens. States as before, plus `CHECKING`/`CHECKED`/`REFUSED <kind>`,
  `NO-SPACE` (under 1.4 GiB free, `Flow.NEED_BYTES`, after S36's 1.35 GiB peak) and `CANCELLED`
  (the install or uninstall dialog cancelled; it was `FAILED`).
- **The screens** (`dev.okarina.app.BuilderScreen`, the builder's launcher entry; the order is
  `Flow.java`'s, tested on the host): all files access (why, the switch) → the dumps in
  `Okarina-RGDS/` (none: the folder; one: taken; several: pick) → ready (the dump, Settings,
  "Build and install", or "Rebuild with these settings" once the game is installed) → free space
  → "install unknown apps" (the switch opens once; the build is held and goes on by itself when
  the player comes back with it) → progress (check, build, write) → Android's Install dialog on a
  first install, none on an update → done (Play, Back). A refused dump shows the import's words
  for its kind; a failed build its reason and Try again; a cancelled dialog its own screen; a game
  with another signer `InstallDecision`'s words with Reinstall (uninstall, then install; saves
  kept) or Cancel. English or German by the system language.
- **Shared with the app.** BuilderScreen lives in the app's package; `builder-apk/build.sh`
  compiles `Look`, `Ui`, `Settings`, `SettingsText`, `SettingsScreen` and `GameImport` from
  `app/src` into the builder unchanged and carries the stone. Settings is the app's settings
  screen on the builder's own `files/settings.properties`; its line says changes apply to the
  next build (`EXTRA_FOR_BUILD`). The build sends that file as the request's settings
  (`BuildRequest.specFrom`).
- **Gamepad and touch** as the app's screens: the d-pad moves the ring, A presses the focused
  button or the screen's first, B goes back (leaves on the first screens).
- Not seen yet: any of it on the RG DS.

## Settings in a built game (item 155 step 5)

Built in round 273 (host only), after D58: settings the game can change at run time are
overridden in the game's own storage; the builder's values stay the defaults.

- **The file.** `files/settings-override.properties` in the game's private storage holds only the
  keys the player changed on the game's settings screen, each as `key=value` beside
  `key.builder=<the builder's value it overrode>` (the constant, e.g. `-1`, where the builder's
  file has no such key). Written whole through `.tmp`, synced and renamed, like the shell's file.
- **The order at start** (`Settings.forStart`, `Main.settings`): extra > override > the builder's
  `assets/settings.properties` > constant. An override counts only while its `key.builder` is
  still today's default: a rebuild that leaves the key keeps the player's value, one that sets it
  anew wins (the newer choice), and the logcat line ends with "the builder's new default
  replaced the player's value of <keys>". The screen's next write drops such a key.
- **The screen** in a built APK is no longer read only: it shows the builder's values with the
  overrides over them and writes only what differs from the builder's values (a setting moved
  back to the builder's value loses its line). Its status line says changes apply at the next
  start and stay over a rebuild unless the builder changes the same setting (EN/DE).
- **A malformed override file** is refused by name (logcat `settings: override refused: ...`) and
  the game starts on the builder's values; the file stays until the player's next change on the
  screen, which shows the same reason. A stopped start would leave a game that cannot start until
  its data is cleared; settings never touch the saves either way. A bad builder's file still
  stops the start.
- **Which package.** The check is the asset, not the package: `dev.okarina.game` and the
  development package `dev.okarina.s36game` behave alike. The shell (no asset) reads no
  override and keeps `files/settings.properties` as before; so does the builder APK's own screen.
- Not seen yet: any of it on the RG DS.

## The shader cache in the APK

The first start on the RG DS builds 1080 shader programs, which takes 18 s from an empty cache
(2026-12-16). The game links the pairs of them while it is played, 1.8 s each on a thread of their
own ([graphics](architecture/06-graphics.md), "The pairs, linked in play"). A pack saves both: the
wait, and the pairs that the pulled cache already has. The measurements below are older, when the
first start linked 3188 programs, pairs among them.
A PC cannot do that work: only the device's own Mali driver makes binaries that it loads again. But
a cache that one start has made can go into the next APK:

```bash
sh tools/shader-cache.sh pull                       # from dev.okarina.game to build/shader-cache
python3 builder/oot3d-builder build --rom <rom> --out <apk> --shader-cache build/shader-cache
```

- The pull only reads. It needs a game that has finished its first start, and a root shell over
  adb (the RG DS has one) or a debuggable app.
- The builder writes `assets/game/shader-cache.pack`, STORED (`builder/oot3d_builder/shaderpack.py`;
  the layout is in `app/jni/shader_pack.h`). The APK grows by the cache's size, 101 MB in the
  measurement below. The binaries would deflate to less than half, but reading them would bring
  zlib into the app.
- Before each link the app looks the program's key up in the pack and copies the file. After a
  whole list it copies the rest of the pack too: programs that the list misses and an earlier run
  linked in play.
- A key holds the program's text and the driver's strings. With another graphics driver, or after a
  change to our shader translation, the app does not find its keys and builds the programs itself.
  Pull again after such a first start.
- The pack holds what the pulled cache holds. Since 2026-12-16 the first start of a new build
  deletes the binaries of older ones, so a cache pulled after it has no leftovers (before: 127 of
  3315 files in the measurement).
- The shaders come from the game. The cache stays out of git, and the APK is for the player's own
  use, as before.

| First start on the RG DS, USA Rev 1, empty cache (2026-12-15) | Time to the run's start |
| --- | --- |
| without a pack | 16.9 min |
| with the pack of the same driver: 3188 of 3188 programs from it, none linked | 5.4 s |
| the second start | 0.2 s |

With a pack whose keys were changed, as another driver's are, the same start linked its programs
itself (1115 of 3188 after about 45 s, then we ended it).

The command line has this option. The frozen window, the builder on the RG DS and the import on the
device do not.
