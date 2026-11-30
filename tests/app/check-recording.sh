#!/bin/sh
# Host test of tools/recording.sh (round 150, ROADMAP item 104) without the device: a fake adb (a
# shell script over a directory, "the app's data directory" with files/recordings/) answers the
# commands pull uses. Cases: the newest of two recordings by default (also when ls prints them on
# one line, as the RG DS's does), one by name, the log
# filtered (only the lines a replay compares arrive), a bad name, a destination that exists, no
# recording, no adb; the filter alone (lines); a replay of a record with no frame to replay to.
# Usage: sh tests/app/check-recording.sh <scratch dir>   Prints "RECORDING CHECK: PASS".
set -u
cd "$(dirname "$0")/../.."
OUT=${1:?usage: check-recording.sh <scratch dir>}
rm -rf "$OUT"
mkdir -p "$OUT"
bad=0
fail() { echo "FAIL: $*"; bad=1; }

cat >"$OUT/adb" <<'FAKE'
#!/bin/sh
# Fake adb: DEV is the app's data directory (run-as starts there). "exec-out run-as <pkg> <cmd...>"
# runs the command there; "exec-out '<one string>'" runs the string by the shell there, run-as a
# function that drops its package.
[ "$1" = exec-out ] || exit 1
shift
cd "$DEV" || exit 1
if [ "$#" -eq 1 ]; then
  exec sh -c "run_as() { shift; \"\$@\"; }; $(printf '%s' "$1" | sed 's/^run-as /run_as /')"
fi
[ "$1" = run-as ] || exit 1
shift 2
# FAKE_LS_ONE_LINE=1: ls prints the names on one line, space-separated, as the RG DS's does.
if [ "$1" = ls ] && [ "${FAKE_LS_ONE_LINE:-}" = 1 ]; then ls "$2" | tr '\n' ' '; echo; exit 0; fi
exec "$@"
FAKE
chmod +x "$OUT/adb"

D=$OUT/dev/files/recordings
mk() {  # <name>: a recording with a save, a record and a log of every kind of line
  mkdir -p "$D/$1/save/savedata"
  printf 'save of %s' "$1" >"$D/$1/save/savedata/save00.bin"
  printf '# --record-input (round 150): x\n1 none TOUCH up\n# mark 1 at frame 7\n# frame 600 gx 3 00000000000000ab\n# end at frame 700\n' >"$D/$1/play.input"
  printf '%s\n' "guest: image exec 0x00100000" "svc 0x0a SleepThread r0=0" "guest: input frame 1 pad 0x000 touch up 0 0" \
    "guest: input mark 1 at frame 7" "guest: app HOME at frame 9 queued with APT" "guest: record-input files/x" \
    "guest: boundary files/boundary.bin" "guest: net seccomp=on" "guest: MEASURE frames 1-100" "guest: APT notification 1 (HOME_BUTTON_1)" \
    "debug: a line of the game" "svc: the last 64 of 9 calls (kept in memory with --boundary):" \
    "guest: END the app asked to stop after 300 frames" "dsp: 12 audio frames" >"$D/$1/guest.log"
}
mk 20261130-100000; mk 20261130-110000-2; mkdir -p "$D/notes"
pull() { DEV="$OUT/dev" ADB="$OUT/adb" RECORDINGS="$OUT/host" sh tools/recording.sh pull "$@" >"$OUT/log.txt" 2>&1; rc=$?; }
want_lines='guest: image exec 0x00100000|guest: APT notification 1 (HOME_BUTTON_1)|debug: a line of the game|'

# 1. the newest by default: record, save and the compared lines only
pull
H=$OUT/host/20261130-110000-2
if [ "$rc" -eq 0 ] && [ "$(tail -n 1 "$OUT/log.txt")" = "RECORDING: PULLED $H (1 input lines, 1 marks, 3 log lines, end frame 700)" ] &&
   grep -qx "replay: sh tools/recording.sh replay $H" "$OUT/log.txt" &&
   cmp -s "$D/20261130-110000-2/play.input" "$H/play.input" &&
   [ "$(cat "$H/save/savedata/save00.bin")" = "save of 20261130-110000-2" ] &&
   [ "$(tr '\n' '|' <"$H/guest.lines")" = "$want_lines" ] && [ ! -e "$H.part" ]; then :; else
  fail "pull of the newest (exit $rc)"; cat "$OUT/log.txt"; fi
# 1b. the same with the device's one-line ls (round 150's device run): the newest still found
rm -rf "$OUT/host"
FAKE_LS_ONE_LINE=1 DEV="$OUT/dev" ADB="$OUT/adb" RECORDINGS="$OUT/host" sh tools/recording.sh pull >"$OUT/log.txt" 2>&1; rc=$?
[ "$rc" -eq 0 ] && [ "$(tail -n 1 "$OUT/log.txt")" = "RECORDING: PULLED $H (1 input lines, 1 marks, 3 log lines, end frame 700)" ] ||
  { fail "pull of the newest with a one-line ls (exit $rc)"; cat "$OUT/log.txt"; }
# 2. by name; 3. again: the destination exists
pull 20261130-100000
[ "$rc" -eq 0 ] && [ "$(cat "$OUT/host/20261130-100000/save/savedata/save00.bin")" = "save of 20261130-100000" ] || fail "pull by name (exit $rc)"
pull 20261130-100000
[ "$rc" -eq 2 ] && grep -q '^RECORDING: ERROR .*20261130-100000 exists' "$OUT/log.txt" || fail "an existing destination (exit $rc)"
# 4. names that are not a recording's
for n in ../x notes 20261130-100000/.. 20261130-1000000 '20261130-100000;ls'; do
  pull "$n"
  [ "$rc" -eq 2 ] && grep -q "^RECORDING: ERROR \"$n\" is not a recording's name" "$OUT/log.txt" || fail "bad name $n (exit $rc)"
done
# 5. no recording at all; 6. no adb
rm -rf "$D"; mkdir -p "$D/notes"; pull
[ "$rc" -eq 2 ] && grep -q '^RECORDING: ERROR the app has no recording' "$OUT/log.txt" || fail "no recording (exit $rc)"
ADB="$OUT/none" sh tools/recording.sh pull >"$OUT/log.txt" 2>&1; rc=$?
[ "$rc" -eq 2 ] && grep -q '^RECORDING: ERROR no adb at ' "$OUT/log.txt" || fail "no adb (exit $rc)"
# 7. the filter alone
got=$(printf '%s\n' "guest: gx frame 600 lists 3 hash 00" "guest: capture build/x" "guest: STOP x" "svc 0x01 y" "dsp: 3 audio frames" "dsp: other" | sh tools/recording.sh lines | tr '\n' '|')
[ "$got" = "guest: STOP x|dsp: other|" ] || fail "the filter kept '$got'"
# 8. a replay with no frame to replay to (no end, no frame mark)
mkdir -p "$OUT/r/save"; printf '# --record-input\n1 A TOUCH up\n' >"$OUT/r/play.input"; : >"$OUT/r/guest.lines"
sh tools/recording.sh replay "$OUT/r" >"$OUT/log.txt" 2>&1; rc=$?
[ "$rc" -eq 2 ] && grep -q '^RECORDING: ERROR .* no frame to replay to' "$OUT/log.txt" || fail "replay without a frame (exit $rc)"

[ "$bad" -eq 0 ] && echo "RECORDING CHECK: PASS" || { echo "RECORDING CHECK: FAIL"; exit 1; }
