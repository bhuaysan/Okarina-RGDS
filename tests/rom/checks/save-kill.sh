# The real program's own save under kills (ROADMAP item 124, runtime/hle/ipc_fs.cpp, the
# commit): from an empty --save-dir, docs/input/save-files.input takes the game to its save
# (OpenFile Write|Create, SetSize, Write, Close, ControlArchive commit); tools/save-kill.sh kills
# it (SIGKILL) at each of the eight steps of that save, and each next run - the real program,
# 60 frames, which opens the save archive and its save file at its start - must find exactly
# the empty archive or the committed save00.bin, never a torn or uncommitted one; where an undo
# waits, the next run is killed at both of its recovery steps first. The step count is the game's save flow:
# undo copied, undo in place, open for writing, set size, write, commit synced, committed, undo
# removed (one commit; five steps leave an undo, two recovery kills each).
# expect: save-kill: PASS 8 steps, 1 commits, 10 recovery kills
# us-only: docs/input/save-files.input is a frame-timed recording of the USA title's save flow
printf '%s\n' "$ELF" --romfs "$ROM" --frames 3000 --input-script docs/input/save-files.input >"$OUT/writer.args"
printf '%s\n' "$ELF" --romfs "$ROM" --frames 60 >"$OUT/reader.args"
rc=0
GUEST=$GUEST SECS=120 WRITER_END='^guest: END after 3000 frames$' \
  sh tools/save-kill.sh "$OUT/w" - "$OUT/writer.args" "$OUT/reader.args" >"$OUT/out.txt" 2>&1 || rc=$?
last=$(tail -n 1 "$OUT/out.txt")
case $last in
  "SAVE-KILL: PASS "*) ;;
  *) echo "save-kill (exit $rc): $last"; exit 1 ;;
esac
# The committed save is the game's file, as large as the game sets it (ledger A82: 0x14DC).
[ "$(wc -c <"$OUT/w/sd/savedata/save00.bin")" -eq 5340 ] || { echo "save-kill: save00.bin is not 0x14DC bytes"; exit 1; }
rm -rf "$OUT/w/rk"
echo "save-kill: PASS ${last#SAVE-KILL: PASS }"
