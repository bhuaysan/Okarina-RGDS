# ROADMAP item 111, docs/spikes/S22-frame-divider.md: --lever 4 (kLeverDivider1, runtime/guest/
# main.cpp divider_patch) makes the game draw every VBlank instead of every second one, and the
# game's logic steps once per drawn picture (case A): the title's opening, run with the lever, shows
# every picture the run without it shows, the pixels equal, at half the VBlanks. Both runs are
# recorded (--capture) and replayed (pica-replay digest: a crc32 per screen per frame). Every top
# picture of the plain run (its first frame f) must come in the lever run; from f = 40 on at frame
# (f + 24) / 2. Before that the start-up's loads take the same VBlanks with either divider (the
# offset grows 1, 11, 13, 19, 24 at frames 3, 21, 25, 33, 40), as the spike's table shows.
# The lever run's own lines (svc, dsp and capture lines aside) are the plain run's and "lever divider 1".
# Counts only, never pixels (AGENTS.md section 1).
# expect: divider-lever: divider 2 drew 110 top pictures in 240 VBlanks, divider 1 217; all 110 shown, the 99 from frame 40 on at (f + 24) / 2
[ -f "$ELF" ] || { echo "skip no code.elf at $ELF"; exit 0; }
[ -f "${ROM%:*:*}" ] || { echo "skip no ROM at ${ROM%:*:*}"; exit 0; }
REPLAY=$(dirname "$(dirname "$GUEST")")/pica-replay
[ -x "$REPLAY" ] || { echo "skip no pica-replay at $REPLAY"; exit 0; }
for side in plain lever; do
  extra=""; [ "$side" = lever ] && extra="--lever 4"
  mkdir -p "$OUT/$side-save"
  rc=0
  # shellcheck disable=SC2086
  sh tools/run-guest.sh "$ELF" 120 "$GUEST" --romfs "$ROM" --save-dir "$OUT/$side-save" \
    --frames 240 --capture "$OUT/$side-cap" $extra >"$OUT/$side.log" 2>&1 || rc=$?
  [ "$rc" -eq 4 ] || { echo "$side run: exit $rc"; tail -n 2 "$OUT/$side.log"; exit 1; }
  "$REPLAY" digest "$OUT/$side-cap" >"$OUT/$side.dig" 2>&1 || { echo "$side replay failed"; tail -n 2 "$OUT/$side.dig"; exit 1; }
  rm -rf "$OUT/$side-cap"   # recordings: about 100 MB
done
own() { grep -v -e '^svc ' -e '^dsp: ' -e '^guest: capture ' -e '^guest: lever divider 1$' "$1"; }
if [ "$(own "$OUT/lever.log")" != "$(own "$OUT/plain.log")" ] || ! grep -q '^guest: lever divider 1$' "$OUT/lever.log"; then
  echo "the lever run's own lines are not the plain run's"; exit 1
fi
python3 - "$OUT/plain.dig" "$OUT/lever.dig" <<'PY'
import sys
def first(path):
    seen = {}
    for line in open(path):
        f = line.split()
        if len(f) == 6 and f[0] == "frame" and f[2] == "top":
            seen.setdefault(f[3], int(f[1]))
    return seen
plain, lever = first(sys.argv[1]), first(sys.argv[2])
missing = sorted(f for p, f in plain.items() if p not in lever)
late = sorted(f for p, f in plain.items() if f >= 40)
bad = [(f, lever.get(p)) for p, f in plain.items() if f >= 40 and lever.get(p) != (f + 24) // 2]
for f in missing[:5]:
    print(f"plain frame {f}: its picture never comes with the lever")
for f, g in sorted(bad)[:5]:
    print(f"plain frame {f}: lever frame {g}, not {(f + 24) // 2}")
shown = f"all {len(plain)} shown" if not missing else f"{len(plain) - len(missing)} of {len(plain)} shown"
at = f"the {len(late)}" if not bad else f"{len(late) - len(bad)} of the {len(late)}"
print(f"divider-lever: divider 2 drew {len(plain)} top pictures in 240 VBlanks, divider 1 {len(lever)}; "
      f"{shown}, {at} from frame 40 on at (f + 24) / 2")
PY
