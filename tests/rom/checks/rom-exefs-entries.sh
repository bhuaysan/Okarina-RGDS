# A5: the ExeFS header's entries are {name[8], offset, size} with the name first: the four files
# are found by name at these offsets and sizes (bytes).
# expect: exefs .code@0x00000000+2784928 banner@0x002a8000+303392 icon@0x002f2200+14016 logo@0x002f5a00+8192
# expect-eur: exefs .code@0x00000000+2784916 banner@0x002a8000+303392 icon@0x002f2200+14016 logo@0x002f5a00+8192
# expect-jpn: exefs .code@0x00000000+2784844 banner@0x002a8000+303392 icon@0x002f2200+14016 logo@0x002f5a00+8192
. tests/rom/lib.sh; rt_init
line=$(rt list | awk '/^  0x[0-9a-f]+ +[0-9]+ +[.a-z]+/ { printf "%s%s@%s+%s", (n++ ? " " : ""), $3, $1, $2 }')
echo "exefs $line"
