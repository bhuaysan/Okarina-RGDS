#!/bin/sh
# Savestates (docs/savestate.md), round 182's re-review: the GSP block stored read-only. Its
# OBJECT c 1 (MapMemoryBlock's read-only right), its RANGE (0x10000000) stored read-only without
# contents and its PAGES record dropped: every check of 4128ffc holds (the block is mapped at a
# stored range whose writability matches c), but no run can store it - gsp::Gpu makes its block
# with c 3 (ipc_gsp.cpp) - and the block is written into a read-only page right after the load:
# here by V's drain (guest code); with V's THREAD parked on another event, by gsp::Gpu's VBlank
# queue write (host code). Both exit 139. The load must end by name before the guest runs.
# BLOCKER at round 182's merge (crash): FAILs on 4128ffc. Fold into state_hostile.sh with the fix.
# Usage: sh tests/guest/state_hostile_gsp.sh [guest-binary] [fixture-dir]
# Prints "STATE-HOSTILE-GSP: PASS" or what ran and "STATE-HOSTILE-GSP: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
T=${STATE_DIR:-build/state-hostile-gsp}
rm -rf "$T"
mkdir -p "$T/ro"
img=$FX/t_state_memory.elf
sh tools/run-guest.sh "$img" 30 "$G" --gx-hash 1 --state-save-at 2 "$T/src" >"$T/src.log" 2>&1
if [ ! -f "$T/src/guest.bin" ]; then
  echo "FAIL: no state of t_state_memory at frame 2"; echo "STATE-HOSTILE-GSP: FAIL"; exit 1
fi
python3 -c "
import struct,sys
d=bytearray(open(sys.argv[1],'rb').read())
gsp=None; obj=0; at=24; recs=[]
while at < len(d):
    t,n=struct.unpack_from('<II',d,at); recs.append((at,t,n)); at+=8+n
    if t == 0: break
gsp=[at for at,t,n in recs if t == 9][0]
block=struct.unpack_from('<I',d,gsp+8+8)[0]            # StateGsp.shared: the block's index
objs=[at for at,t,n in recs if t == 4]
o=objs[block]; addr=struct.unpack_from('<I',d,o+8+12)[0]; size=struct.unpack_from('<I',d,o+8+8)[0]
assert addr != 0
struct.pack_into('<I',d,o+8+16,1)                      # c: read-only
for at,t,n in recs:
    if t == 1 and struct.unpack_from('<II',d,at+8) == (addr,size):
        struct.pack_into('<II',d,at+8+8,0,0)           # writable 0, contents 0
drop=[(at,n) for at,t,n in recs if t == 2 and struct.unpack_from('<I',d,at+8)[0] == addr]
for at,n in reversed(drop): del d[at:at+8+n]
open(sys.argv[2],'wb').write(d)" "$T/src/guest.bin" "$T/ro/guest.bin"
(ulimit -c 0; sh tools/run-guest.sh "$img" 30 "$G" --gx-hash 1 --state-load "$T/ro" >"$T/ro.log" 2>&1)
rc=$?
if [ "$rc" -eq 2 ] && grep -aq '^guest: FAIL state-load: ' "$T/ro.log" &&
   ! grep -aq '^debug: \|^guest: STATE loaded' "$T/ro.log"; then
  echo "STATE-HOSTILE-GSP: PASS"
else
  echo "FAIL: a state with the GSP block stored read-only was not refused by name (exit $rc):"
  grep -a '^guest: \(STATE\|FAIL\|STOP\|gx\)\|^qemu' "$T/ro.log" | head -n 3
  echo "STATE-HOSTILE-GSP: FAIL"; exit 1
fi
