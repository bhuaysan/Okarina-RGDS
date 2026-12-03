#!/bin/sh
# Savestates of the real program (ROADMAP item 131, D43; docs/savestate.md): a run saved at
# frame N and loaded in a new process must go on to frame M exactly as the run that was never
# interrupted.
#
# Usage: sh tools/state-same.sh <route> <N> <M>        (1 <= N < M)
#   route   title (no input), or a name with docs/input/<route>.input as its --input-script
#           (menu, sword, ...). The menu route needs the owner's save (docs/input/menu.input):
#           SAVE, default <main checkout>/build/owner-save-20261128/tree, holding savedata/.
#   A  the real program to frame M with --gx-hash 1                 (a fresh copy of SAVE)
#   B  the same to frame N with --state-save-at N <state>            (a fresh copy of SAVE)
#   L  --state-load <state> to frame M, with an empty --save-dir: the state brings the save files
# A's lines after "guest: enter" must be B's lines up to "guest: STATE saved" followed by L's
# lines after "guest: STATE loaded", compared twice: the GX fingerprint lines ("guest: gx frame
# <n> lists <l> hash <h>", one per frame) alone, and every other line filtered as
# tools/recording.sh filters a replay (svc lines, input and option lines, END). A and L end
# with exit 4 and "guest: END after M frames", B with "guest: END after N frames", no STOP.
# A and L also save at frame M (their own STATE lines are not compared) and write --audio-out:
# the two states must be the same records but for an open save file's host descriptor, with the
# same save files, and L's sound the end of A's (what the GPU's command lists and the log do not
# show: VRAM, the DSP's voices, every service's state).
# Environment: ROM (as tools/golden-check.sh), BUILD (guest/guest, import/code.elf; default
#   build), SAVE (above), WORK (a directory for the runs, kept; default a fresh one under BUILD,
#   removed at the end), TIMEOUT (seconds per run; default 60 + M / 20).
# Prints exactly one last line:
#   STATE: SAME <route> saved at N, loaded to M: <g> GX fingerprints, <k> lines      (exit 0)
#   STATE: DIFF <route> <what>: the first difference                                  (exit 1)
#   STATE: ERROR <what>                                                               (exit 2)
set -eu
cd "$(dirname "$0")/.."
err() { echo "STATE: ERROR $*"; exit 2; }
ROUTE=${1:-}
N=${2:-}
M=${3:-}
[ -n "$ROUTE" ] && [ -n "$N" ] && [ -n "$M" ] || err "usage: sh tools/state-same.sh <route> <N> <M>"
case $N$M in *[!0-9]*) err "N and M must be whole numbers" ;; esac
[ "$N" -ge 1 ] && [ "$N" -lt "$M" ] || err "want 1 <= N < M"
BUILD=${BUILD:-build}
ROM=${ROM:-"/home/ben/Projects/3DS Port OoT/Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci:0x2fd800:0x1c00c3f0"}
[ -f "${ROM%:*:*}" ] || err "no ROM at ${ROM%:*:*}"
for f in "$BUILD/guest/guest" "$BUILD/import/code.elf"; do [ -e "$f" ] || err "missing $f"; done
INPUT=
if [ "$ROUTE" != title ]; then
  INPUT=docs/input/$ROUTE.input
  [ -e "$INPUT" ] || err "no input script $INPUT"
fi
if [ "$ROUTE" = menu ] && [ -z "${SAVE:-}" ]; then
  COMMON=$(git rev-parse --git-common-dir) || err "not a git checkout"
  SAVE=$(cd "$COMMON/.." && pwd)/build/owner-save-20261128/tree
fi
SAVE=${SAVE:-}
[ -z "$SAVE" ] || [ -d "$SAVE" ] || err "SAVE $SAVE is not a directory"
TIMEOUT=${TIMEOUT:-$((60 + M / 20))}
if [ -n "${WORK:-}" ]; then
  mkdir -p "$WORK" || err "cannot make $WORK"
else
  mkdir -p "$BUILD" || err "cannot make $BUILD"
  WORK=$(mktemp -d "$BUILD/state-same.XXXXXX") || err "cannot make a work dir in $BUILD"
  trap 'rm -rf "$WORK"' EXIT
fi
rm -rf "$WORK/a.save" "$WORK/b.save" "$WORK/l.save" "$WORK/state" "$WORK/state.tmp"
for d in a b l; do mkdir -p "$WORK/$d.save"; done
for d in a b; do [ -z "$SAVE" ] || cp -pR "$SAVE/." "$WORK/$d.save/" || err "cannot copy SAVE $SAVE"; done

run() {  # run <tag> <frames> [options]: the log in $WORK/<tag>.log, which must end at END
  tag=$1 frames=$2
  shift 2
  rc=0
  # shellcheck disable=SC2086
  sh tools/run-guest.sh "$BUILD/import/code.elf" "$TIMEOUT" "$BUILD/guest/guest" --romfs "$ROM" \
    --save-dir "$WORK/$tag.save" --frames "$frames" --gx-hash 1 ${INPUT:+--input-script "$INPUT"} "$@" \
    >"$WORK/$tag.log" 2>&1 || rc=$?
  last=$(grep -a '^guest: ' "$WORK/$tag.log" | tail -n 1)
  [ "$rc" -eq 4 ] && [ "$last" = "guest: END after $frames frames" ] ||
    err "run $tag ended with exit $rc: $last"
}
rm -rf "$WORK/a.state" "$WORK/l.state" "$WORK/a.wav" "$WORK/l.wav"
run a "$M" --state-save-at "$M" "$WORK/a.state" --audio-out "$WORK/a.wav"
run b "$N" --state-save-at "$N" "$WORK/state"
for t in a:$M b:$N; do
  grep -aq "^guest: STATE saved at frame ${t#*:} " "$WORK/${t%:*}.log" ||
    err "run ${t%:*} saved no state: $(grep -a '^guest: STATE' "$WORK/${t%:*}.log" || echo 'no STATE line')"
