# Open points

What is known to be open, as of 2026-12-13 unless a point names a later date. `CLAUDE.md` points
here.

1. The Plus shows 26 to 28 pictures a second in the boss fight and on Hyrule Field. About one
   picture in ten comes a refresh late; the verdict tool names the app's swap.
2. A first start with empty shader caches waits about 50 seconds behind the progress text
   (26.8 s of links, 23.0 s for the two vertex programs), then plays without a freeze. That is
   a replay's result; the maintainer has not played a first start on the device yet.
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
   default. The option stays. The maintainer played the top at 1024x576 on 2026-12-14
   (`--native 1 --render 1024x576:640x480`): fine except in the boss fight's lightning, which
   lagged. The in-game menu offers the top screen's size as a setting since 2026-12-14
   (800x480, 1024x576, 1024x768); it takes effect at the next start.
5. The Plus has no motion sensor, so there is no aiming by motion on it. Measured on the device
   on 2026-12-14: no chip answers on I2C buses 0, 2 and 5, and none on the free I2C-capable
   pins (GPIO1_A0/A1, GPIO2_B1/B2, GPIO0_B5/B6), which carry no pull-ups either. The RG DS
   has its sensor on bus 2 at 0x68.
6. The RG DS needs a check that it still behaves as before.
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
   and 0.49 % with the new one (`docs/architecture/07-audio.md`). The stall is the GPU's fill:
   the same replay counted 0.19 % silence with `--smooth 0` and none at 1x (`--native 0`). Open:
   how the picture gets cheaper in those moments, and whether the menu's smoothing stays a
   setting a player can pick.
