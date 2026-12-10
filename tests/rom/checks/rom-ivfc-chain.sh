# A23: the RomFS IVFC hash tree is arranged as master -> level 1 -> level 2 with zero-padded
# blocks: the chain verifies at 114701 + 897 + 8 hashes (another arrangement leaves a mismatch
# per level).
# expect: RomFS merkle chain 114701 + 897 + 8 hashes, all match
# expect-eur: RomFS merkle chain 116091 + 907 + 8 hashes, all match
# expect-jpn: RomFS merkle chain 113483 + 887 + 7 hashes, all match
. tests/rom/lib.sh; rt_init
echo "RomFS merkle chain $(rt_field verif 'RomFS merkle chain')"