done
run l "$M" --state-load "$WORK/state" --state-save-at "$M" "$WORK/l.state" --audio-out "$WORK/l.wav"
grep -aq "^guest: STATE saved at frame $M " "$WORK/l.log" || err "run l saved no state at frame $M"

after() { sed -n "/$2/,\$p" "$1" | tail -n +2; }   # the lines after the first that matches
upto() { sed -n "/$1/q;p"; }                       # the lines before the first that matches
after "$WORK/a.log" '^guest: enter ' | grep -av '^guest: STATE saved at frame ' >"$WORK/a.body"
{ after "$WORK/b.log" '^guest: enter ' | upto '^guest: STATE saved'
  after "$WORK/l.log" '^guest: STATE loaded' | grep -av '^guest: STATE saved at frame '; } >"$WORK/split.body"
grep -a '^guest: gx ' "$WORK/a.body" >"$WORK/a.gx" || true
grep -a '^guest: gx ' "$WORK/split.body" >"$WORK/split.gx" || true
sh tools/recording.sh lines <"$WORK/a.body" >"$WORK/a.lines"
sh tools/recording.sh lines <"$WORK/split.body" >"$WORK/split.lines"
g=$(wc -l <"$WORK/a.gx")
[ "$g" -eq "$M" ] || err "run a printed $g GX fingerprints, not $M"
first() {  # first <a> <b>: the first line that differs, as "line <i>: <a> | <b>"
  diff "$1" "$2" >/dev/null && return 1
  awk 'NR==FNR { a[FNR] = $0; n = FNR; next }
       a[FNR] != $0 { print "line " FNR ": " a[FNR] " | " $0; found = 1; exit }
       END { if (!found) print "line " (FNR + 1) ": one ends first" }' "$1" "$2"
}
if d=$(first "$WORK/a.gx" "$WORK/split.gx"); then
  echo "STATE: DIFF $ROUTE GX fingerprints: $d"; exit 1
fi
if d=$(first "$WORK/a.lines" "$WORK/split.lines"); then
  echo "STATE: DIFF $ROUTE lines: $d"; exit 1
fi
# What no line shows: both runs saved again at frame M must hold the same state - every byte of
# guest memory (VRAM included), every kernel object and service record - but for the host
# descriptor of an open save file (an fs file session's c: the loaded run opened its own), and the
# same save files; and the sound the loaded run made must be the end of A's.
python3 - "$WORK/a.state/guest.bin" "$WORK/l.state/guest.bin" >"$WORK/states.txt" <<'EOF' || { echo "STATE: DIFF $ROUTE the states at frame $M: $(cat "$WORK/states.txt")"; exit 1; }
import struct, sys
def records(path):
    d = bytearray(open(path, 'rb').read())
    at, out = 24, []
    while at < len(d):
        t, n = struct.unpack_from('<II', d, at)
        body = d[at + 8:at + 8 + n]
        # OBJECT: kind 4 (session) of service 4 (an fs file) with c != 0: c is a host descriptor
        if t == 4 and struct.unpack_from('<II', body, 0) [0] == 4 and struct.unpack_from('<I', body, 8)[0] == 4 \
                and struct.unpack_from('<I', body, 16)[0] != 0:
            struct.pack_into('<I', body, 16, 1)
        out.append((t, bytes(body)))
        at += 8 + n
    return d[:24], out
ha, ra = records(sys.argv[1])
hb, rb = records(sys.argv[2])
if ha != hb:
    print('the headers differ'); sys.exit(1)
for i, (x, y) in enumerate(zip(ra, rb)):
    if x != y:
        print('record %d (type %d, type %d) differs' % (i, x[0], y[0])); sys.exit(1)
if len(ra) != len(rb):
    print('%d records against %d' % (len(ra), len(rb))); sys.exit(1)
print('%d records' % len(ra))
EOF
if ! diff -r "$WORK/a.state/savedata" "$WORK/l.state/savedata" >/dev/null 2>&1 &&
   { [ -e "$WORK/a.state/savedata" ] || [ -e "$WORK/l.state/savedata" ]; }; then
  echo "STATE: DIFF $ROUTE the save files at frame $M"; exit 1
fi
python3 -c "
import sys
a=open(sys.argv[1],'rb').read()[44:]; b=open(sys.argv[2],'rb').read()[44:]
sys.exit(0 if len(b) <= len(a) and a[len(a)-len(b):] == b else 1)" "$WORK/a.wav" "$WORK/l.wav" ||
  { echo "STATE: DIFF $ROUTE the sound after the load is not the end of the uninterrupted run's"; exit 1; }
echo "STATE: SAME $ROUTE saved at $N, loaded to $M: $g GX fingerprints, $(wc -l <"$WORK/a.lines") lines, the states at $M equal ($(cat "$WORK/states.txt")), $(($(wc -c <"$WORK/l.wav") - 44)) bytes of sound"
