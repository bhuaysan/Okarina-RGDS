#!/bin/sh
# Savestates (docs/savestate.md), round 182's falsification: a damaged or hostile state whose
# records are well formed but whose values point outside guest memory must end by name before
# the guest runs ("guest: FAIL state-load: ...", exit 2), never run with them:
#   pc      THREAD #0's GuestCpu pc 0x50000000 (guest_resume pops it into pc: host code)
#   sp      THREAD #0's GuestCpu sp 0x50000000 (guest_resume pushes the pc there: a host write)
#   shared  the GSP block's OBJECT b (its mapped address) 0x50000000 (gsp_vblank writes there)
#   linear  MEMORY's linear heap end 0x50000000 (the next linear commit maps there, MAP_FIXED,
#           outside the reservation)
# BLOCKER at round 182's merge: none of the four is checked; each FAILs here. Wire this script
# into tests/guest/run.sh with the fix.
# Usage: sh tests/guest/state_hostile.sh [guest-binary] [fixture-dir]
#        defaults: build/guest/guest, build/fixtures/guest (tests/guest/build.sh fills it)
# Prints "STATE-HOSTILE: PASS <n> checks" or what ran and "STATE-HOSTILE: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
T=${STATE_DIR:-build/state-hostile}
rm -rf "$T"
mkdir -p "$T"
img=$FX/t_state_memory.elf
fail=0
checks=0
sh tools/run-guest.sh "$img" 30 "$G" --gx-hash 1 --state-save-at 2 "$T/src" >"$T/src.log" 2>&1
if [ ! -f "$T/src/guest.bin" ]; then
  echo "FAIL: no state of t_state_memory at frame 2"; echo "STATE-HOSTILE: FAIL"; exit 1
fi
# hostile <name> <type> <nth> <payload offset> <u32>: that word of the nth record of that type
# replaced; the load must end by name before any line of the program.
hostile() {
  mkdir -p "$T/$1"
  python3 -c "
import struct,sys
d=bytearray(open(sys.argv[1],'rb').read()); t,k,off,v=(int(x,0) for x in sys.argv[3:7]); at=24; i=0
while at < len(d):
    tt,n=struct.unpack_from('<II',d,at)
    if tt == t and i == k:
        struct.pack_into('<I',d,at+8+off,v); break
    i += tt == t; at+=8+n
open(sys.argv[2]+'/guest.bin','wb').write(d)" "$T/src/guest.bin" "$T/$1" "$2" "$3" "$4" "$5"
  (ulimit -c 0; sh tools/run-guest.sh "$img" 30 "$G" --gx-hash 1 --state-load "$T/$1" >"$T/$1.log" 2>&1)
  rc=$?
  if [ "$rc" -eq 2 ] && grep -aq '^guest: FAIL state-load: ' "$T/$1.log" &&
     ! grep -aq '^debug: \|^guest: STATE loaded' "$T/$1.log"; then
    checks=$((checks + 1))
  else
    echo "FAIL: $1: a state with $6 was not refused by name (exit $rc):"
    grep -a '^guest: \(STATE\|FAIL\|STOP\)\|^debug: \(PASS\|V frame 3 made\)' "$T/$1.log" | head -n 3
    fail=1
  fi
}
# THREAD record: GuestCpu at payload offset 336; sp at +0x34, pc at +0x3C (runtime/guest/guest.h).
hostile pc 8 0 $((336 + 0x3C)) 0x50000000 "a thread's pc outside guest memory"
hostile sp 8 0 $((336 + 0x34)) 0x50000000 "a thread's sp outside guest memory"
# OBJECT #5 is t_state_memory's GSP block (kind 5, memory block); b is the word at offset 12.
hostile shared 4 5 12 0x50000000 "the GSP block mapped outside guest memory"
# MEMORY: commit total, then the linear heap's end.
hostile linear 3 0 4 0x50000000 "the linear heap's end outside guest memory"
if [ "$fail" -eq 0 ]; then echo "STATE-HOSTILE: PASS $checks checks"; else echo "STATE-HOSTILE: FAIL"; exit 1; fi
