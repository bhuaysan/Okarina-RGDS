#!/bin/sh
# Savestates (docs/savestate.md), round 182's falsification: a damaged or hostile state whose
# records are well formed but whose values point outside guest memory must end by name before
# the guest runs ("guest: FAIL state-load: ...", exit 2), never run with them:
#   pc      THREAD #0's GuestCpu pc 0x50000000 (guest_resume pops it into pc: host code)
#   sp      THREAD #0's GuestCpu sp 0x50000000 (guest_resume pushes the pc there: a host write)
#   shared  the GSP block's OBJECT b (its mapped address) 0x50000000 (gsp_vblank writes there)
#   linear  MEMORY's linear heap end 0x50000000 (the next linear commit maps there, MAP_FIXED,
#           outside the reservation)
# and one case for each further address-valued field a state stores (below, with the line the
# refusal must name). tests/guest/run.sh runs it.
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
# hostile <name> <type> <nth> <payload offset> <u32> <what> [<reason>]: that word of the nth
# record of that type replaced (offsets and values may be comma lists of the same length: the
# words of one record); the load must end by name before any line of the program, and its FAIL
# line must contain <reason> when one is given.
hostile() {
  mkdir -p "$T/$1"
  python3 -c "
import struct,sys
d=bytearray(open(sys.argv[1],'rb').read()); t,k=(int(x,0) for x in sys.argv[3:5]); at=24; i=0
offs=[int(x,0) for x in sys.argv[5].split(',')]; vals=[int(x,0) for x in sys.argv[6].split(',')]
while at < len(d):
    tt,n=struct.unpack_from('<II',d,at)
    if tt == t and i == k:
        for off,v in zip(offs,vals): struct.pack_into('<I',d,at+8+off,v)
        break
    i += tt == t; at+=8+n
open(sys.argv[2]+'/guest.bin','wb').write(d)" "$T/src/guest.bin" "$T/$1" "$2" "$3" "$4" "$5"
  judge "$1" "$6" "${7:-}"
}
# judge <name> <what> <reason>: load $T/<name>; it must end by name, its FAIL line with <reason>.
judge() {
  (ulimit -c 0; sh tools/run-guest.sh "$img" 30 "$G" --gx-hash 1 --state-load "$T/$1" >"$T/$1.log" 2>&1)
  rc=$?
  if [ "$rc" -eq 2 ] && grep -a '^guest: FAIL state-load: ' "$T/$1.log" | grep -aqF -- "$3" &&
     ! grep -aq '^debug: \|^guest: STATE loaded' "$T/$1.log"; then
    checks=$((checks + 1))
  else
    echo "FAIL: $1: a state with $2 was not refused by name (exit $rc):"
    grep -a '^guest: \(STATE\|FAIL\|STOP\)\|^debug: \(PASS\|V frame 3 made\)\|^qemu' "$T/$1.log" | head -n 3
    fail=1
  fi
}
# THREAD record: GuestCpu at payload offset 336; sp at +0x34, pc at +0x3C (runtime/guest/guest.h).
hostile pc 8 0 $((336 + 0x3C)) 0x50000000 "a thread's pc outside guest memory" "its pc 0x50000000"
hostile sp 8 0 $((336 + 0x34)) 0x50000000 "a thread's sp outside guest memory" "its sp 0x50000000"
# OBJECT #5 is t_state_memory's GSP block (kind 5, memory block); b is the word at offset 12.
hostile shared 4 5 12 0x50000000 "the GSP block mapped outside guest memory" "memory block 5 is mapped at 0x50000000"
# MEMORY: commit total, then the linear heap's end.
hostile linear 3 0 4 0x50000000 "the linear heap's end outside guest memory" "the linear heap's end 0x50000000"

