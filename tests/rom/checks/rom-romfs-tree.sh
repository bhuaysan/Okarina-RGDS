# A7: the RomFS level-3 file system table is where romfs+0x1000 puts it and decodes with the
# documented entry layout: 50 directories and 1944 files, with paths under /sound and /scene.
# expect: romfs tree: 50 directories, 1944 files, 3 under /sound, /scene present
# expect-eur: romfs tree: 52 directories, 1974 files, 3 under /sound, /scene present
# expect-jpn: romfs tree: 48 directories, 1915 files, 3 under /sound, /scene present
. tests/rom/lib.sh; rt_init
dirs=$(rt list | sed -n 's/^romfs: \([0-9]*\) directories, \([0-9]*\) files.*/\1 directories, \2 files/p')
snd=$(rt tree | grep -c '^  /sound/')
scn=$(rt tree | grep -c '^  /scene/' | sed 's/^0$/absent/;s/^[1-9][0-9]*$/present/')
echo "romfs tree: $dirs, $snd under /sound, /scene $scn"
