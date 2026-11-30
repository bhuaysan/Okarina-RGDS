# A recording of the app's input replays the real program to the same frame with the same log
# (round 150, ROADMAP item 104): tests/boundary/t_input live plays the app's side - it writes
# samples while the game runs, once it has read the frames named below: START pressed and let go
# at the title, A with the circle pad up, a touch, a mark (L3) - and the guest records them
# (--record-input) for 1300 frames; the save directory is copied before the run, as the app does
# (app/jni/record.h). The recording directory gets the lines of the run's log that
# tools/recording.sh compares, filtered by that tool, and the tool replays it:
#   whole   the record as made: REPLAY: SAME, the replay through the record's end frame;
#   killed  the record cut after its "# frame 1200 ..." (a guest killed before its end): the
#           replay to frame 1200 is the first part of the app's log, REPLAY: SAME;
#   homeend (the device run of round 150) a record whose last line is a HOME at frame 1295 and
#           whose end frame is 1296, the app's log (made by a run of that record to frame 1600)
#           ending with the game's answer, JumpToHomeMenu, which comes after frame 1296 (measured:
#           with an end at 1298 it is in): SAME, since the replay runs 300 frames past the end
#           frame; the same replay with MARGIN=0 is a DIFF (the answer missing);
#   moved   the press of START two frames later: REPLAY: DIFF (the compare can fail: the log's
#           lines alone do not see it, the GX fingerprints do). Measured in round 150: START one
#           frame earlier is a DIFF too, one frame later is not, and neither is A one frame later:
#           ASSUMPTION: the game takes the input every second VBlank pair (30 a second), so a press
#           moved within that pair of frames changes nothing it does; flips if a press moved by
#           one frame either way always changes the fingerprint.
# The frames at which the guest takes the samples depend on how far ahead of the app it is, so
# the record is not compared with a fixed text; the input it holds is counted.
# expect: record: 1300 frames recorded (7 input lines, 1 mark, 2 frame marks); whole SAME, killed SAME, homeend SAME (late answer 1, without the margin DIFF), moved DIFF
T=$(dirname "$GUEST")/../boundary/t_input
[ -x "$T" ] || { echo "skip no $T"; exit 0; }
BUILD=$(dirname "$(dirname "$GUEST")")
R=$OUT/rec
mkdir -p "$R/save" "$OUT/run-save"
cp -R "$OUT/run-save/." "$R/save/"   # the save before the run (a fresh one: empty)
rc=0
timeout -s KILL 600 "$T" live "$OUT/b.bin" 0 0 0 at=150:0x008:0:0:0,0 at=156:0:0:0:0,0 \
  at=300:0x001:0:0:0,100 at=330:0:0:0:0,0 at=400:0:0x00780050:1:0,0 at=410:0:0:0:0,0 mark=500 -- \
  sh tools/run-guest.sh "$ELF" 600 "$GUEST" --romfs "$ROM" --save-dir "$OUT/run-save" --frames 1300 \
  --boundary "$OUT/b.bin" --record-input "$R/play.input" >"$OUT/app.txt" 2>&1 || rc=$?
rm -f "$OUT/b.bin"
if [ "$rc" -ne 0 ] || ! grep -aqx 't_input: command exit 4' "$OUT/app.txt" || grep -aq '^guest: STOP' "$OUT/app.txt"; then
  echo "the recorded run: t_input exit $rc, last guest line: $(grep -a '^guest: ' "$OUT/app.txt" | tail -n 1)"
  exit 1
fi
sh tools/recording.sh lines <"$OUT/app.txt" | grep -av '^t_input: ' >"$R/guest.lines"
inputs=$(grep -vc '^[#@]' "$R/play.input" || true)
marks=$(grep -c '^# mark ' "$R/play.input" || true)
reached=$(grep -c '^# frame ' "$R/play.input" || true)
[ "$(tail -n 1 "$R/play.input")" = "# end at frame 1300" ] || { echo "the record does not end at frame 1300"; exit 1; }
verdict() { BUILD=$BUILD sh tools/recording.sh replay "$1" | tail -n 1 | cut -d' ' -f1-2; }
whole=$(verdict "$R")
mkdir -p "$OUT/killed"
cp -R "$R/save" "$R/guest.lines" "$OUT/killed/"
sed '/^# frame 1200 gx /q' "$R/play.input" >"$OUT/killed/play.input"
killed=$(verdict "$OUT/killed")
mkdir -p "$OUT/moved"
cp -R "$R/save" "$R/guest.lines" "$OUT/moved/"
# START's line two frames later; the record's other lines as they are.
awk '/^\+[0-9]+ START$/ { sub(/^\+[0-9]+/, "+" substr($1, 2) + 2) } { print }' \
  "$R/play.input" >"$OUT/moved/play.input"
cmp -s "$R/play.input" "$OUT/moved/play.input" && { echo "the moved record is not moved"; exit 1; }
moved=$(verdict "$OUT/moved")
H=$OUT/homeend
mkdir -p "$H/save" "$OUT/home-save"
printf '# --record-input (synthetic)\n1 none TOUCH up\n1295 HOME\n' >"$OUT/home.input"
sh tools/run-guest.sh "$ELF" 600 "$GUEST" --romfs "$ROM" --save-dir "$OUT/home-save" --frames 1600 \
  --input-script "$OUT/home.input" --gx-hash 600 >"$OUT/home.txt" 2>&1 || true
sh tools/recording.sh lines <"$OUT/home.txt" >"$H/guest.lines"
# The answer after the end frame: JumpToHomeMenu's line, and none in a run that stops at 1300.
late=$(grep -c '^guest: APT JumpToHomeMenu' "$H/guest.lines" || true)
{ cat "$OUT/home.input"
  sed -n 's/^guest: gx frame \(600\|1200\) lists \([0-9]*\) hash \([0-9a-f]*\)$/# frame \1 gx \2 \3/p' "$OUT/home.txt"
  echo "# end at frame 1296"; } >"$H/play.input"
homeend=$(verdict "$H")
nomargin=$(MARGIN=0 BUILD=$BUILD sh tools/recording.sh replay "$H" | tail -n 1 | cut -d' ' -f1-2)
echo "record: 1300 frames recorded ($inputs input lines, $marks mark, $reached frame marks);" \
  "whole ${whole#REPLAY: }, killed ${killed#REPLAY: }, homeend ${homeend#REPLAY: } (late answer $late, without the margin ${nomargin#REPLAY: }), moved ${moved#REPLAY: }"
