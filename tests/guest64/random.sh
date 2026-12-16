#!/bin/sh
# One random program under both guests: the service-call lines must be the same.
# Usage: sh tests/guest64/random.sh <kind> <seed> <32-bit guest> <64-bit guest> <work dir>
#        kind: words (gen.py), memory or flags (gen_flow.py)
# Prints "SAME <seed> <lines>" or "DIFF <seed> ..." (the logs stay in <work dir>/<kind>-<seed>).
kind=$1; seed=$2; g32=$3; g64=$4; d=$5/$1-$2
rm -rf "$d"; mkdir -p "$d/a" "$d/b"
case $kind in
  words) python3 -I tests/guest64/gen.py "$seed" 300 "$d/p.elf" ;;
  *) python3 -I tests/guest64/gen_flow.py "$kind" "$seed" 200 "$d/p.elf" ;;
esac || { echo "DIFF $seed: no program"; exit 0; }
sh tools/run-guest.sh "$d/p.elf" 60 "$g32" --save-dir "$d/a" >"$d/a.log" 2>&1; ra=$?
sh tools/run-guest.sh "$d/p.elf" 60 "$g64" --save-dir "$d/b" >"$d/b.log" 2>&1; rb=$?
grep -aE '^svc|STOP|EXIT' "$d/a.log" >"$d/a.txt"; grep -aE '^svc|STOP|EXIT' "$d/b.log" >"$d/b.txt"
n=$(wc -l <"$d/a.txt")
if [ "$ra" -eq 0 ] && [ "$rb" -eq 0 ] && [ "$n" -ge 1000 ] && cmp -s "$d/a.txt" "$d/b.txt"; then echo "SAME $seed $n"
else echo "DIFF $seed: exits $ra $rb, $n lines, $(diff "$d/a.txt" "$d/b.txt" | grep '^>' | head -n 1 | cut -c1-160)"; fi
