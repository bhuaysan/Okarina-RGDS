#!/bin/sh
# tests/rom: the ROM stage of the full gate (tools/preflight.sh; not an area of tests/run.sh).
# It needs the owner's ROM, which is never in git, and prints only lines and counts, never the
# game's bytes or frames (AGENTS.md §1; every frame stays under build/).
#
#   1. the real program, 60 frames: exit 4 and `guest: END after 60 frames`
#   2. tools/golden-check.sh against the accepted host set (build/golden/title-host/)
#   3. tools/golden-check.sh --device: the RG DS's frames in $DEVICE_FRAMES against the device set
#      ($DEVICE_SET, default the accepted build/golden/title-device-d33/, D35); without DEVICE_FRAMES a skip
#   4. the run checks (ROADMAP item 79): every tests/rom/checks/<name>.sh. A check gets the paths
#      in its environment (ELF, GUEST, ROM, OUT: its own empty directory) and prints, last, the
#      line its first `# expect: <line>` comment names; anything else is a FAIL. A check that
#      cannot run (an input outside the repository is missing) exits 0 with the last line
#      `skip <why>`: a named skip.
#
# Without the ROM file every part is one named skip. With it, a missing build/import/code.elf
# (a worktree: the uncommitted symlink to the main checkout's build/import) is a FAIL.
# Usage: sh tests/rom/run.sh                  the stage
#        sh tests/rom/run.sh --checks-only    part 4 alone, no ROM needed (ROM_CHECKS=<dir> to
#                                             run another directory's checks; tests/tools does)
# Prints "ROM STAGE: PASS", "ROM STAGE: SKIPPED" (no ROM) or "ROM STAGE: FAIL" (exit 1).
set -eu
cd "$(dirname "$0")/../.."
BUILD=${BUILD:-build}
ROM=${ROM:-"/home/ben/Projects/3DS Port OoT/Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci:0x2fd800:0x1c00c3f0"}
ROMFILE=${ROM%:*:*}
CHECKS=${ROM_CHECKS:-tests/rom/checks}
W=${ROM_STAGE_DIR:-$BUILD/rom-stage}   # the full gate's own dir (tools/preflight.sh); see there
fail=0

run_checks() {
  rm -rf "$W/romtool-cache"   # tests/rom/lib.sh: romtool output shared by the checks of this stage
  n=0
  for c in "$CHECKS"/*.sh; do
    [ -e "$c" ] || continue
    name=$(basename "$c" .sh); n=$((n + 1))
    want=$(sed -n 's/^# expect: //p' "$c" | head -n 1)
    out="$W/check-$name"; rm -rf "$out"; mkdir -p "$out"
    rc=0
    ELF=$BUILD/import/code.elf GUEST=$BUILD/guest/guest ROM=$ROM OUT=$out sh "$c" >"$out.txt" 2>&1 || rc=$?
    last=$(tail -n 1 "$out.txt")
    if [ -z "$want" ]; then
      echo "FAIL: ROM check $name has no '# expect: <line>' comment"; fail=1
    elif [ "$rc" -eq 0 ] && [ "$last" != "${last#skip }" ]; then
      echo "skip  ROM check $name: ${last#skip }"
    elif [ "$rc" -eq 0 ] && [ "$last" = "$want" ]; then
      echo "ok:   ROM check $name: $want"
    else
      echo "FAIL: ROM check $name (exit $rc): last line [$last], want [$want]"; fail=1
    fi
  done
  echo "note  ROM checks: $n in $CHECKS"
}

mkdir -p "$W"
if [ "${1:-}" = --checks-only ]; then
  run_checks
  [ "$fail" -eq 0 ] && echo "ROM STAGE: PASS" || { echo "ROM STAGE: FAIL"; exit 1; }
  exit 0
fi

if [ ! -f "$ROMFILE" ]; then
  echo "skip  ROM stage: no ROM at $ROMFILE (the 60-frame run, the goldens and the run checks were not run)"
  echo "ROM STAGE: SKIPPED"
  exit 0
fi
for f in "$BUILD/import/code.elf" "$BUILD/guest/guest" "$BUILD/pica-replay"; do
  [ -e "$f" ] || { echo "FAIL: the ROM stage needs $f (code.elf: romtool elf, or in a worktree the symlink build/import to the main checkout's)"; fail=1; }
done
[ "$fail" -eq 0 ] || { echo "ROM STAGE: FAIL"; exit 1; }

# 1. The real program, 60 frames, a fresh save directory.
rm -rf "$W/save60"; mkdir -p "$W/save60"
rc=0
sh tools/run-guest.sh "$BUILD/import/code.elf" 60 "$BUILD/guest/guest" --romfs "$ROM" \
  --save-dir "$W/save60" --frames 60 >"$W/run60.txt" 2>&1 || rc=$?
last=$(grep -a '^guest: ' "$W/run60.txt" | tail -n 1)
if [ "$rc" -eq 4 ] && [ "$last" = "guest: END after 60 frames" ]; then
  echo "ok:   the real program runs 60 frames: guest: END after 60 frames"
else
  echo "FAIL: the real program's 60 frames (exit $rc): $last"; fail=1
fi

# 2. The host goldens. A set that is missing or was made on another renderer cannot be compared:
#    a named skip (golden-check says why), never a pass.
rc=0
BUILD=$BUILD PICA_REPLAY=$BUILD/pica-replay sh tools/golden-check.sh >"$W/golden-host.txt" 2>&1 || rc=$?
last=$(tail -n 1 "$W/golden-host.txt")
case "$rc:$last" in
  "0:golden: PASS "*) echo "ok:   host goldens: ${last#golden: }" ;;
  "2:golden: ERROR missing golden"*|"2:golden: ERROR refusing to compare across renderers")
    echo "skip  host goldens: ${last#golden: ERROR }" ;;
  *) echo "FAIL: host goldens (exit $rc): $last"; fail=1 ;;
esac

# 3. The device goldens: the RG DS's frames, brought by a device round, against the device set.
if [ -n "${DEVICE_FRAMES:-}" ]; then
  rc=0
  # shellcheck disable=SC2086
  BUILD=$BUILD PICA_REPLAY=$BUILD/pica-replay sh tools/golden-check.sh --device "$DEVICE_FRAMES" ${DEVICE_SET:-} \
    >"$W/golden-device.txt" 2>&1 || rc=$?
  last=$(tail -n 1 "$W/golden-device.txt")
  if [ "$rc" -eq 0 ]; then echo "ok:   device goldens: ${last#golden: }"; else echo "FAIL: device goldens (exit $rc): $last"; fail=1; fi
else
  echo "skip  device goldens: no DEVICE_FRAMES given (the RG DS's <frame>-<top|bottom>-device.png)"
fi

# 4. The run checks (item 79).
run_checks

[ "$fail" -eq 0 ] && echo "ROM STAGE: PASS" || { echo "ROM STAGE: FAIL"; exit 1; }
