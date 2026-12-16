#!/bin/sh
# tests/guest64: the 64-bit guest (runtime/guest64/jit.cpp translates the game's code) against the
# 32-bit guest, which runs it as it is: both under qemu on this host, no game data.
# Run by tests/run.sh, or alone: sh tests/guest64/run.sh      RANDOM_SEEDS=<n>: more programs
. "$(dirname "$0")/../lib.sh"
W="$FIX/guest64"
NDK=${ANDROID_NDK:-$HOME/Tools/android-sdk/ndk/27.2.12479018}
if [ ! -x "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang" ] || ! command -v qemu-arm >/dev/null 2>&1 ||
   ! command -v qemu-aarch64 >/dev/null 2>&1 || ! unshare -Urpf true 2>/dev/null; then
  echo "skip  64-bit guest: no NDK, qemu-arm, qemu-aarch64 or user namespaces on this runner (no check was run)"
  area_done guest64
  exit 0
fi
mkdir -p "$W"
# Its own copies: tests/guest builds its own at the same time.
if sh tools/build-guest.sh "$W" >"$W/build.txt" 2>&1 && sh tools/build-guest64.sh "$W" >>"$W/build.txt" 2>&1 &&
   sh tests/guest/build.sh "$W/elf" >>"$W/build.txt" 2>&1; then
  echo "ok:   both guests and the synthetic programs build"
else
  echo "FAIL: 64-bit guest: a build failed"; tail -n 20 "$W/build.txt" | sed 's/^/      /'; fail=1
  area_done guest64
fi
G32="$W/guest"; G64="$W/guest64"

expect 0 "what the translator does not know ends the run by name" python3 tests/guest64/stops.py "$G64" "$W/stops"

# Every program of tests/guest, crashes and STOPs included: the same log and exit code.
(cd "$W/elf" && ls ./*.elf) | sed 's|^\./||; s|\.elf$||' |
  xargs -P "$(nproc)" -I{} sh tests/guest64/compare.sh {} "$W/elf" "$G32" "$G64" "$W/cmp" >"$W/cmp.txt" 2>/dev/null
n=$(grep -c '^SAME ' "$W/cmp.txt" || true); all=$(ls "$W"/elf/*.elf | wc -l)
if [ "$n" -eq "$all" ] && [ "$n" -gt 400 ]; then echo "ok:   $n synthetic programs: the same log and exit code as the 32-bit guest"
else echo "FAIL: $n of $all synthetic programs the same"; grep -v '^SAME ' "$W/cmp.txt" | sed 's/^/      /' | head -n 20; fail=1; fi

# Random code: registers, flags with Q and GE, VFP registers and the FPSCR after each block; memory
# too for the kinds memory and flags.
seeds=${RANDOM_SEEDS:-40}
for kind in words memory flags; do
  seq 1 "$seeds" | xargs -P "$(nproc)" -I{} sh tests/guest64/random.sh "$kind" {} "$G32" "$G64" "$W/random" >"$W/random.txt"
  n=$(grep -c '^SAME ' "$W/random.txt" || true)
  if [ "$n" -eq "$seeds" ]; then echo "ok:   $n random programs ($kind): the same registers, flags, FPSCR and memory"
  else echo "FAIL: $n of $seeds random programs ($kind) the same"; grep -v '^SAME ' "$W/random.txt" | sed 's/^/      /' | head -n 10; fail=1; fi
done

# The savestate scripts of tests/guest, with this guest, one after the other.
state() {  # <label> <verdict> <script> <args...>
  label=$1; verdict=$2; s=$3; shift 3
  if GUEST_SAVE_DIR="$W/$s.save" STATE_DIR="$W/$s" sh "tests/guest/$s.sh" "$G64" "$@" >"$W/$s.txt" 2>&1 && grep -q "^$verdict: PASS" "$W/$s.txt"; then
    echo "ok:   savestates, $label ($(grep "^$verdict: PASS" "$W/$s.txt" | cut -d' ' -f3-))"
  else
    echo "FAIL: savestates, $label"; grep FAIL "$W/$s.txt" | head -n 10 | sed 's/^/      /'; fail=1
  fi
}
state "a program split at every frame" STATE state 1 "$W/elf"
state "the services' programs split at every frame" STATE-SERVICES state_services "$W/elf"
state "damaged states refused" STATE-HOSTILE state_hostile "$W/elf"
state "a load over the player's saves" STATE-LIVE state_live "$W/elf"
# A state of the other guest holds another image (the 32-bit one's is patched): refused by name.
sh tools/run-guest.sh "$W/elf/t_state_kinds.elf" 30 "$G32" --gx-hash 1 --save-dir "$W/o32" --state-save-at 2 "$W/state32" >"$W/o32.txt" 2>&1 || true
rc=0; sh tools/run-guest.sh "$W/elf/t_state_kinds.elf" 30 "$G64" --gx-hash 1 --save-dir "$W/o64" --state-load "$W/state32" >"$W/o64.txt" 2>&1 || rc=$?
if grep -aq '^guest: STATE saved at frame 2' "$W/o32.txt" && [ "$rc" -eq 2 ] && grep -aq '^guest: FAIL state-load: ' "$W/o64.txt"; then
  echo "ok:   a savestate of the 32-bit guest is refused before the program runs"
else echo "FAIL: a savestate of the 32-bit guest: exit $rc"; tail -n 3 "$W/o64.txt" | sed 's/^/      /'; fail=1; fi
area_done guest64
