Okarina for BananaOS (Anbernic RG DS Plus)
==========================================

1. Download Okarina.sh. It contains no game data.
2. On a computer, copy Okarina.sh and your own decrypted game file (.cci
   or .3ds, USA Rev 1, Europe or Japan) to roms/3ds on the handheld's
   card. Leave 256 MiB free after copying for setup and initial caches.
3. On the Nintendo 3DS shelf, open Okarina. Press A for Install & Play.
   Keep the device on while it checks your file and prepares graphics.
   The game starts automatically.

Use L and R to choose between compatible files. X changes the launcher
language. B cancels. Change the game language in the in-game menu.
On later starts, open Okarina again. You have two seconds to change
options before the last game starts. Press A to skip the wait or
SELECT to pause automatic start.

Save in the game and hold Home for 1.5 seconds to return to the menu.

On the RG DS Plus the standard package uses Vulkan for the USA game at
the default size. Other regions and custom sizes use GLES. To select
GLES, put the word gles in /data/okarina/renderer.txt. Remove that file
to return to automatic selection. The private Vulkan driver and its
notices are in /data/okarina/vulkan. Allow several minutes for the first
Vulkan start to prepare graphics from your game. Later starts reuse the
cache. A new effect can still cause a short pause.

Open the menu with the Anbernic button to save or load a slot. Press
both sticks to quick-save. Hold SELECT and press both sticks to load.
Wait for the Saved message before turning off the device. Vulkan loads
GLES states. A state saved with Vulkan needs Vulkan to load again.
Keep using the game's own save function as well.

If no game appears, check the folder, file format and region. Encrypted
files, .cia and .cxi are unsupported. Leave the game file on the card.

To update, replace Okarina.sh in roms/3ds and open Okarina. Confirm the
version change with A. Your saves stay.

To uninstall, open Okarina and press Y before automatic play. Press A
to confirm or B to cancel. Delete Okarina.sh to remove the shelf entry.
Your saves stay in /data/okarina. Back them up before deleting that folder.
On older installations, BananaOS may still show the old shelf entries
until the next reboot.

Files in /data/okarina
  LICENSE and THIRD-PARTY.txt   license and runtime library notices
  <build>/save                  saves for each game version
  logs/install.log              installation and error messages
  logs/import-last.txt          last file check
  logs/okarina-*.log            last two game starts
