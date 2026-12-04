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
   aligned to 4 bytes through the extra field, as zipalign does), write Zip64 when needed.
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
