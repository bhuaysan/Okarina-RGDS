# Measurement history through 2026-12-24

The numbered entries below preserve the original notes from `2965b44`.
Older code comments refer to these numbers. Each result and proposed follow-up
belongs to the build described there. See [Open points](open-points.md) for current work.

## 1. Frame timing

1. The Plus Vulkan build `444233a` passed its 30 FPS rate criterion P1 on 2026-12-23.
   All nine runs met the 99% threshold on both panels. See the Vulkan results below.
   Earlier Plus builds passed P1 on 2026-12-16
   (`v0.0.1-204-gc5d4337-dirty`, `docs/architecture/09-performance.md`, "P1 again"): 9 of 9 counted
   runs locked, guest frame 5109 of `boss` at most 1 refresh late. The build of `main` repeated it on
   2026-12-17 (`v0.0.1-214-gb929d42`, on battery), 9 of 9 again, and so did the build of point 16 on
   2026-12-19. Open:
   - Programs are held only for places the device has drawn before. A first visit loads them in the
     draw, so frame 5108 would take about 6 ms longer there; that was locked in most runs, not all.
   - The moved cadence (`ontime.h` `Slip`) also runs on the RG DS and is not measured there. Nor is
     the new ETC1 decode, which is tested on arm64 only.
   - The cadence kept over a load pause (`app/jni/app.cpp` `pause_refresh`, 2026-12-19) also runs on
     the RG DS and the RG DDS and is measured on the Plus only.

## 2. First start

