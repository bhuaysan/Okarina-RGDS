# The material sweep (tools/material-sweep.py, ROADMAP item 132 sweep c) on the real RomFS: the
# archive, room and model layouts read from code.elf reach every model and decode every material.
# Facts the ROM shows, each failing when the parser is wrong: 1998 models, as many as start with
# the bytes "cmb " (the game checks no magic; a wrong offset lands elsewhere), 1387 of them in
# ZAR archives, every one named "*.cmb" in the file table (the ASSUMPTION on the name table),
# 610 in room .zsi files (the ASSUMPTION on the room base), 11173 materials, none undecoded.
# expect: materials: models 1998, 'cmb ' first 1998, zar 1387 named .cmb 1387, room 610, materials 11173, undecoded 0
set -eu
ROMFILE=${ROM%:*:*}
BUILD=$(dirname "$(dirname "$ELF")")
if [ ! -f "$ROMFILE" ]; then echo "skip no ROM at $ROMFILE"; exit 0; fi
if [ ! -x "$BUILD/material-judge" ]; then echo "skip no $BUILD/material-judge"; exit 0; fi
sum=$(ROM=$ROM BUILD=$BUILD python3 tools/material-sweep.py run "$OUT")
echo "$sum"
models=$(echo "$sum" | sed -n 's/.* models \([0-9]*\) (.*/\1/p')
magic=$(echo "$sum" | sed -n "s/.*(\([0-9]*\) with the bytes 'cmb ' first).*/\1/p")
mats=$(echo "$sum" | sed -n 's/.* materials \([0-9]*\) undecoded.*/\1/p')
undec=$(echo "$sum" | sed -n 's/.* undecoded \([0-9]*\)$/\1/p')
T="$OUT/materials.tsv"
zar=$(awk -F'\t' 'NR>1 && $1 ~ /\.zar$/ {print $1 "\t" $2}' "$T" | sort -u | wc -l)
named=$(awk -F'\t' 'NR>1 && $1 ~ /\.zar$/ && $2 ~ /\.cmb$/ {print $1 "\t" $2}' "$T" | sort -u | wc -l)
room=$(awk -F'\t' 'NR>1 && $1 ~ /\.zsi$/ {print $1 "\t" $2}' "$T" | sort -u | wc -l)
echo "materials: models $models, 'cmb ' first $magic, zar $zar named .cmb $named, room $room, materials $mats, undecoded $undec"
