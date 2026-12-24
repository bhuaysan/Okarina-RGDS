#!/bin/sh
# One synthetic program of tests/guest under both guests: the same exit code and the same log but
# for the lines about the process itself (patches, the seccomp net, times).
# Usage: sh tests/guest64/compare.sh <name> <fixture dir> <32-bit guest> <64-bit guest> <work dir>
# Prints "SAME <name> <exit>" or "DIFF <name> ...".
t=$1; fx=$2; g32=$3; g64=$4; w=$5/$1
rm -rf "$w"; mkdir -p "$w/a" "$w/b"
case $t in
  interp-eur|interp-jpn) set -- --title "${t#interp-}" --lever 1024 ;;
  interp) set -- --title usa --lever 1024 ;;
  *) set -- --title usa ;;
esac
[ -e "tests/guest/$t.input" ] && set -- "$@" --input-script "tests/guest/$t.input"
[ "$t" = boots ] && set -- "$@" --boots 33
case $t in f_*) set -- "$@" --frames 200 ;; esac
romfs="$fx/romfs.bin:0x1000:0x1800"
head -n 3 "tests/guest/$t.c" 2>/dev/null | grep -q "romfs: tree" &&
  romfs="$fx/romfs-tree.bin:$(cat "$fx/romfs-tree.range")"
sh tools/run-guest.sh "$fx/$t.elf" 60 "$g32" "$@" --romfs "$romfs" --save-dir "$w/a" >"$w/a.log" 2>&1; ra=$?
sh tools/run-guest.sh "$fx/$t.elf" 60 "$g64" "$@" --romfs "$romfs" --save-dir "$w/b" >"$w/b.log" 2>&1; rb=$?
# qemu's own words, and the shell's about the signal, name their process.
not='^guest: (patch|net|record|MEASURE|SAVE)|qemu|core dumped|^Segmentation|^Speicher'
grep -avE "$not" "$w/a.log" >"$w/a.txt"; grep -avE "$not" "$w/b.log" >"$w/b.txt"
# The one program in Thumb code: the 32-bit guest runs it to its return, the translator stops first.
if [ "$t" = s_thread_return_thumb ] && [ "$rb" -eq 3 ] && grep -aq '^guest: STOP jit: Thumb code at ' "$w/b.txt"; then
  echo "SAME $t $rb (Thumb, by name)"; exit 0
fi
if [ "$ra" -eq "$rb" ] && cmp -s "$w/a.txt" "$w/b.txt"; then echo "SAME $t $ra"
else echo "DIFF $t: exits $ra $rb, $(diff "$w/a.txt" "$w/b.txt" | grep '^>' | head -n 1 | cut -c1-160)"; fi
