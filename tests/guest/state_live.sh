#!/bin/sh
# Live loads keep the player's files (docs/savestate.md). t_state_services writes a word
# at 4 * frame and checks all eight words at the end. Frame 3 resumes before its write.
# Match the first two words but use distinct live bytes everywhere else.
# Usage: sh tests/guest/state_live.sh [guest-binary] [fixture-dir]
# Prints "STATE-LIVE: PASS <n> checks" or what failed and "STATE-LIVE: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
T=${STATE_DIR:-build/state-live}
rm -rf "$T"
mkdir -p "$T"
IMG=$FX/t_state_services.elf
ROMFS=$FX/romfs.bin:0x1000:0x1800
fail=0
checks=0
ok() { checks=$((checks + 1)); }
bad() { echo "FAIL: $*"; fail=1; }
guest() { sh tools/run-guest.sh "$IMG" 30 "$G" --romfs "$ROMFS" "$@"; }
live_dir() {  # live_dir <name> [no-st | st-dir]: a save directory as a player's
  mkdir -p "$T/$1/savedata"
  python3 -c "
import sys, random
r = random.Random(186)
open(sys.argv[1], 'wb').write(bytes(r.randrange(256) for _ in range(4096)))" "$T/$1/savedata/keep.bin"
  case ${2:-} in
    no-st) ;;
    st-dir) mkdir "$T/$1/savedata/st.bin" ;;
    *) python3 -c "import sys; open(sys.argv[1], 'wb').write(b'\xee' * 0x40)" "$T/$1/savedata/st.bin" ;;
  esac
  cp "$T/$1/savedata/keep.bin" "$T/$1.keep"
}
completed() {  # exit status, log, expected state operation
  [ "$1" -eq 0 ] && awk -v operation="$3" '
    /guest: (STOP|FAIL)|debug: FAIL/ { failed = 1 }
    /^guest: STATE saved at frame 3 / && operation == "save" { state = NR }
    /^guest: STATE loaded from / && operation == "load" { state = NR }
    /^debug: read back .* a=00000001 b=00000008 / { readback = NR }
    /^debug: PASS state_services$/ { pass = NR }
    END {
      if (failed || !state || state >= readback || readback >= pass) exit 1
      if (pass >= NR || $0 != "guest: EXIT ExitProcess") exit 1
    }
  ' "$2"
}

mkdir -p "$T/a.sd"
guest --save-dir "$T/a.sd" --state-save-at 3 "$T/s3" >"$T/a.log" 2>&1
completed "$?" "$T/a.log" save && [ -f "$T/s3/savedata/st.bin" ] && ok ||
  { bad "no state at frame 3: $(grep -a '^guest: STATE\|^guest: STOP' "$T/a.log")"; echo "STATE-LIVE: FAIL"; exit 1; }
# Check the entire file, including the untouched bytes on either side of the writes.
for size in 64 80; do
  name=live
  [ "$size" = 64 ] || name=larger
  live_dir "$name"
  python3 - "$T" "$name" "$size" <<'PYTHON'
import pathlib, sys
root, name, size = pathlib.Path(sys.argv[1]), sys.argv[2], int(sys.argv[3])
data = bytearray(b'\xee' * size)
for frame in range(1, 9):
    data[4*frame:4*frame+4] = bytes([frame]) * 4
    if frame == 2:
        (root / name / 'savedata/st.bin').write_bytes(data)
(root / (name + '.expected')).write_bytes(data)
PYTHON
  guest --save-dir "$T/$name" --state-load "$T/s3" --state-saves live >"$T/$name.log" 2>&1
  rc=$?
  completed "$rc" "$T/$name.log" load && ok ||
    bad "$name: did not finish (exit $rc): $(grep -a 'FAIL\|STOP' "$T/$name.log" | head -n 2)"
  cmp -s "$T/$name.keep" "$T/$name/savedata/keep.bin" && ok || bad "$name: keep.bin changed"
  cmp -s "$T/$name.expected" "$T/$name/savedata/st.bin" && ok || bad "$name: wrong live bytes or writes"
  [ "$(ls "$T/$name/savedata" | tr '\n' ' ')" = "keep.bin st.bin " ] && ok || bad "$name: unexpected files"
done

