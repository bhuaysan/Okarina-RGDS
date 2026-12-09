#!/bin/sh
# The owner's recorded play (ROADMAP item 104, round 150): pull a recording from the app on the RG
# DS and replay it on the host to the same guest frame with the same guest log.
#
# Usage:
#   sh tools/recording.sh pull [<name>]   fetch files/recordings/<name>/ of the app (default: the
#                                         newest) to build/recordings/<name>/ (never in git):
#                                         play.input (the guest's record, docs/guest-process.md
#                                         section 11), save/ (the save as it was before the run),
#                                         guest.lines (the lines of its guest.log that a replay
#                                         compares, filtered on the device: the log can be
#                                         hundreds of MB). Prints the replay command.
#   sh tools/recording.sh replay <dir>    run the real program with <dir>/play.input as
#                                         --input-script and a fresh copy of <dir>/save as
#                                         --save-dir up to the record's "# end at frame <n>",
#                                         and compare its lines with <dir>/guest.lines.
#   sh tools/recording.sh lines           the filter itself: stdin to stdout (for tests).
#
# The lines compared: every line of the guest's log but those that only say where the input came
# from or how the run was hosted, which differ between the app's run and the replay by design:
#   svc ...                      the per-call lines (kept in memory under the app, the last 64
#                                printed after its end; every call printed in a replay)
#   guest: input ..., guest: app ...    the app's samples, marks and HOME/SLEEP as the guest took
#                                them (the record holds them), and the replay's anchor lines
#   guest: record-input, boundary, capture, net seccomp, MEASURE    the options' own lines, and
#                                the seccomp filter, which depends on the host's kernel
#   guest: END ..., dsp: <n> audio frames    how the run ended: the app asked it to stop; the
#                                replay ends after the record's frames (checked by its exit 4)
#   guest: gx ...                the replay's GX fingerprint (--gx-hash 600), compared on its own:
# The log shows little of what the game did (the real program's, svc and input lines aside, is 3
# lines at the title), so the replay is also compared by the GX fingerprint: the record's
# "# frame <n> gx <lists> <hash>" (every 600 frames: the command lists the game had handed to the
# GPU by then, counted and hashed; docs/guest-process.md section 11) must be the replay's
# "guest: gx frame <n> lists <lists> hash <hash>", for every such frame up to the replay's last.
# The app's lines must be the replay's first lines, all of them in order: the replay runs MARGIN
# (default 300) frames past the record's end frame, since the app's guest may still print the
# game's answer to its last input after it (a HOME as the app ends), so more lines may follow. A record without "# end at frame <n>" (the guest was killed) is replayed
# to its last "# frame <n> ..." (every 600 frames), and then the replay's lines must be the app's
# first lines: the app's run went on past that frame.
#
# Prints exactly one last line:
#   RECORDING: PULLED <dir> ...             pull succeeded (exit 0)
#   REPLAY: SAME <k> lines and <j> GX fingerprints through frame <n> (<e> more lines in the replay)
#   REPLAY: SAME <k> lines and <j> GX fingerprints through frame <n>, the last of a killed run
#           (<e> more lines in the app)                                          (both exit 0)
#   REPLAY: DIFF at line <i>: ...           the first line that differs (exit 1)
#   RECORDING: ERROR <what>                 it could not pull or replay (exit 2)
# Environment: ADB (the adb binary), SERIAL (adb -s), RECORDINGS (where pull puts them; default
#   build/recordings), ROM (as tools/golden-check.sh), BUILD
#   (default build: guest/guest and import/code.elf), MARGIN (frames replayed past the end frame;
#   default 300), TIMEOUT (seconds for the replay; default
#   60 + frames / 20).
set -eu
cd "$(dirname "$0")/.."
err() { echo "RECORDING: ERROR $*"; exit 2; }
APP=dev.okarina.app
FILTER='^svc|^guest: (input |app |record-input |boundary |capture |net seccomp|MEASURE |END |gx )|^dsp: [0-9]+ audio frames$'
lines() { grep -a -v -E "$FILTER" || true; }

