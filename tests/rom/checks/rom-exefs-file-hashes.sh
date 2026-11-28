# A20: the ExeFS header's per-file sha256 table (entry i at 0x200 - 32*(i+1)) vouches for all four
# files: every entry matches the file read at its offset.
# expect: ExeFS per-file sha256 4/4 match, 4 files
. tests/rom/lib.sh; rt_init
h=$(rt_field verif 'ExeFS per-file sha256')
n=$(rt_field verif 'ExeFS entries' | sed 's/,.*//')
echo "ExeFS per-file sha256 $h, $n"
