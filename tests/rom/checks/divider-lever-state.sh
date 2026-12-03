# ROADMAP item 111, runtime/guest/main.cpp: --lever 4 patches the image after state_image_set, so a
# state's image hash is the unpatched image's either way: the title saved at VBlank 40 without and
# with the lever carries the same image-fnv1a64, and each state loads with and without the lever.
# The lever is in force after a load: the game's GX lists from the load to VBlank 100 (--gx-hash 1,
# its last line) double with it, from either state, and are the plain count without it.
# Counts only, never bytes or pictures (AGENTS.md section 1).
# expect: divider-lever-state: one image hash with and without the lever; GX lists VBlanks 40..100: 150 without, 300 with, from either state
[ -f "$ELF" ] || { echo "skip no code.elf at $ELF"; exit 0; }
[ -f "${ROM%:*:*}" ] || { echo "skip no ROM at ${ROM%:*:*}"; exit 0; }
for side in plain lever; do
  extra=""; [ "$side" = lever ] && extra="--lever 4"
  mkdir -p "$OUT/save-$side"
  rc=0
  # shellcheck disable=SC2086
  sh tools/run-guest.sh "$ELF" 120 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save-$side" --frames 60 \
    --state-save-at 40 "$OUT/st-$side" $extra >"$OUT/save-$side.log" 2>&1 || rc=$?
  [ "$rc" -eq 4 ] && grep -q "^guest: STATE saved at frame 40 to $OUT/st-$side: " "$OUT/save-$side.log" ||
    { echo "the $side save: exit $rc"; grep -a -e '^guest: STATE' -e '^guest: FAIL' "$OUT/save-$side.log" | head -n 2; exit 1; }
done
hash() { sed -n 's/^image-fnv1a64 //p' "$1/meta.txt"; }
[ -n "$(hash "$OUT/st-plain")" ] && [ "$(hash "$OUT/st-plain")" = "$(hash "$OUT/st-lever")" ] ||
  { echo "the states' image hashes differ"; exit 1; }
counts=""
for st in plain lever; do
  for lv in 0 4; do
    mkdir -p "$OUT/load-$st-$lv"
    rc=0
    sh tools/run-guest.sh "$ELF" 120 "$GUEST" --romfs "$ROM" --save-dir "$OUT/load-$st-$lv" --state-load "$OUT/st-$st" \
      --frames 100 --gx-hash 1 --lever "$lv" >"$OUT/load-$st-$lv.log" 2>&1 || rc=$?
    [ "$rc" -eq 4 ] && grep -q "^guest: STATE loaded from $OUT/st-$st: frame 40," "$OUT/load-$st-$lv.log" ||
      { echo "the $st state loaded with --lever $lv: exit $rc"; grep -a -e '^guest: STATE' -e '^guest: FAIL' "$OUT/load-$st-$lv.log" | head -n 2; exit 1; }
    n=$(grep -a '^guest: gx frame 100 ' "$OUT/load-$st-$lv.log" | sed -n 's/^guest: gx frame 100 lists \([0-9]*\) .*/\1/p')
    counts="$counts $st:$lv=$n"
  done
done
rm -rf "$OUT"/st-* "$OUT"/save-* "$OUT"/load-*/   # states: about 25 MB each
case "$counts" in
  " plain:0=150 plain:4=300 lever:0=150 lever:4=300") ;;
  *) echo "GX lists at VBlank 100 after the loads:$counts"; exit 1 ;;
esac
echo "divider-lever-state: one image hash with and without the lever; GX lists VBlanks 40..100: 150 without, 300 with, from either state"
