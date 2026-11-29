# HOME pauses and resumes the game (round 135, ROADMAP item 74, D30): the real program with the
# input script `40 HOME` runs 120 frames three times, each with a fresh save directory and
# --svc-trace. Each run must end `guest: END after 120 frames` (exit 4) with no STOP, the three
# logs must be the same bytes, and each trace must hold the way through the Home Menu once: the
# DSP's three pipe writes (start, sleep 3, wake 2), its UnloadComponent, JumpToHomeMenu, and
# RestoreVramSysArea on the wake-up, which comes at frame 41 (the Home Menu returns at once,
# ipc_apt.cpp); 120 leaves 79 frames of the resumed game. Counts only.
# expect: home: 3 runs END after 120 frames, logs identical; pipe writes 3, unload 1, JumpToHomeMenu 1, RestoreVramSysArea 1
printf '40 HOME\n' >"$OUT/home.input"
for i in 1 2 3; do
  rm -rf "$OUT/save$i"; mkdir -p "$OUT/save$i"
  rc=0
  sh tools/run-guest.sh "$ELF" 120 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save$i" --frames 120 \
    --input-script "$OUT/home.input" --svc-trace "$OUT/trace$i.txt" >"$OUT/run$i.txt" 2>&1 || rc=$?
  last=$(grep -a '^guest: ' "$OUT/run$i.txt" | tail -n 1)
  if [ "$rc" -ne 4 ] || [ "$last" != "guest: END after 120 frames" ] || grep -aq '^guest: STOP' "$OUT/run$i.txt"; then
    echo "run $i ended with exit $rc: $last"
    exit 1
  fi
done
cmp -s "$OUT/run1.txt" "$OUT/run2.txt" && cmp -s "$OUT/run1.txt" "$OUT/run3.txt" || { echo "the three logs differ"; exit 1; }
count() { grep -ac "cmd=$1" "$OUT/trace1.txt" || true; }
echo "home: 3 runs END after 120 frames, logs identical; pipe writes $(count 000d0082), unload $(count 00120000)," \
  "JumpToHomeMenu $(count 002c0044), RestoreVramSysArea $(count 001a0000)"
rm -f "$OUT"/trace*.txt