2. The maintainer manually accepted [P5 first start](architecture/09-performance.md#the-ship-gate-on-the-rg-ds-plus)
   on 2026-12-23 for the Plus Vulkan player at `444233a`, 2× and 30 FPS.
   Cold preparation took 183.52 s in the P6 battery run. The automated P5 report
   still describes the 2026-12-17 Kokiri replay on an earlier build (12 s).

## 3. Renderer errors

3. The Linux build is the player's mode since 2026-12-14: a draw the renderer cannot make is
   left out, told once per kind (log line, a log in the game folder's `logs/`, a line over the
   top screen), and the game plays on; a guest STOP still ends it. Checked with two kokiri
   replays on the Plus (`--pica-stop-frame 1500` and `6000`): both ran to `END ok` at 100 % of
   real time, and the panel picture 40 frames after the stop shows the game with the line.
   On the RG DS the release build (template, built with the builder, installed over the
   maintainer's with the same key) was checked on 2026-12-14 with `--ei pica_stop_frame 2000`
   from the title, twice: the draw left out, its log in `Okarina-RGDS/logs/`, the long note on
   the bottom panel and the short line on the top one both shown, the title going on.
   Open: no real renderer STOP has been seen in play yet.

## 4. Panel size and sampling

4. The Plus's panels are filled from 800x480 and 640x480, scaled by 1.28 x 1.6 and by 1.6 with
   nearest sampling. Rendering larger (`--native 1`, `--render`) costs pictures in the boss
   replay at every size tried (2026-12-14, `docs/architecture/09-performance.md`), so the
   default stays. `--smooth 1` blends the unequal pixels at almost no cost in the replays (but
   not in the lightning of the fight against Ganondorf, point 9); the
   maintainer compared captures of the panels' pictures on 2026-12-14 and keeps the sharp
   default. The command line's option stays for replays; the in-game menu's entry is gone
   since 2026-12-14 (point 9). The maintainer played the top at 1024x576 on 2026-12-14
   (`--native 1 --render 1024x576:640x480`): fine except in the boss fight's lightning, which
   lagged. The in-game menu offers the top screen's size as a setting since 2026-12-14
   (800x480, 1024x576, 1024x768); it takes effect at the next start.

## 5. Motion controls

5. The Plus has no motion sensor, so there is no aiming by motion on it. Measured on the device
   on 2026-12-14: no chip answers on I2C buses 0, 2 and 5, and none on the free I2C-capable
   pins (GPIO1_A0/A1, GPIO2_B1/B2, GPIO0_B5/B6), which carry no pull-ups either. The RG DS
   has its sensor on bus 2 at 0x68.
   For #15 on 2026-12-20, a standalone RG DS probe counted calls to `input_gyro` from the
   Android sensor thread during three one-second simulated menu holds. The old path (no
   motion pause) gave 133, 134 and 136 calls. With pause it gave zero in each hold and the
   first sample after each resume had zero delta on all three axes. Host tests cover turns
   during the menu and an Activity pause inside it. On the Plus a static ARM64 probe of
   the Linux launch options, motion stand-ins and input writer read zero angles and gravity
   on three pad changes after pause and resume.
   On 2026-12-20 the maintainer confirmed the fix in first-person aim on both the RG DS
   and RG DDS (`d51575d`). Turning the device in the menu and holding it still before
   resuming caused no visible camera jump. The nested Activity pause and gyro-off cases
   were checked in host tests.

## 6. RG DS regression checks

6. The RG DS needs a check that it still behaves as before. Checked on 2026-12-15 for the
   changes of point 9 (the transfer's copy, the present's sampler, the menu without smoothing),
   `main` (cd69b92) against the branch (c300408), the developer app at its default picture (2x):
   - Pictures: both panels captured after a run's last frame (`screencap`) are equal byte for
     byte between the two builds: the title at frame 1500 at 2x and at 1x (`--ei native 0
     --ei lever 0`), and the end of `sword.input`'s route at frame 21129 at 2x.
   - Speed, `tools/device-measure.sh sword-route-audio` with `--ei native -1 --ei lever -1`, in
     the order branch, main, main, branch: top pictures on time 99.61 and 99.60 % (`main`),
     99.62 and 99.65 % (branch); `perf: LOAD` app 12.8 and 12.8 ms against 12.4 and 12.4 ms,
     guest 6.1 ms in all four; silence after the first 10 seconds 820 and 820 frames against
     812 and 820 (25 ms, at the two loads). No run throttled (GPU 50 to 62 °C).
   - The menu opened by an injected key shows no "Smoothing", moves and closes; the player's
     APK built from the branch installs over the installed game and starts with a
     `settings.txt` that still holds `smooth=1`.
   The maintainer played the boss fight on the RG DS with the branch on 2026-12-15 (the 100 %
   save, 29924 frames): it stutters when the light arrow hits Ganondorf. That is point 10, not
   these changes.

## 7. Menu and touch

7. The in-game menu (`docs/architecture/08-boundary-and-app.md`, "The menu") was checked on the
   Plus on 2026-12-14 with replays and injected key presses: opening, the settings, a screenshot,
   a save to a slot, a load from it and the quit. The maintainer used it at the device the same
   day and found nothing wrong; the counter switched on from the menu showed at once, the
   menu came back after the lid was closed and opened, and the line over the game after a save
   appeared.
   On the RG DS the key opens the menu since 2026-12-14. The maintainer used it there the same
   day: it works, a save and a load too; the system's focus move at the key shows but does not
   disturb.
   Since 2026-12-19 the menu takes touches and shows each slot's picture in the middle of the top
   screen, and its brightness entry is gone on every device (the maintainer's decision). Checked
   that day with injected touches and the developer app: a save and a load on the RG DS and the RG
   DDS. The maintainer tried it on the RG DS the same day: savestates with the picture and the
   touch are fine. "Quit game" left the Android app standing with the line of how the run ended;
   now the app closes (on both, by injected touch: what was open before it is back, on the RG DS
   the launcher, and a new start in the same process plays).
   On the Plus the same evening, from a savestate with injected touches (package `015393f712c3`):
   the slot chosen by its value's halves, a save, the slot's picture, a load, L2's choice on the
   Controls page there and back, and the quit, after which BananaOS's menu is back; END ok.
   A save held the game 4.3 to 7.3 s there, with the sound gone: the sync of 55 MB to the SD card.
   Since 2026-12-20 the state is copied into memory and written while the game goes on, and the game
   stands 0.36 to 0.42 s (`docs/architecture/09-performance.md`, "A savestate on the RG DS Plus").
   Checked with injected keys: on the Plus; on the RG DS saves and a load, on the RG DDS saves.
   The shared menu cancels a held touch on a key press (issue #2). The host test checks changes
   of row, page and slot with a finger down on all three canvas sizes.
   On the RG DS, Android ACTION_CANCEL also discards a tap (issue #14). On 2026-12-20,
   `sh tests/app/device-touch.sh` delivered MotionEvents directly to the listener. Before the
   fix all four interrupted taps requested an action (save, load, confirmed quit, counter).
   After it none did, a late move and lift did nothing, and all four fresh taps worked.
   The game's boundary sample showed the finger released in both builds.
   Open: a built game, which saves into Android's shared storage, and the maintainer at the device.

## 8. Language selection

8. The game's language can be chosen since 2026-12-14: "Game language" in the in-game menu on
   both handhelds (`settings.txt`, at the next start), and `lang` in both builders for the RG DS
   (`docs/builder.md`). On the Plus, two replays of the Kokiri recording (2026-12-14, 20173
   frames each, both END ok): without `settings.txt` the guest says `title US language 1`, with
   `language=2` `title US language 2` ("language fr, the menu's choice"). The maintainer reports
   on 2026-12-19 that the menu entry works at the device and that the panels show the French text.
   Open: the RG DS (the menu entry there, builder's `lang`, device language). The
   Plus's dump is the USA version (English, French, Spanish), so a German game needs a European
   dump.

## 9. Sound during the fight

9. The Plus's sound lags the picture by up to about 120 ms since 2026-12-14 (16 ring entries and
   a 40 ms ALSA buffer, `docs/architecture/07-audio.md`); it was about 200 ms. Replays of the
   boss fight, Hyrule Field and the village stayed under 0.1 % silence. The maintainer played
   the fight against Ganondorf with it the same day: the sound matched the picture. It still
   crackles where many effects are on screen (the lightning ball, the spin attack). There the
   game falls to 95 % of real time and the ring runs empty, 0.37 % silence with the old setting
   and 0.49 % with the new one (`docs/architecture/07-audio.md`). The stall was the picture's:
   the same replay counted 0.19 % silence with `--smooth 0` and none at 1x (`--native 0`).
   Three changes of 2026-12-14 keep 2x and take the stall out of that replay (`--smooth 0`):
   silence after the first 10 seconds 580 and 781 ms before (two runs), 0 ms after (four runs).
   A present no longer waits for the flip in flight, and the DisplayTransfer's copy and the
   sharp present read one texel per pixel (`docs/architecture/07-audio.md`, "The fight against
   Ganondorf without the crackle"). The menu's smoothing is gone; `--smooth 1` stays for
   replays.
   The maintainer played the fight with these changes on 2026-12-15, 312 seconds from a cool
   start (44 °C, 65 °C at the end, never throttled): a clear improvement, no crackle, and it
   ran smoothly. That run's log counts 25 ms of silence after the first 10 seconds, all between
   seconds 110 and 120, and none after (`build/plus-runs/20261215-002016-gfx-2x-played`); its
   replay counts 24 ms, in seconds 187 and 188.
   The limit in the lightning was not the GPU (2026-12-18,
   `docs/architecture/09-performance.md`, "The lightning on the RG DS Plus"): its jobs take under
   half of a second there, and the long waits in `eglSwapBuffers` fall in seconds with few draws,
   where the render thread is early. The render thread's own work was the limit: 845-856 ms of a
   second in the eight seconds with the most draws, 14000 a second. The Plus now joins repeats
   that come in turn as the RG DS does, and the same seconds take 728-742 ms (three replays each,
   one build, `--lever 120` against `56`); no replay had silence. Since the command lists are taken
   in blocks ("The command lists in blocks" there) they take 600-603 ms. On the host 268 frames of the
   recording differ by it, one pixel in each of the fourteen compared, the case the maintainer
   accepted for the RG DS.
   The heat (the same section's "The RG DS Plus"): the fight's replay four times without a pause,
   20.4 minutes on the charger, reached 68.8 °C and was not throttled. With the CPU's clock capped
   as the thermal steps cap it, the game keeps its sound at 1416 MHz (1.09 s of silence before the
   change) and loses 1.49 s of 270 at 1104 MHz (5.42 s before). The GPU's clock on demand was
   tried and dropped: no cooler, more late pictures.
   Open:
   - The maintainer played this build on the Plus on 2026-12-18 for 7.8 minutes and found nothing
     wrong: 100 % of real time, no silence after the first 10 s, 68.75 °C at most, not throttled
     (`build/plus-runs/20261218-021529-lightning-played`). Whether that round reached the
     lightning is not established.
   - 68.8 °C is 1.2 °C under the first trip point, in a room whose temperature nobody read. A
     session of hours, or a warm room, is not measured. At 1104 MHz, the fourth step, the sound
     still breaks.

## 10. GLES program cache

10. The first start on the RG DS and the pairs linked in play. The first start links the 1080 stage
   programs in 18 s (9.4 minutes with the pairs before play), and the pairs link in play
   (`docs/architecture/06-graphics.md`, "The pairs, linked in play"). Nine replays from empty caches
   on 2026-12-16 had at most three seconds under 58 guest frames and 0.29 s of silence each.
   The next start of a new build deletes the binaries of older ones ("After an update").

   Open:
   - Nobody has played a first start of this build. The replays cover the fight against Ganondorf,
     Hyrule Field and Kokiri Forest; other places link other pairs.
   - That a changed translation's files are deleted was seen in the test, not on the device.
   - `okarina-linux` shares the deletion and the build's identity. Its build and tests pass; it has
     not run on the Plus with this change.


## 11. Heat and battery

11. The Plus Vulkan build `444233a` passed [P2](architecture/09-performance.md#the-ship-gate-on-the-rg-ds-plus)
    on both power sources on 2026-12-23 at 2× and 30 FPS.
    The maintainer adopted P1's 99% threshold per panel for P2. Rejudging the same
    logs under this rule gave four passes in the four required second-round runs.
    On the charger (`build/plus-runs/accept/20261223-190259-heat-charger/p2.txt`),
    all six replays reached at least 99.63% on time. Both panels showed boss frames
    5108 and 6326 three refreshes late in both rounds.
    In 26.9 minutes the CPU reached 61.1 °C and the GPU 60.6 °C with no sampled
    throttling. Available memory stayed above 402 MiB. The largest drop between
    rounds was 3 MiB in boss. All six runs ended cleanly with no silence in the
    measured windows. The first Kokiri warm-up had 1.8 ms of silence.

    On battery (`build/plus-runs/accept/20261223-201126-heat-battery/p2.txt`),
    all six runs reached at least 99.71% on time. In the second round both panels
    showed boss frames 5108 and 6326 three refreshes late, as on the charger.
    The CPU peaked at 56.7 °C
    and the GPU at 56.1 °C with no sampled throttling. Available memory stayed
    above 386 MiB and each scene's minimum rose in the second round. Both
    chains passed the P3 memory and P4 stability checks. All six battery
    measurement windows had clean audio. Check the two Kokiri warm-ups
    separately. The sink inserted 231.8 ms of silence in the first 10 s
    of the first run and 33.5 ms between 10 and 20 s of the second.
    At brightness 499/1666 on both panels, charge fell from 100% to 92%
    in 27 minutes. Mean power was 3.20 W. Mean current gives an estimated
    5.5 hours at 4247 mAh under these conditions.

    Earlier results from 2026-12-16 passed on the charger (the build before
    point 1's last changes) and on battery (with them, at full brightness). All twelve replays locked,
    the CPU sensor at most 64.4 °C, nothing throttled (`docs/architecture/09-performance.md`).
    The build of `main` passed on battery again on 2026-12-17; the charger was not repeated with it.

## 12. Memory growth

12. In the maintainer's played run on the Plus (2026-12-15, 34 minutes, nothing wrong at the
   device) the app's RSS rose steadily from 106 MB after two minutes to 132 MB at the end, and
   the available memory fell from 503 to 472 MB. The floor of P3 is 256 MB, so a session of that
   length is far from it. Not known: what grows, and whether it stops.

## 13. Boss rooms

13. Morpha's room on the Plus linked two fragment programs in play that the program list did not
    hold: `dff36a5e5b476d27` took 1955 ms and `92fcf5dac85a0ed2` 25 ms (the hashes of their GLSL,
    2026-12-15, the first `python3 tools/boss.py start morpha`). The run counted 109690 frames of
    silence, the other seven boss rooms 20410-22330. The list holds both now, with the programs of
    point 10. The same start with both caches empty (`v0.0.1-253-g59e5c4d`, 2026-12-17,
    `REPLAY_TAG=morpha-empty`, `--frames 3200`) linked the 1080 programs of the list in 11.5 s before
    play and none in play; 31 programs loaded from the cache in play, the longest in 32 ms. Its
    11065 frames of silence all fall in the 3 s after the lid was opened: the lid was shut at the
    start, so the run waited paused, and these frames do not compare with the 109690. The
    maintainer then fought Morpha to the end from that cache (2026-12-17, 13953 frames): none
    linked in play, 24 loaded from the cache in at most 34 ms, every ten-second window after the
    first ran at 100 %, and all 6625 frames of silence fell in the first 10 s. Open: the other
    seven boss runs stood where Link enters the room; their fights were not played, so they may
    link more.

## 14. Program pairs

14. Closed on 2026-12-16: the first start no longer links pairs, so no choice of instanced pairs can
    be too short (point 10).

## 15. Scene exits

15. Closed on 2026-12-16: the data abort at pc 0x003EF278 (address 0x98C, lr 0x00461794) in random
    runs through scenes 62 and 60 came from the sweep's forced entrance; no way for a player to
    reach it was found. The fault is in the game's own code, in scene 0, after Link has walked out.
    The exit of both scenes leads to a return place in the save block. The game enters them only
    through a hole, which fills that place first; the sweep skipped the hole, so the exit led to
    entrance 0 without Link's companion, and an actor there wrote through the null pointer
    (`tools/scene-sweep.py`, at `RETURN_1`). Measured from the village base:
    - The 88 aborted rows run again: 88 aborts with the place empty, none with it filled as the
      hole does. All 88 then walk back into the village.
    - Link dropped into the real hole in Kakariko (scene 62), 24 runs each as a child and as an
      adult: the game fills the place itself, 39 runs walk out to Kakariko, 9 are still inside at
      the end, none aborts. Scene 60 was not entered through its hole.
    The sweep and `room-state.py` now fill the place for these entrances.

## 16. SD card stalls

16. Closed on 2026-12-19: threads of the game waited for the SD card on the Plus. The log was one
    case; since 2026-12-18 a thread of its own writes it (`app/linux/log_ring.h`). Branch
    `plus-card-stall` answers what was still open. Causes and numbers are in
    `docs/architecture/09-performance.md`, "The card on the RG DS Plus":
    - Under card load the guest and the audio thread waited for `boundary.bin`, the shared memory
      between guest and app. It was a file on the card, and a write to a page the kernel had just
      written back waits for the card: up to 414 ms. The guest's own log held it up to 675 ms, and a
      shader binary read in play held the render thread up to 1767 ms.
    - `kokiri` at frame 19678: the game saves at frame 19675, and the save's `fsync` keeps the card
      busy for 199 and 205 ms in the two late runs. The guest's next writes into `boundary.bin` fit
      that wait. The probe did not catch one of these two runs itself; it saw the same wait under
      the card load.
    - On the Plus the boundary is now memory without a file, the guest's log and recording go through
      pipes to a thread of the app, and the shader cache is read ahead. With 16 MB synced to the card
      every 5 s the worst picture of `kokiri` is 1 refresh late (39 before) and the sound has no gap.
    - P1 (`accept.sh rate`) passes with it, 9 of 9 locked.
    Open:
    - Game files that are not in memory yet are still read from the card, and the game waits for them.
    - The maintainer played the build on 2026-12-19 (33 minutes, started from the menu, 60 pictures)
      and found nothing wrong, `END ok`. The log shows a slow stretch that is not the card (point 22).
      The run has no memory lines, so it does not count for P6. P2, P5 and P6 rest on older builds.
    - The RG DS and the RG DDS keep the file. Whether they ever wait for it is not measured.

## 17. RG DDS support

17. Closed on 2026-12-19: the RG DDS (Android 16, no 32-bit CPU state) is supported. Its guest
    (`runtime/guest64`, `docs/architecture/04-native-execution.md`) is in every APK since 2026-12-17,
    beside the 32-bit one, and the app picks on the device (`app/jni/guest_pick.h`). The APK is
    0.5 MB larger. The RG DS takes the 32-bit guest and runs as before (`boss` 99.37 %, `hyrule`
    99.61 % on time, one run each). On the RG DDS the app picks the 64-bit one: the developer APK
    replayed a played recording there on 2026-12-17 to `END ok`, 325 s with 99.41 % of the top
    pictures on time and no silence. A game built with the builder's default settings started there
    the same day to its title, at 3x.
    The app's part is in since 2026-12-17: which display shows which screen, 60 Hz composition, the
    size of the picture, the sensors' axes. The maintainer played it on the RG DDS on 2026-12-16.
    The RG DS runs as before: replays in the developer app, the app before against the app with the
    change, default settings, after the first 10 s:

    | Replay | App | Pictures a second | On time, top screen | Pictures late, top | Silence |
    | --- | --- | --- | --- | --- | --- |
    | `boss`, 3 runs each | before | 30.1 | 98.86-99.26 % | 30-43 | 28-35 ms |
    | `boss` | with it | 30.1 | 99.16-99.42 % | 26-33 | 28-50 ms |
    | `hyrule`, 2 runs each | before | 30.2 | 99.61-99.63 % | 19-20 | 47-51 ms |
    | `hyrule` | with it | 30.2 | 99.52-99.57 % | 21 | 51-53 ms |

    There each screen is on its panel, a touch on the lower panel reaches the game and one on the
    upper does not, and `Display.getRotation()` is 0, so the sensors' axes stay as they were.
    Aiming by hand with this build was not tried on the RG DS.
    The RG DDS renders at 3x without options since 2026-12-17 (`docs/architecture/06-graphics.md`,
    "Internal resolution"), and its instanced effects no longer stall the render thread (there,
    "Vertex fetch and draws"). The maintainer played that for six minutes and found it smooth.
    Savestates work in the app there since 2026-12-19 without a change to the code: the developer app
    and a built game, with the stick clicks and the menu's slots (`docs/savestate.md`, "Checked on the
    RG DDS"). The settings screen offers 3x and 3DS there and no 4:3, and the builder's window names
    both devices. The device's facts are in `docs/architecture/03-rg-ds.md`, "The RG DDS".
    The keys of that check came over adb; the maintainer played the developer app there the same day
    and found nothing wrong. The maintainer also checked the words of the builder APK on the
    device and reports on 2026-12-19 that they are in order. Not checked: a state from an RG DS on
    the device.

## 18. First page flip

18. Closed on 2026-12-17: the first page flip after a panel's mode set can be refused on the Plus,
    "Device or resource busy" on DSI-1. It ended the uncounted `kokiri` of 2026-12-16 22:04 with
    `END FAIL`, the only one of 268 kept runs. Such a flip is now tried again every 2 ms for up to
    100 ms (`app/linux/kms.cpp`, `flip_loop`). On the Plus (`v0.0.1-208-g997a783-dirty`) 40 short starts
    ended `END ok`; in the 28th the flip of frame 2 on DSI-1 was busy once and taken 2.3 ms later.
    One replay each of `kokiri`, `hyrule` and `boss` was locked. P4 passes in the acceptance round of
    2026-12-17: 19 of 19 runs clean, none with a busy flip.

## 19. Interpolation and Vulkan

19. The picture in between (`--lever 1024`, 2026-12-17): since 2026-12-17 the in-game menu's
    "Pictures a second" switches it while the game runs, 60 by default on the RG DDS and 30 on the
    RG DS and the Plus (checked on the Plus with injected keys: on at frame 4559 of the boss replay,
    off again later). Played on 2026-12-17 (the maintainer): the RG DDS started at 60, the menu
    switched 30 and 60 at once; 95 % of 27591 steps blended, 48 left out with the app behind, no
    audio silence (log `END ok` of the run). The RG DS started at 30 and switched to 60; the
    maintainer judged 60 there too slow, as on the Plus, and keeps 30 its default. It was a prototype, off by default
    (`docs/architecture/04-native-execution.md`, "Picture-in-between lever"). The app passes it on
    and queues its pictures one refresh apart. On the RG DDS a replay of a played recording showed
    59.5 pictures a second against 29.9 without it ([Performance](architecture/09-performance.md)).
    Open:
    - Particles, effects with their own vertices, texture animations and the
      HUD still change at 30 Hz. Whether that shows in motion has not been judged.
    - The Plus does not hold it (2026-12-17, replays, [Performance](architecture/09-performance.md)):
      `hyrule` 99.12 % of the top pictures on time, `boss` 93.49 % with the game at 57.1 VBlanks a
      second and 426930 audio frames of silence. The render thread is the limit, and the guest's
      own lateness check did not see it. Since then a full frame queue leaves the picture in
      between out for 8 steps: `boss` 97.14 % on time, 14136 frames of silence, 74 % of its steps
      blended; `hyrule` 99.29 %, 92 % blended (one replay each). Since then the render thread's
      CPU share is the sooner sign: `boss` 97.6 % on time, no silence, 7 pictures 2+ late;
      `hyrule` 99.7 %, about 70 % blended (two replays each). The rest of the late pictures come
      from the flip and the queue margin at one refresh apart, not from the CPU or, on the
      average, the GPU.
      The present path was changed on 2026-12-18 ([Performance](architecture/09-performance.md),
      "The present path at one refresh apart"): the app left out pictures that were in time, which
      the on-time share did not show. Steps shown at their distance: `boss` 92.2 and 97.1 % before,
      99.5 % after; `hyrule` 96.3 and 99.5 % (two replays each after). In those runs 69 % of
      `boss`'s steps and 39 % of `hyrule`'s had a picture in between. The rate changed between
      60 and 30 some 360 and 870 times in a replay, and `boss` lost 80 to 130 ms of sound
      at seconds 160 to 162. The maintainer played it on the Plus at 60 the same day
      (16 minutes, 46 % of the steps with a picture in between, no silence after the first 10 s) and
      was not bothered by the changes of rate. On the RG DDS one replay each of the recording above:
      99.47 % of the top pictures on time with the app of 2026-12-17, 99.59 % with this one.
    - On 2026-12-21 the Plus's guest took longer than a game step to draw both pictures during
      Ganondorf's lightning, even with frame slots free. It now leaves out the extra draw when
      the audio ring runs low. In `boss` from boot, silence in the 185 s window fell from
      610 ms to zero and late top pictures from 67 to 31. Long intervals and changes of rate
      remain.
      See [Sound during the lightning](architecture/09-performance.md#sound-during-the-lightning-at-60-pictures-on-the-plus).
    - In the maintainer's next Plus recording (`20261221-014917`), a full frame queue often
      held back extra pictures while there was still sound in reserve. The 60 Hz mode now
      allows them on alternate recovery steps with enough sound and CPU time. In two pairs
      of replays, the four attacks averaged 35.8 → 41.8 pictures/s and intervals of at least
      50 ms fell from nine to four. No audio loss showed in the measured fights. Sustained
      60 Hz in the lightning and a judgment in play remain open.
      See [Extra pictures during the lightning](architecture/09-performance.md#extra-pictures-during-the-lightning-on-the-plus).
    - In Plus replays of `20261221-024458`, patching the preceding command list saved
      bytes but gave no gain at the first flash. Reusing the renderer's copy and allowing
      more extra pictures averaged 45.8 pictures/s across two runs of the four attacks,
      against 43.7 in the controls, one of which throttled near the end. The prototype's
      slowest second was 40. The measured fights had no audio loss. Both panels
      matched the reference at the first flash. These were experiments only. Generating
      both lists and drawing both poses still costs time.
      See [Reusing command lists](architecture/09-performance.md#reusing-command-lists-during-the-lightning-on-the-plus).
    - The experimental Linux player on the Plus ran the first flash of recording
      `20261221-024458` with
      game logic, ALSA and both panels. Four runs per path with adaptive extra pictures gave
      38.95 top pictures/s with GLES and 37.99 with Vulkan. At 30 Hz both held the cadence
      after retaining every change and correcting early presentation. The render thread
      spent 15.94 and 10.65 ms per step respectively before presentation. The short test
      uses a fixed resource catalogue and GLES for the final panel blit. Sustained 60 Hz
      and general Vulkan support remain open. See the [player results](../tools/linux/vulkan/README.md#player-results).
    - The next Plus trial deferred the Vulkan wait across guest records without draws and
      let the guest consider an extra picture on every recovery step with sufficient audio
      and CPU time. In eight short runs per path using the same recovery rule, the upper
      panel showed 48.97 pictures/s with Vulkan and 41.66 with GLES. During the flash the
      rates were 46.78 and 39.93. There was no silence in the warm section. The fixed
      catalogue still limits this comparison to one attack. See [Idle records and extra
      pictures](../tools/linux/vulkan/README.md#idle-records-and-extra-pictures-on-the-plus-2026-12-21).
    - Direct Vulkan rendering to both shared screen images removed two separate transfer
      passes on a two-screen update. With a 4 ms queue margin for both APIs and the normal
      sound buffers, eight Plus runs per path averaged 57.33 upper pictures/s with Vulkan
      and 43.52 with GLES. During the first flash alone the figures were 56.33 and 39.87.
      Neither path inserted silence in the warm section. Vulkan still uses the fixed
      catalogue and a final GLES blit. A full fight and sustained 60 Hz remain open.
      See [Direct rendering](../tools/linux/vulkan/README.md#rendering-directly-to-the-shared-images-on-the-plus-2026-12-21).
    - Recording the next Vulkan command buffer while the GPU finishes the previous one
      reduced mean render work from 25.96 to 22.17 ms per step. Eight short Plus trials
      per arm with lighter diagnostics gave 57.94 upper pictures/s against 57.39 with
      direct Vulkan before and 45.00 with GLES. The slowest second was 55 with the new
      path. Of 440 steps, 19 lost an extra picture with a low sound reserve and 11 at
      high render CPU. Relaxing those checks gave no consistent gain. See
      [Recording while the GPU runs](../tools/linux/vulkan/README.md#recording-while-the-gpu-runs-on-the-plus).
    - In the Plus Vulkan spike, direct register stores and reuse of decoded draw state
      reduced render CPU from 12.30 to 11.59 ms on the same regular flash records.
      Eight runs per path gave 57.80 upper pictures/s against 56.57 for the previous
      Vulkan path and 45.45 for GLES. A separate mesh stream reduced CPU further to
      10.87 ms but delivered 57.39 pictures/s. Keep the simpler quickstate path for
      comparisons. Its 28 missing intermediate poses in 440 steps all coincided with
      low sound reserve. Sustained 60 Hz with sound remains open. See
      [Graphics command processing](../tools/linux/vulkan/README.md#processing-fewer-graphics-commands-on-the-plus).
    - The Plus Vulkan spike now holds 60 Hz through the first boss attack. Eight
      matched runs showed all 880 upper pictures one refresh apart and all 440 lower
      pictures two apart. No inserted silence or ALSA xrun occurred in any complete
      run. The previous Vulkan path gave 57.74 FPS, GLES 45.07. Reserve one frame
      slot while the DSP is ahead and fill it directly. The first PCM write now
      waits for 22 blocks (148 ms on average). There were still ten longer upper
      intervals during startup across eight runs. Keep this experimental. The fixed
      catalogue in these short tests covered one attack. See
      [Pacing on the Plus](../tools/linux/vulkan/README.md#pacing-the-guest-renderer-and-audio-on-the-plus).
    - The Vulkan prototype now covers the recorded Ganondorf encounter from
      the introduction through victory on the Plus. The previous 22-block
      reserve gave 59.86 and 59.88 upper FPS. In the first 24-block run all four attack
      windows reached 60, but the full run averaged 59.90 and the slowest
      second had 54 new pictures. Ten extra poses were withheld at the
      audio floor around records 13493 and 15813. Repeating the same setup
      with CPU cooling active in 101 of 157 samples gave 59.71 FPS and
      a low of 51. CPU share alone cost 29 poses. All six full runs
      consumed 32162 DSP blocks each with zero inserted silence or xruns.
      See
      [Full encounter](../tools/linux/vulkan/README.md#the-complete-recorded-ganondorf-encounter-on-the-plus).
      The resource catalogue is recording-specific. The last scale and
      blit still use GLES. Check perceived sound delay and longer hot runs
      before considering any change to the player.
    - On a warm Plus the Vulkan state table and texture page filter cut
      mean render CPU per regular record from 7.30 to 7.04 ms in the full
      Ganondorf replay. The combined runs delivered 59.88 and 59.82 upper
      FPS. The slowest seconds had 54 and 51 pictures. The guest withheld
      only one extra pose per run due to render CPU alone. Both runs still
      lost seven extra poses at low audio reserve in records 15750–15989.
      No audio dropouts were logged in any of nine complete runs. See
      [Hot CPU runs](../tools/linux/vulkan/README.md#hot-cpu-runs-on-the-plus).
    - On the Plus the longest gap between DSP writes rose from 19.59 to
      31.79 ms around 15750 despite a lower mean frame wait. The 40 ms
      ALSA buffer gave 59.90 and 59.91 upper FPS over the full encounter
      with 54 pictures in the slowest second. At 30 ms the two runs gave
      59.87 and 59.86 with lows of 54 and 51. All four had clean audio
      counters. Peak temperature reached 67.50 C without sampled CPU
      cooling. Keep 40 ms and the eleven-block rule. Releasing the guest
      earlier can fill the last frame slot and hurt the next attack.
      See [Frame waits](../tools/linux/vulkan/README.md#frame-waits-and-dsp-writes-on-the-plus).
    - On the Plus the late Ganondorf state showed about 16 ms spent
      publishing the record before a low-reserve decision, against
      7.7–7.8 ms before a ready decision. Mixing and writing took only
      about 0.55 ms. Extending write tracking along recent command
      lists gave 59.89 and 59.88 upper FPS over the full encounter,
      with 17 and 18 double intervals against 61 and 52 in this build's
      controls. Both runs reached 60 FPS in all four attack windows.
      The worst seconds still had 54 and 52 pictures. All five full
      runs had clean ALSA counters. The earlier controls already reached
      similar rates. This meets the maintainer's current target of
      98–99% of 60 FPS on average for this recording. Keep the change
      experimental. A sustained 60 Hz and general Vulkan support remain
      open. See
      [Guest work](../tools/linux/vulkan/README.md#guest-work-before-the-next-dsp-write-on-the-plus).
    - The separate [Vulkan player](../tools/linux/vulkan/README.md#free-play-on-the-plus)
      on the Plus starts from boot without a captured catalogue or an input script.
      The two panels showed the title and Start prompt with live input devices open.
      The recorded Hyrule run from boot through guest frame 10300 averaged about
      57.6 upper FPS including transitions. It logged 2.36 s of inserted silence
      with a partially warm Mesa cache. Shader compilation on first visits
      and general attachment sampling remain open. On 2026-12-23 the regular
      Plus package gained Vulkan and [savestates](../tools/linux/vulkan/README.md#savestates-on-the-plus-2026-12-23).
      At 30 FPS all 201 repeated frames matched on each screen. At adaptive
      60 FPS seven upper frames differed after a rewind. Requesting every
      eligible intermediate pose reduced the difference to two frames.
      A new guest starts without the preceding camera and model history.
      GX TextureCopy
      now resolves pending and retained RGBA8 colour sources on demand.
      The [Plus measurements](../tools/linux/vulkan/README.md#gx-4-colour-readback-on-the-plus)
      cover the eight routes and the ending from boot. The ending now passes
      the former STOP at 90765. Audio still breaks up during sepia and the
      first shader miss near 100678 coincides with a guest timeout. Compare
      the in-player GLES framing at 91200 with the standalone GLES replay
      and Vulkan, which agree on the full courtyard. The copied bytes
      match their respective sources on both backends.
      The maintainer played twice on the Plus (2026-12-21, recordings
      `20261221-232353` and `20261221-232821`). Both runs ended cleanly.
      The first stuttered and the second felt much smoother. The sink inserted
      14.88 s and 2.49 s of silence respectively (714188 and 119478 frames
      at 48 kHz). The inputs differed. These logs do not measure displayed
      FPS or attribute the stalls to shader compilation. A [controlled boot replay](../tools/linux/vulkan/README.md#pipeline-preparation-on-the-plus-2026-12-22)
      of the first input reduced pipeline creation from 17.86 s to 0.06 s
      with a warm Mesa cache. Preparing 77 variants before play took
      19.21 s cold and avoided silence through guest frame 720.
      [Full routes](../tools/linux/vulkan/README.md#full-routes-with-the-combined-list-on-the-plus-2026-12-22)
      with 228 variants prepared on two workers had no inserted silence
      on the personal runs, Hyrule or Boss and 8.4 ms on Kokiri. The first
      cold run spent 35.61 s preparing. All three reference runs per
      scene completed. Kokiri and Hyrule held at least 58.8 FPS on average
      in each run. Both personal routes and Boss
      still missed 58.8 displayed FPS. Check the remaining long intervals,
      coverage outside these captures and the guest startup timeouts seen
      while recording the baseline. Verify the panel progress text in play.
      The [Boss Rush replay](../tools/linux/vulkan/README.md#boss-rush-and-local-shader-snapshots-on-the-plus-2026-12-22)
      added 142 variants. Preparing all 370 eliminated live compilation
      on the seven recorded routes. Boss Rush improved from 57.42 to
      58.87 upper FPS warm and from 36.85 s to 76 ms of inserted silence.
      Check repeated GPU fence waits near guest record 64100, the cold
      app timeout, the remaining sub-58.8 FPS routes and unseen effects.
      The local material walk reproduced all 249 sources. Automatic
      selection of fixed states and vertex layouts at import remains open.
      The subsequent [manual holdout](../tools/linux/vulkan/README.md#manual-holdout-20261222-121725)
      added 12 variants using nine more fragment sources from the same
      walk. The [ROM recipe experiment](../tools/linux/vulkan/README.md#rom-recipe-experiment-on-the-plus-2026-12-22)
      predicted 224/228, 139/142 and 12/12 before further template work.
      The extended catalogue covers 378/382, but the 768-job boot selection
      covers only 187. [Warming the rest in Mesa](../tools/linux/vulkan/README.md#complete-rom-catalogue-replays-on-the-plus)
      avoided in-play shader compilation on cold Kokiri and Boss Rush
      and six warm routes, including the menu and song replay.
      [Host fragment compilation and four workers](../tools/linux/vulkan/README.md#shorter-cold-preparation-on-the-plus)
      reduced cold preparation from about 197 s to 153–157 s and warm
      preparation from 3.6 s to 3.3 s. Sharing fog variants took 77 s
      but reduced gameplay FPS. Keep the original shaders. Reduce cold
      driver time further, recheck Boss Rush (58.787 FPS) and the menu
      replay (-0.312 FPS), check the four unpacked misses and verify inventory and song effects
      visually before changing the installed player. Investigate the
      203.5 ms wait around records 11434–11495 separately.
    - On 2026-12-23 the regular USA Vulkan package gained
      [on-device preparation](../tools/linux/vulkan/README.md#release-preparation-on-the-plus).
      The first 1801 Kokiri records at 30 FPS went from 11.994 s to 38 ms of inserted
      silence with empty caches. Preparation took 176 s cold and 5.2 s warm.
      At adaptive 60 FPS the same startup went from 12.054 s of silence to zero
      with 181 s of preparation. Top frames 50 and 968 were still late. Check the
      guest delay at 945 and the late pictures at 50 and 289, reduce cold preparation
      time and check those windows across starts.
    - [Nine full release replays](../tools/linux/vulkan/README.md#full-release-replays-with-one-cache)
      on the Plus at adaptive 60 FPS (2026-12-23, 649e12e) completed with one
      shared cache, empty at Kokiri. No queue timeouts. Kokiri, Hyrule and
      Boss Rush reached 58.8 upper FPS. Six routes fell short. Of 1.992 s of
      inserted silence, 1.564 s came from the ending.
    - [Combined Plus check](../tools/linux/vulkan/README.md#combined-plus-check)
      on 2026-12-23. Keep both layouts of a resident Vulkan state and reserve
      texture storage before the first insert. Kokiri's three original
      audio gaps disappeared. A 166.7 ms upper interval with 26.19 ms of
      silence at 19658–19715 recurred as a shorter pause without audio loss.
      [Kokiri at the save](../tools/linux/vulkan/README.md#kokiri-at-the-save)
      on 2026-12-23 showed a 91.13 ms trace write in the preceding flip
      handler. The log thread now writes both live Vulkan traces. Two
      short repeats and a cold full replay had no long interval or
      silence at the save. This affects traced play only. The cold run
      still had 22 long upper and 25 long lower intervals elsewhere.
      Check the draw cost at 50 and 968 separately.
      At 22 blocks the Vulkan player now needs 16 for an intermediate pose.
      The fifth percentile of the reserve rose from eight to 14 blocks on
      the short 232821 replay. The full route still reached only 55.15 FPS
      and Ganondorf 57.61. Measure render work and the time waiting for the
      next display at 11601–13600 before changing the reserve again.
    - [P1 rate](architecture/09-performance.md#the-ship-gate-on-the-rg-ds-plus)
      passed on 2026-12-23 with `444233a`, Vulkan 2× at 30 FPS on the charger
      (`build/plus-runs/accept/20261223-175431-rate/p1.txt`). The isolated
      replays used the P6 shader caches and one uncounted warm-up per scene.
      The maintainer accepted 99% on time per panel outside transitions.
      Rejudging the same logs gave 9/9 passes, up from 3/9 under the
      earlier rule. The lowest share was 99.65%. Three frames were two
      or three refreshes late on both panels in every repeat of their
      scene. The app attributed all three to rendering. Further work on
      parse and draw time is optional. Use short replays at Kokiri 12559
      (55.7–56.5 ms combined) and boss 5108 and 6326 (49.9–52.9 ms).
      Both panels were on time around Kokiri 19674 in all three repeats.
      All 12 runs ended with END ok, no omitted draws, timeouts, silence,
      underruns or xruns. Available memory stayed at or above 378 MiB
      in 323 samples. CPU and GPU frequency ceilings stayed unchanged.
    - [P6 played run](architecture/09-performance.md#the-ship-gate-on-the-rg-ds-plus)
      passed on battery on 2026-12-23 with the Plus Vulkan player at
      `444233a`, 2× and 30 FPS (`build/plus-runs/20261223-172824-accept-played`).
      Cold preparation took 183.52 s. The maintainer reported no issues
      during 18 min 58 s of play. The game ended with END ok, no omitted
      draws, timeouts, underruns or xruns. Available memory stayed at or
      above 327 MiB in 131 samples. No sample showed throttling.
      During play the battery fell from 80% to 70% at 5.11 W on average
      with both panels at full brightness for 112 of 113 samples.
      The mean current gives about 3.2 hours at 4247 mAh. This run had
      no per-flip trace. The automated cold-start result in the combined
      report still comes from an earlier build. See point 2 for manual P5 acceptance.
    - The Vulkan ending replay completed all 117590 records. The maintainer
      has deferred work on the sepia reads and the inverted RGB shader near
      frame 100678 as long as the ending still runs to completion. Keep the
      full ending replay as a regression check.
    - Closed on 2026-12-18: on the RG DDS the bottom screen, which has a new picture every second
      VBlank, showed one in twelve of them a refresh late and as many early at 60. Android queued
      each one refresh after the last, a refresh that had passed; its distance in guest VBlanks now
      counts there too (`app/jni/app.cpp`, `queue_spacing`). The same replay: 83.2 % of the bottom's
      pictures on time before, 99.47 and 99.53 % after; the top's 99.59 and 99.79 % (twice).
    - The RG DS does not hold it either (played and replayed on 2026-12-20, [Performance](architecture/09-performance.md),
      "The RG DS at 60"): 2.2 and 3.6 s of silence in 5 minutes, 0.05 s at 30. The rule's 90 % is out of reach there;
      70 to 75 % is the first thing to try, with two replays or more a setting. Recording `20261220-013112`.
    - The limits for a cut and a jump come from the boss recording alone.
    - EUR and JPN now offer interpolation (2026-12-24). The draw call and VBlank
      counter match USA Rev 1 in both images ([Native execution](architecture/04-native-execution.md#picture-in-between-lever)).
      On the Plus with GLES at 2×, sound on and `fps=60`, a warm boot with no
      input (10 s warm-up, 15 s measured) went from 30.00 FPS in both regions
      on v0.0.3 to 55.40 EUR and 59.93 JPN with the new guest. Both controls
      with `fps=30` measured 30.00 FPS. Two 60 s windows at `fps=60` with
      the same warm-up (EUR then JPN, reversed on repeat) measured 59.88 and
      59.35 FPS for EUR, 49.68 and 56.31 for JPN. The guest skipped 727 and
      348 extra pictures due to backlog across the two 70 s JPN runs.
      All warm windows had zero audio underruns, though the full runs
      included startup silence. The first cold EUR window had 181 ms of
      silence. Gameplay and Android device checks remain open.
    - Random effects such as the lightning's flicker run faster.

## 20. Voice buffers

20. Closed on 2026-12-17: Link fell silent (the maintainer, played on the RG DDS). After a short L
    press Link made no sound with the sword any more until the game was loaded again. Fixed in
    `runtime/hle/ipc_dsp.cpp`; the maintainer played the fixed build on the RG DDS the same evening
    (recording `20261217-204500`) and Link kept his voice after L.
    - Cause: when a voice's last buffer ended, our DSP did not flag a new buffer id, so the game
      never took the buffer off its list, and a sound that waits for its sample's end never ended.
      Link's voice player holds 2 sounds. Two voices of priority 65 that never ended filled it
      (ids `0x0100055E` and, from the L press, `0x0100052E`), and it refused the sword's voice,
      priority 64. The DSP now reports buffer id 0, flagged, at the end
      ([Audio](architecture/07-audio.md), "What the port does").
    - Measured on the host with the recording `20261217-173622` (35600 frames, RG DDS, marks at
      30437, 30623 and 34810). The anchors and the 59 sword swings are the same before and after.
      Voice starts in frames 29292-30700: 0 before, 11 after; 34514-35600: 0 before, 8 after. Inputs
      set active again without a buffer: 199417 before, 0 after.
    - ASSUMPTION: a 3DS reports id 0 with the flag there. It is read from the game's code, not seen
      on a 3DS; the comment at the place says what would prove it wrong.
    - Other sounds that waited for their sample's end now end as well. Nobody has listened for one
      that stops too early; the RG DS and the Plus have not played the fix. A savestate made before
      it keeps the sounds that hung in it.

## 21. Button mappings

21. L2, R2 and the d-pad's left and right have work since 2026-12-18 (branch `button-map`): item slots
    I and II, the Iron and the Hover Boots, changed on the menu's page "Controls"
    (`docs/architecture/08-boundary-and-app.md`, "Keys of the port"). Checked on the host with the
    100 % save on both guests (`docs/architecture/04-native-execution.md`, "The boots on the d-pad").
    On the RG DS (2026-12-18, the developer app, presses put into the joypad's event device with
    `sendevent`): the boots on, changed and off, L2 and R2 on their slots and L2 on the Ocarina,
    the menu's page, and a change there at once in play.
    The maintainer then played it on the RG DS (2026-12-18, the 100 % save) and reports that all of it
    works.
   On the RG DS Plus (2026-12-20, issue #1, injected evdev events), opening the menu with a finger
   down stopped the guest at frame 203 with a released touch at (160, 120). With the coordinates
   cleared on menu entry, the guest read a release at (0, 0) for the finger, L2 (slot I) and R2
   (slot II). Each stayed released through resume until a fresh press. All three menu transitions
   ran to END ok in one run, 1501 frames, no guest or PICA STOP (`build/plus-runs/issue1-f01`).
   Open:
   - The boots on the d-pad and changing the mappings in play still need a check on the RG DS Plus.
    - The d-pad's up and down are free.
    - EUR and JPN have no address for the boots' hook; L2 and R2 work there.

## 22. Ending

22. Fixed on 2026-12-19, not yet played on the Plus: the game's ending ran at about half speed there
    for some 30 s, with 12.9 s of silence in the maintainer's played run (recording
    `20261219-154903-card-played`, guest frames 90766 to 91690, 60 pictures). It is the last picture,
    the castle courtyard that turns sepia. At every step the game copies the top screen's colour buffer
    into a texture and draws with that copy. The copy ran on the CPU and read the depth buffer back
    too, which nothing there needs. 30 pictures were slow as well (68 % of real time). The copy now
    stays in GL, and the same replay keeps real time there at 30 and at 60 without silence
    (`docs/architecture/09-performance.md`, "The ending in sepia").
    Open:
    - The maintainer has not seen it on the Plus. On the RG DS and the RG DDS they watched it
      (2026-12-19) and found nothing wrong.
    - The four bursts of silence at 60 in the earlier fight were reproduced on 2026-12-21.
      With the audio check of point 19 off and on in the same Plus build, silence in the
      240 s window went from 1.29 s to zero and late top pictures from 123 to 38. The third
      burst still has an 81 ms frame interval near guest frame 14347. At 30 there was no
      silence in the earlier replay.
    - The replay at 60 before the change throttled the CPU for nearly all of its 26 minutes (1104 to
      1800 MHz, 68 to 71 °C), on the charger and at full brightness. The replays of P2 at 30 never did.

## 23. Vertex cache

23. Since 2026-12-19 a draw copies its indices and vertices only when the stream buffers do not hold them
    any more (`docs/architecture/09-performance.md`, "Vertex data kept"). On the Plus the render thread
    has 12 to 16 % less to do in three replays at 30 pictures, on the RG DS 5 to 7 % in two.
    Open:
    - The maintainer played it on the RG DDS for 6 minutes (2026-12-20, 60 pictures) and found nothing
      wrong, and on the RG DS for 5 minutes at 60: no picture error, but sound and picture stutter, as without
      it (point 19, "The RG DS does not hold it either"). On the Plus it has only run in replays.
    - The gain on the RG DDS is not measured. The first 90 s of `hyrule` at 60 pictures (2026-12-20) ran
      there at 59.3 pictures a second without silence.
    - The RG DS at 60 pictures loses sound in the lightning of `boss`: 0.39 and 0.31 s with it, 0.15 to
      0.28 s in three replays without. Whether it adds to that is not settled. 30 is the default there.
    - The Plus has run at 60 pictures with it (point 19). The gain from the cache alone at
      that setting has not been measured.

## 24. Display clock after loading

24. Fixed on the RG DS Plus on 2026-12-21. Loading an earlier savestate slowed `kokiri` for
    about 30 s and the title without an input script for over a minute. The display clock kept
    the previous guest's frame number and the distance wrapped around on both screens.
    Each new guest now starts with a fresh display clock. In `kokiri`, seconds 10–20 after
    the load went from 71.0–75.6 to 204.4–204.7 audio frames a second (real time).
    See [The first picture after loading a savestate](architecture/09-performance.md#the-first-picture-after-loading-a-savestate).
    The RG DS and RG DDS share this code. Neither was measured for this change.

## 25. Android signing

25. Closed on 2026-12-20 (issue #11). The v0.0.2 builder key was unavailable locally.
    The maintainer chose a dedicated release signer from v0.0.3 onward. On the RG DS,
    Android refused an update from the published v0.0.2 with INSTALL_FAILED_UPDATE_INCOMPATIBLE.
    After a fresh install, a second clean v0.0.3 build updated the first in place with
    unchanged first install time and data directory inode. See the README for migration
    and `docs/toolchain.md` for the public fingerprints and release procedure.

## 26. Android Vulkan

26. [Android Vulkan](architecture/12-vulkan.md#preparation-on-android) on 2026-12-23.
    The RG DS completed a 78 s window of `sword.input` at 2× with 29.82 FPS on
    average, 2,323 new pictures displayed per panel, one audio underrun in
    the window and no guest or app timeout. Check longer gameplay, savestates
    and the upper panel differences against GLES. The RG DS also ran the title
    through frame 1500 with 3× attachments and its 32-bit guest on 640×480
    surfaces.
    On 2026-12-24 the RG DDS started the launcher build at 3× with its 64-bit
    guest and interpolation enabled after the vertex format fix. Preparation
    took 158.12 s and saved 39,987,480 bytes of driver data. Both displays
    showed the game with the 100 % save. SurfaceFlinger reported 982 upper
    intervals in 17.193 s (57.1 FPS) and 567 lower intervals in 19.191 s
    (29.5 FPS) during a short live sample. A second sample during play had
    1,018 upper intervals in 16.944 s (60.08 FPS) and 572 lower intervals
    in 19.174 s (29.83 FPS).
    A sustained 60 FPS rate in demanding scenes and warm launch time still
    need controlled measurements.