# The further address-valued fields (the fix's commit body lists every field and its check).
# THREAD: pc in mapped memory that is not the image's code; svc_site not pc - 4; sp below
# read-only memory (VRAM); the thread-local block and host stack the resume sets anew; the main
# thread's entry (threads_init leaves it 0); thread #1's entry and stack top (CreateThread's).
# pc and svc_site (+0xD4) moved together, so that only the pc's own check can refuse them.
hostile pc_site 8 0 $((336 + 0x3C)),$((336 + 0xD4)) 0x50000000,0x4FFFFFFC "a thread's pc and svc site outside guest memory" "its pc 0x50000000"
hostile pc_heap 8 0 $((336 + 0x3C)),$((336 + 0xD4)) 0x08000004,0x08000000 "a thread's pc in the heap" "its pc 0x08000004"
hostile pc_odd 8 0 $((336 + 0x3C)),$((336 + 0xD4)) 0x001002DE,0x001002DA "a thread's pc not word-aligned" "its pc 0x001002de"
hostile sp_odd 8 0 $((336 + 0x34)) 0x0FFFFF12 "a thread's sp not word-aligned" "its sp 0x0fffff12"
hostile svc_site 8 0 $((336 + 0xD4)) 0x50000000 "a thread's svc site not before its pc" "its pc 0x"
hostile sp_ro 8 0 $((336 + 0x34)) 0x1F000010 "a thread's sp in read-only VRAM" "its sp 0x1f000010"
hostile tls 8 0 $((336 + 0xCC)) 0x50000000 "a thread's TLS block outside the TLS area" "its thread-local block 0x50000000"
hostile host_sp 8 0 $((336 + 0xC8)) 0x50000000 "a thread's host stack set" "its host stack 0x50000000"
hostile main_entry 8 0 320 0x00100000 "the main thread with an entry" "its entry 0x00100000"
hostile entry 8 1 320 0x50000000 "a thread's entry outside guest memory" "its entry 0x50000000"
hostile stack_top 8 1 324 0x50000000 "a thread's stack top outside guest memory" "its stack top 0x50000000"
# OBJECT #5, the GSP block: its size a (offset 8) past the shared-block area; mapped at an
# address of the area that no stored range has. OBJECT #2, a session: service 4, an fs file
# (whose c would be a host descriptor).
hostile block_size 4 5 8 0x50000000 "a memory block larger than the shared-block area" "memory block 5 has the size 0x50000000"
hostile block_at 4 5 12 0x10001000 "a memory block mapped where no range is" "memory block 5 is mapped at 0x10001000"
hostile session 4 2 8 4 "an fs file session" "object 2 is a session of service 4"
# MEMORY: the linear heap's end below the stored linear range 0x14000000+0x3000, and unaligned.
hostile linear_low 3 0 4 0x14001000 "the linear heap's end below a stored linear range" "range 0x14000000+0x3000 is not one a run could have mapped"
hostile linear_odd 3 0 4 0x14003800 "the linear heap's end not page-aligned" "the linear heap's end 0x14003800"
# RANGE #6 (0x08010000+0x1000, the read-only heap commit): moved to where no call maps, past
# the guest's end, over the image; PAGES #0's address outside every range.
hostile range_where 1 6 0 0x02000000 "a range no call could have mapped" "range 0x02000000+0x1000 is not one a run could have mapped"
hostile range_out 1 6 0 0x50000000 "a range outside guest memory" "range 0x50000000+0x1000 is malformed"
hostile range_image 1 6 0 0x00100000 "a range over the image" "range 0x00100000+0x1000 is malformed"
hostile pages 2 0 0 0x50000000 "pages outside every range" "pages at 0x50000000"

# Memory the HLE writes after a load with no mprotect of its own must be stored writable.
# RANGE #2, the thread-local area (command buffers): stored read-only without contents.
hostile tls_ro 1 2 8,12 0,0 "the thread-local area stored read-only" "range 0x1ff82000+0x2000 is mapped here but not in the state"
# The GSP block (round 182's re-review): OBJECT c 1 (MapMemoryBlock's read-only right), its
# RANGE stored read-only without contents and its PAGES dropped, so that every other check
# holds; gsp::Gpu's VBlank queue write would fault in host code (exit 139).
mkdir -p "$T/gsp_ro"
python3 -c "
import struct,sys
d=bytearray(open(sys.argv[1],'rb').read()); at=24; recs=[]
while at < len(d):
    t,n=struct.unpack_from('<II',d,at); recs.append((at,t,n)); at+=8+n
    if t == 0: break
gsp=[at for at,t,n in recs if t == 9][0]
block=struct.unpack_from('<I',d,gsp+8+8)[0]            # StateGsp.shared: the block's index
o=[at for at,t,n in recs if t == 4][block]
addr=struct.unpack_from('<I',d,o+8+12)[0]; size=struct.unpack_from('<I',d,o+8+8)[0]
assert addr != 0
struct.pack_into('<I',d,o+8+16,1)                      # c: read-only
for at,t,n in recs:
    if t == 1 and struct.unpack_from('<II',d,at+8) == (addr,size):
        struct.pack_into('<II',d,at+8+8,0,0)           # writable 0, contents 0
for at,n in reversed([(at,n) for at,t,n in recs if t == 2 and struct.unpack_from('<I',d,at+8)[0] == addr]):
    del d[at:at+8+n]
open(sys.argv[2],'wb').write(d)" "$T/src/guest.bin" "$T/gsp_ro/guest.bin"
judge gsp_ro "the GSP block stored read-only" "the gsp::Gpu shared block is not read-write"
if [ "$fail" -eq 0 ]; then echo "STATE-HOSTILE: PASS $checks checks"; else echo "STATE-HOSTILE: FAIL"; exit 1; fi
