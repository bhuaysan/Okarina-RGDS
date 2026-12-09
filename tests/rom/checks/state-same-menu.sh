# Savestates of the real program on the menu route (docs/input/menu.input): from the owner's
# save, saved at frame 1250 in Link's house, loaded and run on to 1550 through the touches on
# the pause menu's GEAR (1300) and ITEMS (1500) tabs: tools/state-same.sh must print SAME. The
# owner's save is outside the repository (build/owner-save-20261128/tree of the main checkout,
# or SAVE): without it a named skip.
# expect: state-same: menu 1250/1550 SAME
# us-only: the owner's save and docs/input/menu.input are the USA title's (frame-timed touches)
COMMON=$(git rev-parse --git-common-dir)
SAVE=${SAVE:-$(cd "$COMMON/.." && pwd)/build/owner-save-20261128/tree}
[ -f "$SAVE/savedata/save00.bin" ] || { echo "skip no owner save at $SAVE"; exit 0; }
rc=0
WORK="$OUT/menu" BUILD=$(dirname "$(dirname "$GUEST")") ROM=$ROM SAVE=$SAVE \
  sh tools/state-same.sh menu 1250 1550 >"$OUT/menu.txt" 2>&1 || rc=$?
last=$(tail -n 1 "$OUT/menu.txt")
case $last in
  "STATE: SAME menu saved at 1250, loaded to 1550: "*) ;;
  *) echo "menu 1250/1550 (exit $rc): $last"; exit 1 ;;
esac
rm -rf "$OUT/menu/state" "$OUT/menu"/*.state "$OUT/menu"/*.save "$OUT/menu"/*.wav
echo "state-same: menu 1250/1550 SAME"
