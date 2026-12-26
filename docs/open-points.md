# Open points

As of 2026-12-24 on `main` (`2965b44`). Earlier point numbers in code and docs
refer to the [measurement history](open-points-history.md).

## RG DS Plus

- **Check the remaining launcher controls.** The maintainer tested the
  clean Install & Play flow on the Plus on 2026-12-25. Check automatic
  start, SELECT, language switching and uninstall separately. Confirm
  the storage reserve after a cold start with each renderer.
- **Play through the game.** No one has played from start to finish on the port.
  Check first visits, boss fights, inventory and song effects. Keep the recording
  and logs for any missing draw, pause or audio gap. The [boss room tests](open-points-history.md#13-boss-rooms)
  covered several entrances without the fights.
- **Check long sessions.** Track available memory, app RSS, temperature and
  throttling over several hours, including in a warm room. Find out whether
  the [RSS increase](open-points-history.md#12-memory-growth) seen on an older
  build recurs and levels off. The [Vulkan heat tests](open-points-history.md#11-heat-and-battery)
  covered about 27 minutes per power source.
- **Reproduce the Kokiri audio gaps on battery.** Check the first 20 seconds
  separately from steady play. The [two warm-ups](open-points-history.md#11-heat-and-battery)
  had 231.8 ms and 33.5 ms of inserted silence.
- **Reduce Vulkan startup time.** Measure cold and warm starts separately and
  check for shader compilation on first visits. Cold preparation took 183.52 s
  in the [played run](open-points-history.md#19-interpolation-and-vulkan).
  Refresh the [automated P5 report](open-points-history.md#2-first-start), which
  still quotes an older build. The maintainer already accepted P5 manually.
- **Check controls in play.** Equip and remove both pairs of boots with the
  D-pad and change the [button mappings](open-points-history.md#21-button-mappings)
  while playing. Listen for sounds that end early after the
  [voice buffer fix](open-points-history.md#20-voice-buffers) on the Plus and RG DS.

## Android

- **Test the standalone Okarina.apk on both handhelds.** On 2026-12-26
  a clean RG DDS install with a card opened the picker. L/R switched
  between 510 MB internal and 500 MB on SD plus 10 MB internal. Both
  choices showed 75.5 GB free internally and 247.9 GB on SD. No volume
  was confirmed. Repeat on RG DS and without a card. Check that the launcher
  creates `Okarina-RGDS` only on the chosen volume. Switch with Y, verify
  separate saves and states, then remove or swap the card while the app
  is closed. Check that the picker returns and reinserting the original
  card restores access to its saves. Check automatic detection on
  return from the file manager and manual search after a USB transfer.
  Compare the free space shown before and after a ROM transfer against
  each volume. Check the warning and import refusal with either volume
  low on space, then launch an existing game.
  Verify RomFS writes and directory sync on the card, internal free space,
  the private link and both renderers with the original ROM removed.
  Interrupt a replacement and recheck the previous game on both volumes.
  With a spare ROM copy, verify keep, cancel and confirmed removal on both
  volumes, including a double tap and a file replaced during confirmation.
  Check game selection by touch and buttons, import, the animation
  on both panels, automatic start and recovery after a cancelled import.
  Verify the existing shared saves with the previous app fully closed.
  Check 2x and motion aiming on first start, 4:3 on RG DS, and persistence
  of the in-game screen size and frame counter after restarting.

- **RG DS Vulkan at 2×.** Extend the [78-second sword test](open-points-history.md#26-android-vulkan)
  to longer gameplay. Investigate the audio underrun, compare upper-screen
  differences with GLES and test Vulkan savestates.
- **RG DS Vulkan at 60 FPS.** The maintainer confirmed the [lightning audio fix](architecture/07-audio.md#lightning-on-the-rg-ds).
  Check sound timing against button presses and switching back to 30 FPS
  in the menu on the handheld.
- **RG DDS Vulkan at 3×.** Measure warm launch time and sustained frame rate
  with sound in demanding scenes. The [live samples](open-points-history.md#26-android-vulkan)
  cover less than 20 seconds each.
- **Both devices.** Load an earlier savestate and measure the first minute
  after resume. The [display clock fix](open-points-history.md#24-display-clock-after-loading)
  was measured only on the Plus. Also check [frame timing across load pauses](open-points-history.md#1-frame-timing)
  and whether writes to the [shared boundary file](open-points-history.md#16-sd-card-stalls)
  block either device under storage load.
- **RG DS player APK.** Check [interrupted menu touches](open-points-history.md#7-menu-and-touch)
  and saving to shared storage on the device. Verify [language selection](open-points-history.md#8-language-selection)
  through the device language, builder and in-game menu. On GLES, check a
  [cold start and shader cache replacement](open-points-history.md#10-gles-program-cache)
  after an update.

## European and Japanese versions

Both versions currently use [GLES](../README.md#install). Interpolation is
available on `main` for these versions starting with `2965b44`, after v0.0.3.

- Test interpolation during gameplay on the Plus and on both Android devices.
  The [Plus measurements](open-points-history.md#19-interpolation-and-vulkan)
  used GLES without input. Investigate why the Japanese version skipped so many
  extra pictures. Compare the same route at 30 and 60 FPS.
- Locate and verify the [boots hook](open-points-history.md#21-button-mappings)
  for each version. L2 and R2 already work.

## Adaptive 60 FPS

- **Plus.** Six of the [nine release replays](../tools/linux/vulkan/README.md#full-release-replays-with-one-cache)
  fell short of 58.8 upper FPS on `649e12e`. On recording `232821`, separate
  render work from display waits at records 11601–13600 before changing the
  [audio reserve](../tools/linux/vulkan/README.md#combined-plus-check).
  Check Kokiri draw times at 50 and 968. Compare sound and motion during
  Ganondorf's lightning in play.
- **RG DS.** Replay `20261220-013112` to investigate sound loss under load.
  Compare against the [30 FPS control](architecture/09-performance.md#the-rg-ds-at-60-2026-12-20)
  and isolate the [vertex cache](open-points-history.md#23-vertex-cache) in the boss fight.
- **Visual checks.** Check camera cuts and jumps outside the boss recording,
  faster lightning flicker and the 30 Hz HUD, particles and texture animations.
  Compare the upper screen immediately after [loading a Vulkan savestate](../tools/linux/vulkan/README.md#savestates-on-the-plus-2026-12-23)
  on the Plus, where some interpolated pictures differed.

## Deferred

Keep the [full Vulkan ending replay](../tools/linux/vulkan/README.md#gx-4-colour-readback-on-the-plus)
as a regression check. The maintainer deferred the sepia readback and inverted
RGB shader near frame 100678 while the ending still completes.
