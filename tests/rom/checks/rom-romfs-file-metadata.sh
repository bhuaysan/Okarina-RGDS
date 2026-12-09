# A22: the RomFS file metadata entry layout ({dir, sibling, offset u64, size u64, bucket, nameLen})
# holds: 1944 entries all reachable, every parent field names the containing directory, no cycles
# or dangling links, every data extent inside the RomFS.
# expect: romfs files: 1944 entries, all reachable; parents ok; walk no cycles, no dangling links; extents all inside
# expect-eur: romfs files: 1974 entries, all reachable; parents ok; walk no cycles, no dangling links; extents all inside
# expect-jpn: romfs files: 1915 entries, all reachable; parents ok; walk no cycles, no dangling links; extents all inside
. tests/rom/lib.sh; rt_init
f=$(rt_field tree 'file metadata')
p=$(rt tree | sed -n 's/^  ok    file parent fields .*/ok/p')
w=$(rt_field tree 'tree walk')
x=$(rt tree | sed -n 's/^  ok    data extents .*, \(all inside\)$/\1/p')
echo "romfs files: $f; parents $p; walk $w; extents $x"
