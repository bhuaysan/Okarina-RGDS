# Open points

What is known to be open, as of 2026-12-13 unless a point names a later date. `CLAUDE.md` points
here.

1. The Plus fails its rate criterion P1 by one picture (2026-12-15, the installed
   `v0.0.1-171-ga461c07-dirty`, `docs/architecture/09-performance.md`, "The result on the RG DS
   Plus"). `kokiri` and `hyrule` are locked in 3 of 3 replays each, `boss` in none of 3. There
   guest frame 5109, about 85 s into the recording, comes 3 or 4 refreshes late on both panels
   in every run: that second uploads 41 textures (52-54 ms) and loads 4 shader binaries (5-6 ms).
   As a whole `boss` is 99.82-99.94 % on time at 29.85 pictures a second. The 26 to 28
   pictures a second seen on 2026-12-13 are gone in both scenes.
2. A first start with empty shader caches waited 13 s behind the progress text on 2026-12-15,
   then played locked (P5 passes; it was about 50 s on 2026-12-13). The text still says "about
   half a minute". That is a replay's result; the maintainer has not played a first start on
   the device yet.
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
5. The Plus has no motion sensor, so there is no aiming by motion on it. Measured on the device
   on 2026-12-14: no chip answers on I2C buses 0, 2 and 5, and none on the free I2C-capable
   pins (GPIO1_A0/A1, GPIO2_B1/B2, GPIO0_B5/B6), which carry no pull-ups either. The RG DS
   has its sensor on bus 2 at 0x68.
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
7. The in-game menu (`docs/architecture/08-boundary-and-app.md`, "The menu") was checked on the
   Plus on 2026-12-14 with replays and injected key presses: opening, the settings, a screenshot,
   a save to a slot, a load from it and the quit. The maintainer used it at the device the same
   day and found nothing wrong; the counter switched on from the menu showed at once, the
   menu came back after the lid was closed and opened, and the line over the game after a save
   appeared.
   On the RG DS the key opens the menu since 2026-12-14. The maintainer used it there the same
   day: it works, a save and a load too; the system's focus move at the key shows but does not
   disturb. Open: the brightness on the RG DS (an app reaches the bottom panel only), touch in
   the menu, a picture per slot.
8. The game's language can be chosen since 2026-12-14: "Game language" in the in-game menu on
   both handhelds (`settings.txt`, at the next start), and `lang` in both builders for the RG DS
   (`docs/builder.md`). On the Plus, two replays of the Kokiri recording (2026-12-14, 20173
   frames each, both END ok): without `settings.txt` the guest says `title US language 1`, with
   `language=2` `title US language 2` ("language fr, the menu's choice"). Open: the menu entry
   used at the device, the text on the panels seen in French, and the RG DS (builder's `lang`,
   device language). The Plus's dump is the USA version (English, French, Spanish), so a German
   game needs a European dump.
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
   Open:
   - The GPU is still at its limit in the lightning (the render thread waits 248-406 ms a
     second in `eglSwapBuffers` there), so the margin is small: the played run and its replay
     each lost about 25 ms of sound in one such second, which the maintainer did not hear.
   - BananaOS throttles the CPU at 70 °C and the fight ends at 66-70 °C
     (`docs/architecture/09-performance.md`, "The RG DS Plus"). A replay throttled to a mean
     of 1635 MHz counted no silence; one down to 1104 MHz counted 234 ms in the seconds with
     11500-12800 draws. What the temperature is after a long played session is not measured.
10. Shaders linked in play on the RG DS. The fight against Ganondorf links none any more, seen on the
   device (2026-12-15): the list holds the three fragment programs that linked in play 12 s into its
   recording (about 100 ms each on the render thread, 0.33 s of silence), and the eleven more that
   the sweeps and replays met.

   The first start on Android links the list's pairs before play (`docs/architecture/06-graphics.md`,
   "The program list, linked before play"). The same recording, replayed by the developer app (`--ei profile 1`):

   | Run (2026-12-15) | Pairs linked in play | Seconds of the fight under 58 guest frames | Silence after the first 10 s |
   | --- | --- | --- | --- |
   | before, the maintainer's played run | 64 | not logged | 16.1 s in all |
   | before, first replay, the cache kept from the played run | 54 | 38, down to 36 | 18.5 s |
   | after, a first start with 2124 pairs from an empty cache (16.9 min), then the replay | 3 | none | 0.49 s, 0.46 s of it in seconds 12 and 16 |
   | after, the replay again | 0 | none | 0.02 s |
   | a first start with 1172 pairs and the 14 programs from an empty cache (9 min 23 s), then the replay | 0 | none | 0.10 s, in seconds 12, 15, 16, 85 and 134 |

   The 0.10 s is not from links. What it is from is not measured.

   With every pair there, the busiest second of the fight had 14424 draws in 234 ms of GL calls
   (16 µs a draw) and 62 guest frames.

   Not done: the shader cache keeps the binaries that an older build made. Their keys hold the
   GLSL text, so a changed translation leaves the old files behind. With 1172 pairs the cache
   is 51 MB a build.

   The first start's time can be skipped with a cache pulled from a device (`docs/builder.md`, "The
   shader cache in the APK"): 5.4 s on the RG DS (2026-12-15). Only the builder on the PC can pack
   one. Open: the first start of a player who has no such cache still takes the whole time.

11. The Plus fails its heat criterion P2 for the same picture as point 1, not for heat
   (2026-12-15). In both chains, on the charger and on battery, round 2's `hyrule` is locked and
   its `boss` is not: 99.92 and 99.73 % on time, one picture 2 or more refreshes late on each
   panel. The CPU sensor reached 64.4 and 63.9 °C in 26.6 minutes and nothing was throttled.
   `boss` in round 1 on the charger had the worst minute of all runs, 98.90 % on time on one
   panel; no other run repeated it (99.42 % or more).
12. In the maintainer's played run on the Plus (2026-12-15, 34 minutes, nothing wrong at the
   device) the app's RSS rose steadily from 106 MB after two minutes to 132 MB at the end, and
   the available memory fell from 503 to 472 MB. The floor of P3 is 256 MB, so a session of that
   length is far from it. Not known: what grows, and whether it stops.
13. Morpha's room on the Plus linked two fragment programs in play that the program list did not
    hold: `dff36a5e5b476d27` took 1955 ms and `92fcf5dac85a0ed2` 25 ms (the hashes of their GLSL,
    2026-12-15, the first `python3 tools/boss.py start morpha`). The run counted 109690 frames of
    silence, the other seven boss rooms 20410-22330. The list holds both now, with the programs of
    point 10. Open: the same start on the Plus with an empty cache, which should link neither in
    play. The runs stood where Link enters each room; the fights were not played, so they may link
    more.
14. The first start on Android links 1172 pairs since the instanced ones are only those seen
    (`docs/architecture/06-graphics.md`, "How many of the pairs the game draws"). Open: whether a
    player meets an instanced pair outside the 94. It would link in play on the pair thread, and the
    app's log names it.
15. Runs played at random from a new game end in a data abort at pc 0x003EF278 (address 0x98C, lr
    0x00461794) in scene 62 and, three times each, scene 60: 47 as a child and 41 as an adult (2026-12-15, `scene-sweep.py run
    --every --random 11` and `12`, 1800 frames, the village base). The same scenes stand 300 frames
    without it, and the 100 % save's random runs did not meet it. Open: whether it is the sweep's
    forced entrance or a fault a player can reach.
