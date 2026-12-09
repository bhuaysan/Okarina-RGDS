# Savestates of the real program (ROADMAP item 131, D43): tools/state-same.sh saves a run at
# frame N, loads the state in a new process and runs on to frame M; every GX fingerprint and
# every filtered log line must be those of the run that was never interrupted. The title route
# (no input) at frame 30 and at 700, past the title checkpoints 120, 250, 600; the sword route
# (docs/input/sword.input, a new game from a fresh save dir) at 4000, after the first save file
# was written and opened and five anchors were seen, with the circle pad in motion. Each case
# also compares the two runs' states at frame M and their sound (tools/state-same.sh).
# expect: state-same: title 30/60 SAME, title 700/760 SAME, sword 4000/4600 SAME
# expect-eur: state-same: title 30/60 SAME, title 700/760 SAME
# expect-jpn: state-same: title 30/60 SAME, title 700/760 SAME
# Other regions (item 145): docs/input/sword.input is a frame-timed recording of the USA title, so
# the sword case runs for USA only; the title route has no input and runs in every region.
out=
cases='title:30:60 title:700:760'
[ "${REGION:-usa}" != usa ] || cases="$cases sword:4000:4600"
for case in $cases; do
  r=${case%%:*} rest=${case#*:}
  n=${rest%%:*} m=${rest#*:}
  rc=0
  WORK="$OUT/$r-$n" BUILD=$(dirname "$(dirname "$GUEST")") ROM=$ROM \
    sh tools/state-same.sh "$r" "$n" "$m" >"$OUT/$r-$n.txt" 2>&1 || rc=$?
  last=$(tail -n 1 "$OUT/$r-$n.txt")
  case $last in
    "STATE: SAME $r saved at $n, loaded to $m: "*) out="$out${out:+, }$r $n/$m SAME" ;;
    *) echo "$r $n/$m (exit $rc): $last"; exit 1 ;;
  esac
  rm -rf "$OUT/$r-$n/state" "$OUT/$r-$n"/*.state "$OUT/$r-$n"/*.save "$OUT/$r-$n"/*.wav   # 20-40 MB each
done
echo "state-same: $out"