case ${1:-} in
  lines)
    lines ;;
  pull)
    ADB=${ADB:-/home/ben/Tools/android-sdk/platform-tools/adb}
    [ -x "$ADB" ] || err "no adb at $ADB (set ADB)"
    adb() { if [ -n "${SERIAL:-}" ]; then "$ADB" -s "$SERIAL" "$@"; else "$ADB" "$@"; fi; }
    NAME=${2:-}
    if [ -z "$NAME" ]; then
      # The RG DS's ls prints the names on one line when its output is no terminal (the device
      # run of round 150): any whitespace separates them.
      NAME=$(adb exec-out run-as "$APP" ls files/recordings 2>/dev/null | tr -s ' \t\r' '\n\n\n' |
             grep -E '^[0-9]{8}-[0-9]{6}(-[2-9])?$' | sort | tail -n 1 || true)
      [ -n "$NAME" ] || err "the app has no recording (files/recordings is empty or missing)"
    fi
    echo "$NAME" | grep -qE '^[0-9]{8}-[0-9]{6}(-[2-9])?$' || err "\"$NAME\" is not a recording's name"
    SRC=files/recordings/$NAME
    DST=${RECORDINGS:-build/recordings}/$NAME
    [ ! -e "$DST" ] || err "$DST exists: move it away first"
    mkdir -p "$DST.part"
    adb exec-out run-as "$APP" cat "$SRC/play.input" >"$DST.part/play.input"
    grep -q '^# --record-input' "$DST.part/play.input" || err "$SRC/play.input is not a record"
    adb exec-out run-as "$APP" tar -cf - -C "$SRC" save >"$DST.part/save.tar"
    tar -xf "$DST.part/save.tar" -C "$DST.part" && rm -f "$DST.part/save.tar"
    [ -d "$DST.part/save" ] || err "$SRC/save was not fetched"
    # The log filtered on the device (single quotes: the device's shell gets the pattern whole).
    adb exec-out "run-as $APP grep -a -v -E '$FILTER' $SRC/guest.log" >"$DST.part/guest.lines"
    [ -s "$DST.part/guest.lines" ] || err "$SRC/guest.log gave no line to compare"
    mv "$DST.part" "$DST"
    END=$(sed -n 's/^# end at frame \([0-9]*\)$/\1/p' "$DST/play.input")
    echo "replay: sh tools/recording.sh replay $DST"
    echo "RECORDING: PULLED $DST ($(grep -vc '^#' "$DST/play.input") input lines, $(grep -c '^# mark' "$DST/play.input" || true) marks, $(wc -l <"$DST/guest.lines") log lines, end frame ${END:-none})"
    ;;
  replay)
    DIR=${2:-}
    [ -n "$DIR" ] && [ -f "$DIR/play.input" ] && [ -d "$DIR/save" ] && [ -f "$DIR/guest.lines" ] ||
      err "usage: sh tools/recording.sh replay <dir with play.input, save/ and guest.lines>"
    N=$(sed -n 's/^# end at frame \([0-9]*\)$/\1/p' "$DIR/play.input")
    KILLED=0
    if [ -z "$N" ]; then
      N=$(sed -n 's/^# frame \([0-9]*\) gx .*/\1/p' "$DIR/play.input" | tail -n 1)
      KILLED=1
    fi
    [ -n "$N" ] || err "$DIR/play.input has neither \"# end at frame <n>\" nor \"# frame <n>\": no frame to replay to"
    BUILD=${BUILD:-build}
    ROM=${ROM:-"/home/ben/Projects/3DS Port OoT/Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci:0x2fd800:0x1c00c3f0"}
    ROM=$(sh tools/rom-range.sh "$ROM") || exit 2   # a plain file gets its range from romtool (item 145)
    IMAGE=${IMAGE:-$BUILD/import/code.elf}
    [ -f "$IMAGE" ] && [ -x "$BUILD/guest/guest" ] || err "no $IMAGE or $BUILD/guest/guest"
    WORK=$(mktemp -d)
    trap 'rm -rf "$WORK"' EXIT
    cp -R "$DIR/save" "$WORK/save"
    # Round 150 (the device run): the app's last lines can be the game's answer to its last input,
    # printed a few frames after the record's end frame (a HOME right before the app ends: the
    # game's JumpToHomeMenu follows) - the app's guest ran on while the app ended. So a whole
    # record is replayed MARGIN frames (default 300) past its end frame; the comparison stays "the
    # app's lines are the replay's first lines", the fingerprints only up to the end frame. A
    # killed run's record is replayed to its last mark exactly (the app's lines go on past it).
    RUN=$N
    [ "$KILLED" -eq 1 ] || RUN=$((N + ${MARGIN:-300}))
    # The app's guest ran with the levers its own log names ("guest: lever divider 1" is bit 4,
    # "guest: lever panel" bit 8: runtime/guest/main.cpp); the replay needs the same, or the
    # game hands the GPU other command lists.
    LEVER=0
    grep -qx 'guest: lever divider 1' "$DIR/guest.lines" && LEVER=$((LEVER + 4))
    grep -qx 'guest: lever panel' "$DIR/guest.lines" && LEVER=$((LEVER + 8))
    set +e
    sh tools/run-guest.sh "$IMAGE" "${TIMEOUT:-$((60 + RUN / 20))}" "$BUILD/guest/guest" --romfs "$ROM" \
      --save-dir "$WORK/save" --frames "$RUN" --input-script "$DIR/play.input" --gx-hash 600 \
      --lever "$LEVER" >"$WORK/log" 2>&1
    rc=$?
    set -e
    lines <"$WORK/log" >"$DIR/replay.lines"
    [ "$rc" -eq 4 ] && [ "$(grep -a '^guest: END' "$WORK/log")" = "guest: END after $RUN frames" ] ||
      { tail -n 3 "$WORK/log"; echo "REPLAY: DIFF the replay did not end after $RUN frames (exit $rc)"; exit 1; }
    # The GX fingerprints: the record's, up to frame N, against the replay's.
    sed -n 's/^# frame \([0-9]*\) gx \([0-9]*\) \([0-9a-f]*\)$/\1 \2 \3/p' "$DIR/play.input" |
      awk -v n="$N" '$1 <= n' >"$WORK/gx-app"
    sed -n 's/^guest: gx frame \([0-9]*\) lists \([0-9]*\) hash \([0-9a-f]*\)$/\1 \2 \3/p' "$WORK/log" |
      awk -v n="$N" '$1 <= n' >"$WORK/gx-replay"
    J=$(wc -l <"$WORK/gx-app")
    if ! cmp -s "$WORK/gx-app" "$WORK/gx-replay"; then
      echo "app:    $(diff "$WORK/gx-app" "$WORK/gx-replay" | sed -n 's/^< //p' | head -n 1) (frame, lists, hash)"
      echo "replay: $(diff "$WORK/gx-app" "$WORK/gx-replay" | sed -n 's/^> //p' | head -n 1)"
      echo "REPLAY: DIFF the GX fingerprint: the game handed other command lists to the GPU"
      exit 1
    fi
    lines <"$DIR/guest.lines" >"$WORK/app"
    K=$(wc -l <"$WORK/app")
    R=$(wc -l <"$DIR/replay.lines")
    # The shorter side (the app's, or the replay's of a killed run) is the other's first lines.
    if [ "$KILLED" -eq 0 ]; then SHORT=$WORK/app; LONG=$DIR/replay.lines; M=$K; else SHORT=$DIR/replay.lines; LONG=$WORK/app; M=$R; fi
    head -n "$M" "$LONG" >"$WORK/head"
    if [ "$(wc -l <"$WORK/head")" -eq "$M" ] && cmp -s "$WORK/head" "$SHORT"; then
      if [ "$KILLED" -eq 0 ]; then echo "REPLAY: SAME $K lines and $J GX fingerprints through frame $N ($((R - K)) more lines in the replay)"
      else echo "REPLAY: SAME $R lines and $J GX fingerprints through frame $N, the last of a killed run ($((K - R)) more lines in the app)"; fi
    else
      I=$(awk 'NR == FNR { a[NR] = $0; n = NR; next } FNR > n || $0 != a[FNR] { print FNR; found = 1; exit }
               END { if (!found) print n + 1 }' "$WORK/head" "$SHORT")
      echo "app:    $(sed -n "${I}p" "$WORK/app")"
      echo "replay: $(sed -n "${I}p" "$DIR/replay.lines")"
      echo "REPLAY: DIFF at line $I of $M (the app's lines: $DIR/guest.lines; the replay's: $DIR/replay.lines)"
      exit 1
    fi
    ;;
  *)
    err "usage: sh tools/recording.sh pull [<name>] | replay <dir> | lines" ;;
esac
