# The app's HOME and SLEEP reach the real program through the boundary (round 138, ROADMAP item
# 74): tests/boundary/t_input live plays the app's side (it creates the boundary file, reads and
# frees every frame) and writes HOME, then in a second run SLEEP, into app_event once it has read
# frame 40, as Main.java's onPause does. Each run must end `guest: END after 120 frames` (exit 4)
# with no STOP, and its log must hold the event taken (queued with APT) and the game's whole way
# through: for HOME the notification and JumpToHomeMenu with the Home Menu's wake-up, for SLEEP
# the sleep query and the shell opening (ipc_apt.cpp). The frame at which the guest takes the
# event depends on how far ahead of the app it is, so only the lines are compared, not their
# frames, and the two runs are not compared with each other.
# expect: app events: HOME and SLEEP taken by the game, both runs END after 120 frames
T=$(dirname "$GUEST")/../boundary/t_input
[ -x "$T" ] || { echo "skip no $T"; exit 0; }
for kind in home sleep; do
  rm -rf "$OUT/save-$kind"; mkdir -p "$OUT/save-$kind"
  rc=0
  timeout -s KILL 300 "$T" live "$OUT/b-$kind.bin" 0 0 0 "later=40:$kind" -- sh tools/run-guest.sh "$ELF" 120 "$GUEST" \
    --romfs "$ROM" --save-dir "$OUT/save-$kind" --frames 120 --boundary "$OUT/b-$kind.bin" >"$OUT/run-$kind.txt" 2>&1 || rc=$?
  rm -f "$OUT/b-$kind.bin"
  last=$(grep -a '^guest: ' "$OUT/run-$kind.txt" | tail -n 1)
  if [ "$rc" -ne 0 ] || ! grep -aqx 't_input: command exit 4' "$OUT/run-$kind.txt" ||
     [ "$last" != "guest: END after 120 frames" ] || grep -aq '^guest: STOP' "$OUT/run-$kind.txt"; then
    echo "$kind: t_input exit $rc, last guest line: $last"
    exit 1
  fi
  log=$(grep -a '^guest: app \|^guest: APT ' "$OUT/run-$kind.txt" |
        sed -e 's/^guest: //' -e 's/ at frame [0-9]* / /' -e 's/:.*//' -e 's/ (.*//' | tr '\n' '|')
  case $kind in
    home) want="app HOME queued with APT|APT notification 1|APT JumpToHomeMenu|" ;;
    sleep) want="app SLEEP queued with APT|APT notification 3|APT the shell opens at once|" ;;
  esac
  [ "$log" = "$want" ] || { echo "$kind: log '$log', want '$want'"; exit 1; }
done
echo "app events: HOME and SLEEP taken by the game, both runs END after 120 frames"
