# A6: the RomFS payload is the game's: the IVFC hash tree verifies (114701 + 897 + 8 blocks) and
# the walk of the level-3 tables reaches 1944 files, 461 of them named *.zar. (The 2026-11-25
# row's counts of ZAR and zelda_ magics are contents; this check counts names.)
# expect: romfs: IVFC 114701 + 897 + 8 hashes all match, 1944 files, 461 .zar names
# expect-eur: romfs: IVFC 116091 + 907 + 8 hashes all match, 1974 files, 461 .zar names
# expect-jpn: romfs: IVFC 113483 + 887 + 7 hashes all match, 1915 files, 461 .zar names
. tests/rom/lib.sh; rt_init
chain=$(rt_field verif 'RomFS merkle chain' | sed 's/ hashes, all match.*//')
files=$(rt tree | grep -c '^  /')
zar=$(rt tree | grep -c '^  /.*\.zar  (')
echo "romfs: IVFC $chain hashes all match, $files files, $zar .zar names"
