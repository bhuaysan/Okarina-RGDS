Okarina for BananaOS (Anbernic RG DS)
=====================================

Okarina plays Ocarina of Time 3D from your own decrypted card dump. This folder
holds no game data.

1. Copy this folder "okarina" to the card's data partition, so that it is
   /data/okarina (the folder "okarina" next to "roms", "saves" and "banana").
2. Put your decrypted dump (.cci or .3ds; USA, Europe or Japan) into
   /data/roms/3ds. Encrypted dumps, .cia and .cxi files do not work.
3. Once, over SSH or the menu's terminal:  sh /data/okarina/install.sh
   This adds two lines to the [3ds] section of /data/banana/systems.conf
   (your other settings stay; the old file is kept as
   systems.conf.before-okarina). Restart the handheld.
4. Open the "Nintendo 3DS" shelf and start the game.

The first start checks the whole dump and takes a few seconds longer; later
starts skip that. Hold the home key for 1.5 seconds to go back to the menu
(save in the game first).

Where things are:
  /data/okarina/<build>/save   your saves (<build> names your game's version)
  /data/okarina/logs           the log of the last two starts; if the game does
                               not start, its last lines say why