# Keep the successful run's files and change one piece of evidence at a time.
# A load followed by a STOP used to pass even with exit 3.
rejected() {
  if completed "$1" "$2" load; then bad "live: accepted $3"; else ok; fi
}
rejected 3 "$T/live.log" "a nonzero exit"
sed '/^guest: STATE loaded from /a\
guest: STOP FSFile Write 0x4 bytes at 0xc beyond the save file (0x0 bytes)
' "$T/live.log" >"$T/stop.log" || exit 1
rejected 0 "$T/stop.log" "a STOP after loading"
sed '/^debug: read back /a\
debug: FAIL t_state_services.c:174 same
' "$T/live.log" >"$T/mismatch.log" || exit 1
rejected 0 "$T/mismatch.log" "a failed readback"
sed '/^debug: read back /s/a=00000001/a=00000000/' "$T/live.log" >"$T/readback.log" || exit 1
rejected 0 "$T/readback.log" "a readback mismatch despite PASS"
sed '/^debug: PASS state_services$/d' "$T/live.log" >"$T/no-pass.log" || exit 1
rejected 0 "$T/no-pass.log" "a missing fixture verdict"
sed '$d' "$T/live.log" >"$T/no-exit.log" || exit 1
rejected 0 "$T/no-exit.log" "a missing ExitProcess"

# --- copy and the default -------------------------------------------------------------------------
for mode in copy default; do
  live_dir "$mode"
  if [ "$mode" = copy ]; then set -- --state-saves copy; else set --; fi
  guest --save-dir "$T/$mode" --state-load "$T/s3" "$@" >"$T/$mode.log" 2>&1
  rc=$?
  [ "$rc" -eq 2 ] && grep -aq "^guest: FAIL state-load: --save-dir's savedata/ holds files" "$T/$mode.log" && ok ||
    bad "$mode: a non-empty --save-dir was not refused (exit $rc): $(grep -a '^guest: STATE\|FAIL' "$T/$mode.log" | head -n 1)"
  cmp -s "$T/$mode.keep" "$T/$mode/savedata/keep.bin" && ok || bad "$mode: keep.bin changed"
done

# A one-byte shortage matters even if this particular continuation only writes up to byte 36.
for name in nofile empty short notfile; do
  case "$name" in
    nofile) live_dir "$name" no-st; why="missing or inaccessible" ;;
    notfile) live_dir "$name" st-dir; why="not a regular file" ;;
    empty|short)
      live_dir "$name"
      size=63
      [ "$name" = short ] || size=0
      truncate -s "$size" "$T/$name/savedata/st.bin"
      why="too short ($size bytes, need 64)"
      ;;
  esac
  cp -R "$T/$name/savedata" "$T/$name.before"
  guest --save-dir "$T/$name" --state-load "$T/s3" --state-saves live >"$T/$name.log" 2>&1
  rc=$?
  [ "$rc" -eq 2 ] && grep -aFxq "guest: FAIL state-load: --state-saves live: /st.bin: $why" "$T/$name.log" &&
    ! grep -aEq 'STATE loaded|guest: STOP|debug: FAIL' "$T/$name.log" && ok ||
    bad "$name: expected early refusal (exit $rc): $(grep -aE 'FAIL|STATE|STOP' "$T/$name.log" | head -n 2)"
  diff -r "$T/$name.before" "$T/$name/savedata" && ok || bad "$name: live files changed"
done

# --- usage ------------------------------------------------------------------------------------------
guest --save-dir "$T/a.sd" --state-saves live >"$T/u1.log" 2>&1
rc=$?
[ "$rc" -eq 2 ] && grep -aqx 'guest: FAIL state-saves: only with --state-load' "$T/u1.log" && ok || bad "usage: --state-saves alone (exit $rc)"
guest --save-dir "$T/a.sd" --state-load "$T/s3" --state-saves keep >"$T/u2.log" 2>&1
rc=$?
[ "$rc" -eq 2 ] && grep -aq '^guest: FAIL state-saves: the mode is not "live" or "copy"' "$T/u2.log" && ok || bad "usage: a bad mode (exit $rc)"

if [ "$fail" -eq 0 ]; then echo "STATE-LIVE: PASS $checks checks"; else echo "STATE-LIVE: FAIL"; exit 1; fi
