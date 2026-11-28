# A4: the program id is 0004000000033500 (the card header's media id names the same title).
# expect: program id 0004000000033500, media id 0004000000033500
. tests/rom/lib.sh; rt_init
pid=$(rt verif | sed -n 's/^  program id  *//p')
mid=$(rt verif | sed -n 's/^  ncsd media size .* media id //p')
echo "program id $pid, media id $mid"
