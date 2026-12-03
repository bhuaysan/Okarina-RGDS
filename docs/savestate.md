# Savestates — the guest's half, format version 1

ROADMAP item 131, decision D43; spike S21 (`docs/spikes/S21-state-resume.md`). The guest process
writes its state at a frame boundary into a directory, and a new process starts from it. The
code is `runtime/hle/state.cpp` (format, module table, save, load), `state_memory.cpp` (which
memory is stored, how a load maps it), the scheduler's part in `threads.cpp` and
`guest_resume` in `runtime/guest/entry.s`. The renderer's half (D43) is not here.

## Interface

- `--state-save-at <frame> <dir>`: at VBlank pair `<frame>` the state goes into `<dir>`
  (`guest: STATE saved at frame <n> to <dir>: ...`) and the run goes on; the exit code is the
  run's own. A moment that cannot be saved prints one line
  `guest: STATE refused at frame <n>: <reason>` and the run goes on unchanged; nothing is written.
- `--state-load <dir>`: after the image is loaded, patched and `hle_init` has run, the state
  replaces the process (`guest: STATE loaded from <dir>: ...`) and every guest thread goes on
  where it was. Give the same image and the same other switches (`--frames`, `--gx-hash`,
  `--input-script`, ...): they are not in the state. A state that does not fit ends the process
  with `guest: FAIL state-load: <reason>` (exit 2) before any guest instruction runs.
- Neither goes with `--capture` or `--boundary` yet: `--state-load` refuses them, a save while
  they are on is refused (rule below).

## The save point

One place: `idle_vblank` in `threads.cpp`, for a VBlank pair, right after `++g_frames` and
`capture_frame`, before the frame's input (`hid_input_frame`). No thread holds the guest lock
then. Every thread is parked in WaitSynchronizationN, ArbitrateAddress or SleepThread with time
left, or was just woken by the pair with its results already written into its `GuestCpu`
(round 181); a thread that never ran or was preempted is ready, and a ready thread always gets the
lock before the clock moves, so neither occurs (both are refused by name if they ever do).
The rest of `idle_vblank` is `idle_vblank_rest(pair, timeout)`, and `hand_over`'s loop is
`hand_over_rest()`: a load enters both, so the loaded run takes frame `<n>`'s input itself
(with `--gx-hash`, frame `<n>`'s fingerprint line comes from the loaded run).

## Files in `<dir>`

The directory is written as `<dir>.tmp` and put in place by one `rename` (an old `<dir>` is
swapped with `renameat2(RENAME_EXCHANGE)` and then removed), so a kill during a save leaves the
old state or none, never a partial one.

`meta.txt`, for people: `format`, `frame`, `ticks`, `image-fnv1a64`, `writable-bytes`,
`stored-bytes`, one per line. A load does not read it.

`guest.bin`, after the model of the capture file (`docs/pica-capture.md`); every number
little-endian:

| Offset | Type | Value |
| --- | --- | --- |
| `0x0` | 8 bytes | `"OOT3DSST"` |
| `0x8` | u32 | format version: `1` |
| `0xC` | u32 | the frame |
| `0x10` | u64 | FNV-1a 64 of the image as loaded and patched: entry, then each segment's address, size and bytes |

Then records: u32 type, u32 payload size, the payload. The structs are in `runtime/hle/state.h`.

| Type | Name | Payload | Count |
| --- | --- | --- | --- |
| 0 | END | none | last, once |
| 1 | RANGE | `StateRange` (16): address, size, writable, contents | one per range, in the table's order |
| 2 | PAGES | u32 address, then whole pages | runs of pages that are not all zero |
| 3 | MEMORY | `StateMemory` (8): commit total, the linear heap's end | once |
| 4 | OBJECT | `StateObject` (24): kind, refs, a, b, c, a mutex's owner | one per live object, its index is its place |
| 5 | HANDLE | `StateHandle` (12): slot, handle, object | one per open handle |
| 6 | HANDLES | u32: the next handle value | once |
| 7 | SCHED | `StateSched` (64): clock, counters, the pending `timeout` | once |
| 8 | THREAD | `StateThread` (552): the slot's record and its final `GuestCpu` | one per slot in use |
| 9 | GSP | `StateGsp` (12): rights, relay event, shared block | once |
| 10 | APT | `StateApt` (4) | once |
| 11 | GX | `StateGx` (16): the `--gx-hash` fingerprint | once |

A load reads and checks everything before it touches guest memory: the magic, the version, the
image's hash, every record's type and size, the file's end, every index and kind, that every
range of the new process is in the state, and that every object's reference count is what the
records give it. Every stored address is checked against what the code that stored it could
have stored: a thread's pc after an svc in the image's code (and its svc site before it), its sp
below writable stored memory, its thread-local block its slot's, its entry and stack top as
CreateThread checks them; a memory block's size and mapping inside the shared-block area and
equal to a stored range; the linear heap's end a page boundary of the linear heap above every
stored linear range; every range the new process lacks inside the heap, the linear heap or a
mapped block; a session only of a service a save can hold; GSP's shared block read-write (the HLE
writes it with no mprotect of its own, as it writes the thread-local area, which every process
has and the state must store identically). Any mismatch is named
(`tests/guest/state_hostile.sh` has one hostile state per field).

