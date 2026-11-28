# A19: the exheader's three code-set segments chain: text + rodata + data page-align to exactly the
# decoded .code's size (a wrong triple layout breaks the chain). Sizes in bytes.
# expect: exheader image text 3971496 rodata 189256 data 397856 = 4558608; decoded span 4567040 exact match
. tests/rom/lib.sh; rt_init
seg=$(rt payload | sed -n 's/^  exheader image text \([0-9]*\) + rodata \([0-9]*\) + data \([0-9]*\) = \([0-9]*\) B.*/text \1 rodata \2 data \3 = \4/p')
span=$(rt payload | sed -n 's/^  decoded vs exheader page-aligned span \([0-9]*\) B: exact match.*/\1 exact match/p')
echo "exheader image $seg; decoded span $span"
