# Savestates of the real program as it runs on the RG DS (ROADMAP item 131, D43, round 185):
# tools/state-same.sh in its two modes. capture: the loaded run's recording starts at frame N
# and holds the uninterrupted recording's frame records N..M byte for byte, and replayed from the
# renderer's part (pica-replay digest --save/--load) its pictures are the uninterrupted ones.
# boundary: the three runs under pica-live as the app runs the guest, the save asking it for the
# renderer's part, the loaded run's pictures (a digest of both screens per frame) the
# uninterrupted run's from frame N on. The title route at 30 and the sword route at 4000 (after
# the first save file and five anchors, the circle pad in motion), as tests/rom/checks/state-same.sh.
# expect: state-same-frames: title 30/60 capture SAME, title 30/60 boundary SAME, sword 4000/4600 capture SAME, sword 4000/4600 boundary SAME
# expect-eur: state-same-frames: title 30/60 capture SAME, title 30/60 boundary SAME
# expect-jpn: state-same-frames: title 30/60 capture SAME, title 30/60 boundary SAME
# Other regions (item 145): docs/input/sword.input is a frame-timed recording of the USA title, so
# the sword case runs for USA only; the title route has no input and runs in every region.
out=
cases='title:30:60:capture title:30:60:boundary'
[ "${REGION:-usa}" != usa ] || cases="$cases sword:4000:4600:capture sword:4000:4600:boundary"
for case in $cases; do
  r=${case%%:*} rest=${case#*:}
  n=${rest%%:*} rest=${rest#*:}
  m=${rest%%:*} mode=${rest#*:}
  rc=0
  WORK="$OUT/$r-$n-$mode" BUILD=$(dirname "$(dirname "$GUEST")") ROM=$ROM \
    sh tools/state-same.sh "$r" "$n" "$m" "$mode" >"$OUT/$r-$n-$mode.txt" 2>&1 || rc=$?
  last=$(tail -n 1 "$OUT/$r-$n-$mode.txt")
  case $last in
    "STATE: SAME $r $mode saved at $n, loaded to $m: "*" pictures from frame $n equal") out="$out${out:+, }$r $n/$m $mode SAME" ;;
    *) echo "$r $n/$m $mode (exit $rc): $last"; exit 1 ;;
  esac
  rm -rf "$OUT/$r-$n-$mode"   # recordings: up to 700 MB
done
echo "state-same-frames: $out"
