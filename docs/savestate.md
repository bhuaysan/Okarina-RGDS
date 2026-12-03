# Savestates — the guest's half, format version 2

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
  `--input-script`, `--romfs`, ...): they are not in the state (a different input script is
  refused by name). Give an empty `--save-dir` (or one without `savedata/`): the load copies the
  state's save files there and refuses one that already holds any. A state that does not fit ends the process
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

`savedata/`: a copy of `<save-dir>/savedata/` at the save (the game's save files, D11), when
the game had opened its archive. Each file is written through; the directory and `<dir>` are
synced before the rename, the parent directory after it.

`meta.txt`, for people: `format`, `frame`, `ticks`, `image-fnv1a64`, `writable-bytes`,
`stored-bytes`, one per line. A load does not read it.

`guest.bin`, after the model of the capture file (`docs/pica-capture.md`); every number
little-endian:

| Offset | Type | Value |
| --- | --- | --- |
| `0x0` | 8 bytes | `"OOT3DSST"` |
| `0x8` | u32 | format version: `2` (`1`: round 182, without the services; refused by name) |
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
| 10 | APT | `StateApt` (44): lock, Initialize's two events, Enable, the parameter and its command, the notification, the sleep and HOME flags | once |
| 11 | GX | `StateGx` (16): the `--gx-hash` fingerprint | once |
| 12 | HID | `StateHid` (88): block, five events, pad, circle pad, last entry, update counters, accelerometer, the script's cursors and its FNV-1a 64 | once |
| 13 | HIDANCHOR | u32: the frame an `--input-script` anchor was seen at (0: not yet) | one per anchor |
| 14 | DSP | `StateDsp` (64): component and memory flags, pipe and semaphore events, the pipe's tail, the pipe/sleep/reply flags, master and aux volumes | once |
| 15 | DSPINPUT | `StateDspInput` (304): one input's configuration, its queue and playing buffer, position, decoder and filter histories | 24, in order |
| 16 | FS | `StateFs` (136): the 16 archive handles, the next one | once |
| 17 | FSFILE | `StateFsFile` (264): an open save file's session (object index) and name | one per open save file |
| 18 | Y2R | `StateY2r` (4): the driver's flag | once |

A load reads and checks everything before it touches guest memory: the magic, the version, the
image's hash, every record's type and size, the file's end, every index and kind, that every
range of the new process is in the state, and that every object's reference count is what the
records give it (the services' own references included). Every stored address is checked against what the code that stored it could
have stored: a thread's pc after an svc in the image's code (and its svc site before it), its sp
below writable stored memory, its thread-local block its slot's, its entry and stack top as
CreateThread checks them; a memory block's size and mapping inside the shared-block area and
equal to a stored range; the linear heap's end a page boundary of the linear heap above every
stored linear range; every range the new process lacks inside the heap, the linear heap or a
mapped block or DSP memory (only when the DSP record says it was mapped, and then it must be
there); a session only of a service srv: hands out, or an fs file as OpenFile or
OpenFileDirectly leave one; GSP's shared block read-write (the HLE writes it with no mprotect of
its own, as it writes the thread-local area, which every process has and the state must store
identically); every handle below the next handle value. Each service checks its record against
what its own code could have written: object kinds and reset types, flags 0 or 1, values the
code sets (APT's commands and notifications, HID's twelve buttons, circle pad range and touch on
the screen, DSP volumes 0-64 and the pipe's length, a playing buffer with its decoder inside
it, archive handles below the next, save file names OpenFile admits). The save files are
checked (only files OpenFile could have made, every open one among them) and the target
`savedata/` must be empty before anything is copied. Any mismatch is named
(`tests/guest/state_hostile.sh` has one hostile state per field).

## What is stored, and what is not

Stored: every range of the range table with its writability, the bytes of every writable range
and of the ranges read-only to the game that the HLE writes (the configuration and shared pages,
VRAM, HID's block: any read-only block of the shared-block area), zero pages left out; the
commit total; the linear heap's end; every live kernel object (`handles.cpp` keeps them on one
list), pointers as indices; the handle table and its counter; each thread's record and
`GuestCpu`; the clock and the scheduler's counters; GSP's rights, relay event and shared block
(GX completions are never pending at a pair: `gsp_vblank` queues them first); every global of
APT, HID (with the input script's cursors), the DSP (with its 24 inputs), fs:USER (with each open
save file's name: a load reopens it in its own `--save-dir`) and y2r:u; the save files; the GX
fingerprint.

Not stored: `.text`, `.rodata`, the stub area (the new process makes them again; the hash says
they are the same), host pointers, host stacks, descriptors (a save file is reopened by name, the
RomFS is the load's `--romfs`), the input script itself (the load's own, checked by hash), the
DSP's last mixed frame and a playing buffer's host address (found again at the next sample),
`--audio-out`'s file (a loaded run writes its own from the load on).
A load keeps the mapping and protection of a range the new process already has and replaces its
bytes; a range it lacks (heap, linear heap, a mapped block, DSP memory) is mapped anew over the
reservation.

## The refusal rule

A save is refused by name, at that frame, while anything the state does not hold is in use:

- a module the table in `state.cpp` marks "not yet": the `--record-input` recorder (it records
  the app's samples, which come through `--boundary`), `--capture`, `--boundary`, `--measure`,
  and the seccomp net once it has answered a call;
- a file in `<save-dir>/savedata/` that OpenFile could not have made (another name, not a
  regular file);
- a thread in a continuation the state cannot express, or the main thread gone;
- an object with a reference nobody declared (`a <kind> object has <n> references, <m>
  accounted for`): handles, a running thread's own, each wait's and arbiter wait's, and those a
  module declares (GSP's, APT's, HID's and the DSP's events and blocks) are counted;
- an object of another kind with a host pointer (an fs file's name excepted: FSFILE); a failed
  write.

A refusal never ends the run and never leaves a directory.

## Checking it

`tests/guest/state.sh` (the kernel's side), `tests/guest/state_services.sh` (programs using every
service, split at their frames, with the save directory and a mixer's sound compared) and
`tests/guest/state_hostile.sh` (one hostile state per field) run in `tests/guest/run.sh`. The
real program: `sh tools/state-same.sh <route> <N> <M>` saves a run at frame N, loads it and runs
on to M, and compares the GX fingerprints and the filtered log with the uninterrupted run's
(`STATE: SAME`); the ROM stage runs it on the title, sword and menu routes
(`tests/rom/checks/state-same*.sh`).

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
