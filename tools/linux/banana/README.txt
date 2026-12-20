Okarina for BananaOS (Anbernic RG DS)
=====================================

Okarina plays Ocarina of Time 3D from your own decrypted card dump.
Okarina.sh holds no game data.

1. On a computer, copy Okarina.sh and your decrypted dump (.cci or .3ds;
   USA, Europe or Japan) into the folder roms/3ds on the handheld's card
   (/data/roms/3ds).
2. On the handheld, open the "Nintendo 3DS" shelf, start "Okarina" and
   press A when it says it is installed. The menu restarts.
3. Start your game from the "Nintendo 3DS" shelf.

The first start of the game checks the whole dump and takes a few seconds
longer. Hold the home key for 1.5 seconds to go back to the menu (save in
the game first).

If Okarina cannot play a file (an encrypted dump, a .cia or .cxi file,
another game, a version it does not know), starting it says why on the
screen.

Updating: copy the newer Okarina.sh over the old one in roms/3ds and start
"Okarina" again. Your saves stay.

Uninstalling: start "Okarina" and press Y. This takes Okarina off the shelf
and removes its programs; your saves stay in /data/okarina (copy them away
before you delete that folder). Delete Okarina.sh from roms/3ds as well, or
start it again to put Okarina back.

Where things are:
  /data/okarina/LICENSE        the GNU GPL
  /data/okarina/THIRD-PARTY.txt   runtime library notices
  /data/okarina/<build>/save   your saves (<build> names your game's version)
  /data/okarina/logs           the log of the last two starts; if the game does
                               not start, its last lines say why
  /data/okarina/logs/install.log   what each start of Okarina did, one line each
  /data/banana/systems.conf    Okarina adds two lines to its [3ds] section;
                               systems.conf.okarina-state beside it notes them
                               for the uninstall (leave it there)
