# A18: the ExeFS and RomFS superblock hashes cover the first 0x200 bytes of each region.
# expect: superblocks: ExeFS sha256 of first 0x200 bytes matches; RomFS sha256 of first 0x200 bytes matches
. tests/rom/lib.sh; rt_init
e=$(rt_field verif 'ExeFS superblock sha256')
r=$(rt_field verif 'RomFS superblock sha256')
echo "superblocks: ExeFS $e; RomFS $r"