## What is stored, and what is not

Stored: every range of the range table with its writability, the bytes of every writable range
and of the configuration and shared pages (read-only to the game, written by the HLE), zero pages
left out; the commit total; the linear heap's end; every live kernel object (`handles.cpp` keeps
them on one list), pointers as indices; the handle table and its counter; each thread's record
and `GuestCpu`; the clock and the scheduler's counters; GSP's rights, relay event and shared block
(GX completions are never pending at a pair: `gsp_vblank` queues them first); APT's lock; the GX fingerprint.

Not stored: `.text`, `.rodata`, the stub area (the new process makes them again; the hash says
they are the same), host pointers, host stacks, descriptors, VRAM and HID's block (round 183).
A load keeps the mapping and protection of a range the new process already has and replaces its
bytes; a range it lacks (heap, linear heap, a mapped block) is mapped anew over the reservation.

## The refusal rule

A save is refused by name, at that frame, while anything the state does not hold is in use:

- a module the table in `state.cpp` marks "not yet": gsp's VRAM after a RequestDMA, APT beyond
  its lock, hid:USER, dsp::DSP, fs:USER, y2r:u once opened (srv: remembers which), `--capture`,
  `--boundary`, `--measure`, `--record-input`, and the seccomp net once it has answered a call;
- a thread in a continuation the state cannot express, or the main thread gone;
- an object with a reference nobody declared (`a <kind> object has <n> references, <m>
  accounted for`): handles, a running thread's own, each wait's and arbiter wait's, and those a
  module declares (GSP's event and block, APT's lock) are counted;
- an object of another kind with a host pointer; a failed write.

A refusal never ends the run and never leaves a directory. The real program is refused today
(VRAM, APT, HID, DSP, FS are all in use by frame 300); round 183 stores the services.

## Checking on the RG DS

The host runs under qemu-user, which refuses the seccomp filter; on the RG DS the net is on.
With the guest from `tools/build-guest.sh` and the programs from `tests/guest/build.sh`, in a
directory under `/data/local/tmp/oot3ds/` (adb as in `AGENTS.md` §1):

```
for p in t_state_kinds t_state_memory; do
  ./guest $p.elf --gx-hash 1 >$p.full 2>&1; echo "$p $?"                              # 0
  for k in 1 2 3 4 5; do
    rm -rf $p.$k; ./guest $p.elf --gx-hash 1 --state-save-at $k $p.$k >$p.$k.save 2>&1
    ./guest $p.elf --gx-hash 1 --state-load $p.$k >$p.$k.load 2>&1; echo "$p $k $?"   # 0
  done
done
```

Then on the host, per program and k, the comparison of `tests/guest/state.sh`: the lines of
`.full` after `guest: enter` must equal the lines of `.k.save` after `guest: enter` up to
`guest: STATE saved`, followed by the lines of `.k.load` after `guest: STATE loaded`.
