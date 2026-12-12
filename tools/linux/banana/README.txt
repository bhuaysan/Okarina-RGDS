Okarina for BananaOS (Anbernic RG DS)
=====================================

Okarina plays Ocarina of Time 3D from your own decrypted card dump. This folder
holds no game data.

On a computer, with the handheld's card in it (or over the network share):

1. Copy this folder "okarina" to the card's data partition, so that it is
   /data/okarina (the folder "okarina" next to "roms", "saves" and "banana").
2. Put your decrypted dump (.cci or .3ds; USA, Europe or Japan) into
   /data/roms/3ds. Encrypted dumps, .cia and .cxi files do not work.
3. Copy "Install Okarina.sh" and "Uninstall Okarina.sh" from this folder into
   /data/roms/3ds as well.

Then on the handheld:

4. Open the "Nintendo 3DS" shelf and start "Install Okarina". The menu goes
   away for a moment and comes back: this adds two lines to the [3ds] section
   of /data/banana/systems.conf (your other settings stay). What it changed
   is noted in systems.conf.okarina-state beside it, for "Uninstall
   Okarina": leave that file there. The first install also keeps a copy of
   your old file as systems.conf.before-okarina (only for you).
5. Open the "Nintendo 3DS" shelf again: your dump is on it. Start the game.

If the dump is not on the shelf after step 4, look into
/data/okarina/logs/install.log: its last line says what happened. If it
says the lines were added, restart the handheld (Settings, press Y for
Power, then Restart).

To take Okarina off the shelf, start "Uninstall Okarina" from the same shelf.
It takes out what the install changed (the rest of systems.conf, and a pick
or extension you set since, stays) and restarts the menu. Your saves stay in /data/okarina (below): copy them away
before you delete that folder.

The first start checks the whole dump and takes a few seconds longer; later
starts skip that. Hold the home key for 1.5 seconds to go back to the menu
(save in the game first).

Where things are:
  /data/okarina/<build>/save   your saves (<build> names your game's version)
  /data/okarina/logs           the log of the last two starts; if the game does
                               not start, its last lines say why
  /data/okarina/logs/install.log   what "Install Okarina" and "Uninstall
                               Okarina" did, one line each time
