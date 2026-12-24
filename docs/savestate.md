# Savestates — format version 4, the guest's part and the renderer's

The guest process
writes its state at a frame boundary into a directory, and a new process starts from it. The
code is `runtime/hle/state.cpp` (format, module table, save, load), `state_memory.cpp` (which
memory is stored, how a load maps it), the scheduler's part in `threads.cpp` and
`guest_resume` in `runtime/guest/entry.s`. The renderer's part (D43) is
`renderer.bin`, written by whoever renders (the app, `pica-live`, `pica-replay digest`): see "The
renderer's part" and "Over the boundary" below.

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
  state's save files there and refuses one that already holds any - the host's load (D43).
  `--state-saves live` (the app's load on the device, D43) leaves `--save-dir` as it is instead:
  the player's save files are not emptied, overwritten or joined by the state's copy (only a
  missing `savedata/` directory is made); every save file the state has open is reopened there by
  name. Before restoring memory, the new guest checks every open file, including write handles.
  It refuses a missing or non-regular file or one shorter than its copy in the state. The copy
  gives the extent that was accessible when saved, even between SetSize and the next write.
  Larger files keep their extra bytes. Reopening never creates a file and checks the size again
  on the descriptor. This uses the existing savedata directory in both formats 3 and 4.
  `--state-saves copy` is the default. `--record-input` is refused with `--state-load` (a
  recording replays from the start); a save while it records goes on recording. A state that does not fit ends the process
  with `guest: FAIL state-load: <reason>` (exit 2) before any guest instruction runs.
- Both go with `--capture` and `--boundary` ("Frame records" below): a loaded run's
  recording and its frames published to the app start at the state's frame. With `--boundary` a
  save asks the app for the renderer's part before it puts `<dir>` in place, and the app may ask
  for a save or a load at any VBlank pair ("Over the boundary").
- `--state-part-fd <n>` (only with `--boundary`): an inherited descriptor of shared memory into which
  the app copies the renderer's part. With it the app's saves are written behind the game ("Behind
  the game"). Without it, and for `--state-save-at`, the game stands until the files are on the disk.

## The save point

One place: `idle_vblank` in `threads.cpp`, for a VBlank pair, right after `++g_frames` and
`capture_frame`, before the frame's input (`hid_input_frame`). No thread holds the guest lock
then. Every thread is parked in WaitSynchronizationN, ArbitrateAddress, SleepThread with time
left or a poll yield (`StateThread`'s last u32 before the `GuestCpu`, `polling`, is 1;
0 in older files), or was just woken by the pair with its results already written into its
`GuestCpu`; a thread that never ran or was preempted is ready, and a ready thread always gets the
lock before the clock moves, so neither occurs (both are refused by name if they ever do).
The rest of `idle_vblank` is `idle_vblank_rest(pair, timeout)`, and `hand_over`'s loop is
`hand_over_rest()`: a load enters both, so the loaded run takes frame `<n>`'s input itself
(with `--gx-hash`, frame `<n>`'s fingerprint line comes from the loaded run).

## Files in `<dir>`

The directory is written as `<dir>.tmp` and put in place by one `rename` (an old `<dir>` is
swapped with `renameat2(RENAME_EXCHANGE)` and then removed), so a kill during a save leaves the
old state or none, never a partial one. Every file and both directories are synced before the
rename and the parent directory after it. Only then is the old state removed (before 2026-12-19 it
went before the parent's sync): a power loss finds one of the two states whole.

`savedata/`: a copy of `<save-dir>/savedata/` at the save (the game's save files, D11), when
the game had opened its archive. Each file is written through; the directory and `<dir>` are
synced before the rename, the parent directory after it.

`renderer.bin` (a save with `--boundary` only): the renderer's part, written by the app into
`<dir>.tmp` before the rename ("The renderer's part").

`picture.ppm` (a save from the in-game menu only): the top screen as the menu found it, for the
menu to show (`app/jni/state_picture.h`). It is made by the app and written after `renderer.bin`.
A load does not read it, and a state without it is whole.

`meta.txt`, for people: `format`, `frame`, `ticks`, `image-fnv1a64`, `writable-bytes`,
`stored-bytes`, one per line. A load does not read it.

`guest.bin`, after the model of the capture file (`docs/pica-capture.md`); every number
little-endian:

| Offset | Type | Value |
| --- | --- | --- |
| `0x0` | 8 bytes | `"OOT3DSST"` |
| `0x8` | u32 | format version: `4` (`1`: without the services; `2`: without frame records and the net's sites, both refused by name; `3`: HID's record without the gyroscope's fields, 88 bytes, still loaded, as the gyroscope enabled (the game enables it at init) with no ring entry written and nothing carried) |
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
| 12 | HID | `StateHid` (136): block, five events, pad, circle pad, last entry, update counters, accelerometer, the script's cursors and its FNV-1a 64, the gyroscope's flag, ring entries written, the frame's turn and the carry in degrees (double) | once |
| 13 | HIDANCHOR | u32: the frame an `--input-script` anchor was seen at (0: not yet) | one per anchor |
| 14 | DSP | `StateDsp` (64): component and memory flags, pipe and semaphore events, the pipe's tail, the pipe/sleep/reply flags, master and aux volumes | once |
| 15 | DSPINPUT | `StateDspInput` (304): one input's configuration, its queue and playing buffer, position, decoder and filter histories | 24, in order |
| 16 | FS | `StateFs` (136): the 16 archive handles, the next one | once |
| 17 | FSFILE | `StateFsFile` (264): an open save file's session (object index) and name | one per open save file |
| 18 | Y2R | `StateY2r` (4): the driver's flag | once |
| 19 | CAPTURE | `StateCapture` (8): the frame being recorded, the shadow's size (whole pages) | once while `--capture` or `--boundary` was on, else none |
| 20 | SHADOW | u32 address, then whole pages: the capture's shadow where it differs from the heap | runs of such pages, only with CAPTURE |
| 21 | NET | `StateNet` (260): the number of sites the seccomp net reported, the sites | once |
| 22 | Y2RCONV | `StateY2rConv` (104): y2r:u's transfer-end flag and event (an object index or none), then the conversion's settings (`StateY2rSettings`: input and output format, rotation, block alignment, line width, lines, standard coefficient, alpha, then the Y, U, V and output transfers as address, size, unit, gap; 0xFFFFFFFF where no command has set it) | once; optional in older states (then: no event, flag off, nothing set) |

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
save file's name: a load reopens it in its own `--save-dir`) and y2r:u (with its transfer-end
event); the save files; the GX
fingerprint; with `--capture` or `--boundary` the frame being recorded and the capture's shadow
(CAPTURE, SHADOW); the sites the seccomp net reported (NET).

Not stored: `.text`, `.rodata`, the stub area (the new process makes them again; the hash says
they are the same), host pointers, host stacks, descriptors (a save file is reopened by name, the
RomFS is the load's `--romfs`), the input script itself (the load's own, checked by hash), the
DSP's last mixed frame and a playing buffer's host address (found again at the next sample),
`--audio-out`'s file (a loaded run writes its own from the load on), the recording's files, the
boundary's mapping and the write tracking (below).
A load keeps the mapping and protection of a range the new process already has and replaces its
bytes; a range it lacks (heap, linear heap, a mapped block, DSP memory) is mapped anew over the
reservation.

## The refusal rule

A save is refused by name, at that frame, while anything the state does not hold is in use:

- a module the table in `state.cpp` marks "not yet": `--measure` (wall-clock windows), and a
  thread inside a call the seccomp net answers (its FPSCR and d0-d15 are in its signal frame,
  not in its `GuestCpu`; `runtime/guest/trap.cpp` counts the threads inside);
- `--capture` or `--boundary` with records already in the frame being built (never at a pair:
  `capture_frame` has just begun it);
- with `--boundary`, the app not writing the renderer's part (`the app did not write the
  renderer's part (renderer.bin)`);
- a file in `<save-dir>/savedata/` that OpenFile could not have made (another name, not a
  regular file);
- a thread in a continuation the state cannot express, or the main thread gone;
- an object with a reference nobody declared (`a <kind> object has <n> references, <m>
  accounted for`): handles, a running thread's own, each wait's and arbiter wait's, and those a
  module declares (GSP's, APT's, HID's and the DSP's events and blocks) are counted;
- an object of another kind with a host pointer (an fs file's name excepted: FSFILE); a failed
  write.

A refusal never ends the run and never leaves a directory.

## Frame records (`--capture`, `--boundary`)

What a frame record holds of the frames before it is the linear heap's delta: before each GX
command the recorder writes the bytes that differ from its shadow, the heap as a replay has it
(`docs/pica-capture.md`, A111). From equal shadows equal compares write equal records, so the
state stores the shadow (SHADOW: only its pages that differ from the heap, a page that is not
guest memory never being compared again) and the frame being recorded (CAPTURE). A loaded run
starts its write tracking with every page dirty: a compare of a page equal to the shadow writes
nothing, so its records from frame N on are those of the run that was never stopped, byte for
byte (`tools/state-same.sh <route> N M capture` compares them). Its recording starts at frame N
(`docs/pica-capture.md`), and the boundary's first frame is N (`first_frame`). A state saved
without frame records is refused by a load with `--capture` or `--boundary` (no CAPTURE
record); a load without them ignores CAPTURE and SHADOW.

## The renderer's part (D43)

The next frame's picture depends on what the renderer holds from the frames before: the PICA's
register file and shader memory (the game writes registers only when they change), VRAM and the
linear heap as the replay has them (with what it rendered: colour buffers written back, transfer
outputs), and which framebuffers the screens show. The guest cannot rebuild these (it does not
parse the command lists), so the design with the least state is: the guest's part stays as it
is plus the shadow, and the renderer stores its own (`replay.h` `session_save`,
`session_open_state`). Its GL objects are not stored: before writing, everything GL holds of
memory is written back (`Targets::finish`), and a loaded session binds its buffers from memory.
A save is refused by name while GL holds what memory does not (a buffer drawn into since the
last FRAMEBUFFER_FLUSH, a colour buffer whose alpha was left unknown, `pipeline.h`); at 1x the
round trip is exact (the pictures of the checks below are equal); with native resolution
(`targets::native_screens`) a buffer loaded from memory is the 1x one scaled up, until the game
draws it again.

`renderer.bin`, every number little-endian: `"OOT3DSRN"`, u32 version `1`, u32 the frame the
session takes next (the state's), then records u32 type, u32 payload size, the payload: 1 GPU
(`pica::Gpu`'s bytes as this build lays them out, `pica.h` `save_state`, once), 2 SCREENS (u32
loaded, address, for top and bottom, once), 3 VRAM and 4 LINEAR (u32 offset, then whole pages
that are not all zero), 0 END. A load checks every record and refuses a GPU record of another
size, one with a stop or a partial word count no list leaves, a screen or a page outside its
memory, bytes after END. `pica-replay digest <capture-dir> --save <frame> <file>` writes it from
a recording, `--load <file>` replays a recording made after a load from it.

### Vulkan panels on the RG DS Plus

The Plus Vulkan player reads version 1 and writes renderer version 2. The
guest format is unchanged. GLES refuses version 2 at the version check.
The current Vulkan passes clear depth on entry. Only the direct colour
attachments persist between records. Changing the load operations or
allowing a depth read across records would require another format review.

Version 2 adds one record of type 5 after SCREENS and before END. All
metadata fields are little-endian u32. The three counts give upper slots,
lower slots and outstanding VRAM ranges. Slots follow in allocation order,
upper first. Each holds a guest framebuffer address, a crop flag and the
full RGBA8 image in attachment order (480×800 upper, 480×640 lower).
This includes buffers FBINFO can select later. Each range holds a colour
base, width, unknown-alpha flag, first byte, exclusive end, screen and
slot plus one. Zero in the last field preserves the recycled-image STOP.
Ranges are sorted and disjoint. The selected addresses must exist.

Saving waits for the last submission, then reads each image through its
GLES import. A live load request reads the entire file without submitting
GPU work. After acceptance the player keeps the Vulkan device and compiled
pipelines, clears the previous guest's resource bindings and uploads the
images one at a time through the initial-screen staging buffer. It binds
guest addresses to the new session's memory. The shader cache is optional.

## Over the boundary (`runtime/shared/boundary.h`, "Savestates", in the layout since version 8)

- A save with `--boundary` (`--state-save-at` or the app's request) asks the app for the
  renderer's part: the guest writes its files into `<dir>.tmp`, names its absolute path in
  `renderer_ask`, and waits; the app has finished every frame before the state's (the guest
  published the last of them just before and publishes nothing until the answer), writes
  `<dir>.tmp/renderer.bin` and answers; then the guest puts `<dir>` in place.
- The app's request: `app_state` (save or load) with its directory, taken at the guest's next
  VBlank pair, answered in `guest_state` and by a STATE line: `guest: STATE saved ...` or
  `refused ...`; for a load `guest: STATE load of <dir> at frame <n>: the app starts the guest
  from it` and `guest: END the app asked for a load of <dir> after <n> frames` (exit 7), or
  `guest: STATE load refused at frame <n>: <dir>: <why>` if either part fails validation.
  Before exit 7 the guest runs the load parser against the mappings at boot, reads the pages
  without installing them and checks the live save files. It sends the saved frame through
  `renderer_ask` with kind `kStateLoad`. The app parses the slot's `renderer.bin`, reading memory
  records through a fixed buffer. It answers `kRendererChecked` only if the file is valid and its
  frame matches. A refusal leaves the current session running and logs the reason.
  The guest cannot replace its threads in place, so
  the app starts a new guest with `--state-load <dir>`, a new boundary file whose `first_frame`
  is the state's, and its session from `renderer.bin`. `pica-live --request <k> save|load
  <dir>` does all of this on the host, `--state <dir>` starts from a state.
- The guest takes a request at its next pair, which is up to the ring's three frames ahead of
  what the app shows: the state holds the frame its STATE line names.
- The app's load gives the new guest its own `--save-dir` with `--state-saves live` (above).

## Behind the game (2026-12-19)

A state is 43 to 55 MB. The SD card of the RG DS Plus takes about 9 to 13 MB/s, so a save that waits
for its syncs holds the game for 4.3 to 6.4 s there, against 0.36 to 0.42 s with the copies
(`docs/architecture/09-performance.md`, "A savestate on the RG DS Plus"). So with `--state-part-fd` the game stands only while both parts are copied into memory:

1. At the pair the guest asks for the renderer's part with an empty directory in `renderer_path`.
   Meanwhile it copies its own part, `guest.bin` as it goes to the disk and the save files, into
   memory of its own.
2. The app writes the renderer's part into the shared memory: `StatePart` (`boundary.h`: a magic, the
   size of `renderer.bin`, the size of `picture.ppm`), then the two files' bytes. It answers.
3. The guest prints `guest: STATE copied at frame <n> in <ms> ms, written behind the game`, and the
   game goes on.
4. A thread of the guest (nice 10) writes `<dir>.tmp`, with the same files, the same order of syncs
   and the same rename as every save, prints the STATE line and answers `app_state`. A failure is a
   refusal, as at the pair.

- The files are written from the copies and not from the page cache alone: a write to the card waits
  too when the card is busy or memory is short (one of three writes of 55 MB took 3.6 s on the Plus
  while another sync ran, against 0.13 to 0.17 s).
- The thread gives the card 256 KiB at a time (`sync_file_range`) and waits for each. Without that a
  read of the game's files waited up to 2.6 s behind the save. The syncs that make the state durable
  are the `fsync`s after it, as before.
- One save at a time. A request made while the thread writes waits for its end.
- END, ExitProcess, a STOP and the app's stop wait for the thread, so a save that was begun is
  finished. A SIGKILL or a power loss before the rename leaves the older state or none.
- The save still waits at the pair for a commit of the game's own save that is being written
  (`runtime/hle/ipc_fs.cpp`): the state holds those files as committed.
- The memory is given back when the files are written: about 55 MB for the time of the save.

## In the app (`app/jni/app.cpp`, `app/jni/chord.h`)

- **Keys** (the stick clicks of the RG DS and the RG DDS): L3+R3 saves the current moment into
  `<files>/states/quick`; SELECT+L3+R3 (SELECT held first) loads it. A chord fires once, at the
  press that completes it; a held chord does not repeat. SELECT is kept from the game while a
  load's chord holds it. L3 alone (the mark) and R3 alone (the counter) act at their release.
- **Lines**: logcat (tag `OOT3D`) `state: saved: <dir> at frame <n>`, `state: save refused:
  <why>`, `state: load refused: <why>` (the guest's own STATE line, or the renderer's reason) and
  `state: loading <dir>: ...`; the same text shows for 3 s over the lower panel. A refusal never
  ends the run.
- **Save**: the app asks the guest (`app_state`); both copy their parts and the game goes on while the
  guest writes them ("Behind the game"). The panel says `Saving: <name>` after the copy and
  `Saved` only when the state is on the disk. One more save or load can wait
  (`Saving <name> first.`). The menu and stick clicks share this place. Further requests get a
  busy message. At the game's end the app logs the cancellation of the waiting request and waits
  up to 30 s for an open save.
  The owner's play is recorded (`--record-input`) and can be saved; `--ei profile` runs
  (`--measure`) cannot.
- **Load**: after the checks above the guest ends (exit 7, its END line `ended: the player loaded the state quick`);
  the app starts a new guest with `--state-load <dir> --state-saves live` and the same `--es save`
  directory, a new boundary file from the state's frame and its session from `renderer.bin`.
  A run from a state is not recorded.
- **`--es state <name>`** starts the run from `<files>/states/<name>`; `--es image`, `--es romfs`,
  `--es save` and `--ei frames` (an absolute frame number, counted from the boot) are still
  given. A state that is missing or not of this build ends the start by name.
- **A chosen room**: `tools/room-state.py make` turns a scene sweep base (e.g. the owner's
  100 % save) into a state that changes to an entrance on its first frame, with Link's age, the
  room's save record reset (a beaten boss fights again) and the HID record of a run without
  `--input-script` (the app has none); `push` puts it into `files/states/<name>` for `--es state`.
- **On the RG DS Plus**: `okarina-linux --state <name>` starts from `<files>/states/<name>` (not with
  `--input`). `tools/linux/play.sh state <state> <save> <name>` copies a state and a save into
  `/data/okarina/replay/boss` and starts the game there, as slot 1 of the in-game menu.
- **A boss again**: `python3 tools/boss.py` is a window with the eight dungeon bosses; a click makes
  the state from the 100 % save with the two tools above and starts it on the Plus, with Link's
  right age and that age's equipment. Only the room's record is reset, not the story's flags, so
  an introduction the save has seen can be shorter. On 2026-12-15 all eight ran on the Plus to
  their `--frames` (3200, Gohma 3500) with `END ok`, and a load of slot 1 started the fight again.
- A state survives the app's end: it is a directory of files in the app's private storage. A
  packaged game (the builder's APK) keeps its states in shared storage instead,
  `Okarina-RGDS/states/` beside `Okarina-RGDS/saves/`, so they also survive an uninstall; states in
  `files/states` are moved over once (`docs/builder.md`, "Saves").
- **Without RENAME_EXCHANGE** (item 140): Android's shared storage (FUSE) answers `renameat2`'s
  exchange with EINVAL (RG DS, 2026-12-05). The guest then renames the old `<dir>` to `<dir>.old`,
  the new `<dir>.tmp` to `<dir>`, and removes `<dir>.old`; a kill between the two renames leaves
  `<dir>.old` alone, which the next save or load puts back (`guest: STATE <dir> put back from
  ...`). A `<dir>.old` without the marker is never removed: the save is refused by name.
  `OOT3D_STATE_NO_EXCHANGE=1` forces this way on the host (`tests/guest/state_fuse.sh`). A
  quicksave there held the game 1.78-1.88 s on the RG DS, against 1.09 s in private storage. Both
  were measured before the save went behind the game: in private storage the RG DS now stands for
  0.29 to 0.38 s and the RG DDS for 0.09 to 0.13 s (2026-12-20, three saves each on the title
  screen).

Commands (set `ANDROID_SERIAL` to the target device; `$APP` = `dev.okarina.app`):

```
# play from the owner's save; L3+R3 in the village saves states/quick
adb shell am start -n $APP/.Main --es image code.elf --es romfs oot3d.cci:0x2fd800:0x1c00c3f0 \
  --es save owner --ei frames 2000000
adb logcat -s OOT3D | grep 'state: '
# end the app, then start it from the state
adb shell am force-stop $APP
adb shell am start -n $APP/.Main --es image code.elf --es romfs oot3d.cci:0x2fd800:0x1c00c3f0 \
  --es save owner --ei frames 2000000 --es state quick
# pull the state to the host
mkdir -p build/states && adb exec-out run-as $APP tar -cf - -C files/states quick | tar -xf - -C build/states
```

On the host, the pulled state loads with a fresh `--save-dir` (the state brings its save files):

```
sh tools/run-guest.sh build/import/code.elf 600 build/guest/guest --romfs "<rom.cci>:0x2fd800:0x1c00c3f0" \
  --save-dir "$(mktemp -d)" --state-load build/states/quick --frames <state's frame + 600>
```

The range `0x2fd800:0x1c00c3f0` is the USA dump's; another region's `.3ds` has its own (EUR
`0x2fd800:0x1c57afc0`, JPN `0x2fe000:0x1bb4a370` in the owner's dumps): `sh tools/rom-range.sh
"<rom>"` prints `<rom>:<offset>:<size>` from `romtool romfs-range`, and the host tools
(`state-same.sh`, `route-compare.sh`, `recording.sh`, `golden-check.sh`, `scene-sweep.py`,
`material-sweep.py`, `tests/rom/run.sh`) take a plain `ROM=<file>` and derive it; `IMAGE=<code.elf>`
names that region's image where the default is `build/import/code.elf`. The input scripts of
`docs/input/` are frame-timed recordings of the USA title: a state made with one of them is
the USA title's.

(`meta.txt`'s `frame` is the state's frame; expected: `guest: STATE loaded ...` and `guest: END
after <frames> frames`, exit 4). With the pictures: `build/pica-live <file> <out> 5000 --digest
--state build/states/quick -- sh tools/run-guest.sh ... --boundary <file> --state-load
build/states/quick`. `renderer.bin` holds the processor's bytes as the APK's build lays them out
(`pica.h` `save_state`): the host build reads it only when its layout is the same (it refuses
another size by name); the guest's part does not depend on it.

## Replaying recorded input from a savestate on the Plus

Use this for [short performance comparisons](architecture/09-performance.md#short-replays-from-a-savestate).
`play.sh replay` supplies `--input` from boot. `play.sh state` starts a session for
someone to play. The Linux app rejects `--input` together with `--state`. For an automated
continuation, give the app `--state` and pass the original `--input-script` to the guest
through a private executable named `libguest.so` in the app's `--libs` directory. The
state stores the input position and anchors. Keep the entire script unchanged.

The following is the device-side part of a test session started through BananaOS.
Leave the menu running. Use a fresh `R=/data/okarina/replay/<tag>` and keep the player's
files and installed binaries untouched. Prepare these inputs before running the example.

- In `$R`, put the matching `code.elf`, the recording's `play.input` and a copy of
  `recording/save/` named `seed/`, including `seed/savedata/`. Use the same warmed
  shader caches for both builds.
- Set `APP` and `GUEST` to the absolute paths of the test player and real guest.
  Set `ROMFS` to the matching absolute `file:offset:size` from the app's
  `guest started:` line. The paths in this example are on the Plus.
- The frame numbers below belong to `20261221-024458` in 60 Hz mode (`--lever 1080`).
  For another recording choose a save point and take the absolute end frame from
  `# end at frame N` in its input. `--warmup` and `--measure` are seconds.

Run the approach once. Play continues briefly after the save request.
The app's `--profile-off 5` leaves out GPU timers and guest stage timing.
The guest's own `--measure` would prevent saving.

```sh
set -eu
cd "$R"
export R GUEST MESA_SHADER_CACHE_DIR="$R/mesa-cache"
# Skip the rest of this block when reusing an existing state.
mkdir -p states
mkdir approach
test ! -e states/boss
test ! -e approach-save
cp -R seed approach-save
printf '%s\n' '#!/bin/sh' 'exec "$GUEST" "$@" --state-save-at 9000 "$R/states/boss"' >approach/libguest.so
chmod +x approach/libguest.so
"$APP" --files "$R" --libs "$R/approach" --image code.elf --romfs "$ROMFS" \
  --save approach-save --input play.input --frames 9350 --lever 1080 \
  --profile 1 --profile-off 5 --warmup 1 --measure 0 >approach/app.log 2>&1
cp guest.log approach/guest.log
grep '^END ok:' approach/app.log
grep '^guest: STATE saved at frame ' approach/guest.log
test -s states/boss/guest.bin
test -s states/boss/renderer.bin
```

Check the frame in the log. The request at 9000 saved frame 9001. A refusal can
leave the game running. On 2026-12-21 the synchronous write exceeded the Plus player's
5 s quiet timeout. Only the player that made the state used a test build with
`a.quiet_ms = 30000` in `app/linux/cli.cpp`. Use the normal timeout for timing runs.

For each trial set `APP` and `GUEST` to the build under test. Run the following in the
same shell, using a fresh label each time. The app loads with `--state-saves live`, so
each trial needs its own copy of the save files **as they were at the save point**.

```sh
measure_section() (
  label=$1
  seconds=$2
  mkdir "$label" "save-$label"
  cp -R states/boss/savedata "save-$label/"
  printf '%s\n' '#!/bin/sh' 'exec "$GUEST" "$@" --input-script "$R/play.input"' >"$label/libguest.so"
  chmod +x "$label/libguest.so"
  "$APP" --files "$R" --libs "$R/$label" --image code.elf --romfs "$ROMFS" \
    --save "save-$label" --state boss --frames 16936 --lever 1080 \
    --profile 1 --profile-off 5 --warmup 4 --measure "$seconds" >"$label/app.log" 2>&1
  cp guest.log "$label/guest.log"
  grep '^guest: STATE loaded from .*: frame 9001,' "$label/guest.log"
  grep '^MEASURE audio' "$label/app.log"
  grep '^END ok:' "$label/app.log"
)
measure_section first-A 16
measure_section all-A 126
```

Use the first call for quick trials and the second for all four attacks. Collect
the app and guest logs and the device samples before releasing the test directory.
Keep the state with its recording under `build/plus-runs/` for reuse across sessions.
If the guest refuses the script or either part of the state, resolve the mismatch
or make a new state from the original recording.

## Checking it

`tests/guest/state.sh` (the kernel's side), `tests/guest/state_services.sh` (programs using every
service, split at their frames, with the save directory and a mixer's sound compared) and
`tests/guest/state_hostile.sh` (one hostile state per field) and `tests/guest/state_frames.sh`
(a drawing program split with `--capture` and with `--boundary` under `pica-live`, the
app's save and load requests, a damaged `renderer.bin`) and `tests/guest/state_live.sh` (live loads preserve
unrelated bytes, resume writes and refuse missing, short or non-regular files before loading) and
`tests/guest/state_behind.sh` (a save written behind the game: the pictures after its load, the run's
end, the order of the syncs from strace's trace, a SIGKILL at every call that changes the directory)
run in `tests/guest/run.sh`; `tests/pica/t_state` checks the processor's part; the app's half is
`tests/app/t_app`'s `state-*` cases and `t_chord` (`tests/app/run.sh`). The
real program: `sh tools/state-same.sh <route> <N> <M>` saves a run at frame N, loads it and runs
on to M, and compares the GX fingerprints and the filtered log with the uninterrupted run's
(`STATE: SAME`); with `capture` or `boundary` as a fourth argument also the pictures from frame
N on (above). The ROM stage runs it on the title, sword and menu routes, and in both modes on the
title and sword routes (`tests/rom/checks/state-same*.sh`).

## Checking on the RG DS

The host runs under qemu-user, which refuses the seccomp filter; on the RG DS the net is on.
The net's part of a state (NET, and the refusal while a thread is inside a call it answers) is
exercised only there.
With the guest from `tools/build-guest.sh` and the programs from `tests/guest/build.sh`, in a
directory under `/data/local/tmp/oot3ds/`:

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

## Checked on the RG DDS

On 2026-12-19, Android 16 with SELinux enforcing, the 64-bit guest, 60 pictures a second on, the
100 % save (USA Rev 1), keys sent over adb, before the save went behind the game. No save or load
was refused, and no run ended with a STOP or FAIL line.

| What | Developer app, private storage | Built game, shared storage |
| --- | --- | --- |
| L3+R3 saves, SELECT+L3+R3 loads | 13 rounds, 12 of them right after a press of B (the sword); logcat kept 9 of them | 8 rounds: 6 on the title screen, 1 in the file select, 1 in play |
| Press to saved | 0.23-0.38 s | 0.38-0.56 s |
| Press to the first picture of a load | 0.41-0.47 s | 0.33-0.57 s |
| Slots of the in-game menu | slot 1 saved and loaded | slot 1 saved; slot 2 saved, the app ended, slot 2 loaded after a new start |
| Start with `--es state quick` | yes | - |
| A save after standby and wake | - | yes |

In the developer app Link stood with the sword sheathed at the save, drew it, and had it sheathed
again after the load. The shared folder held no `.tmp` and no `.old` afterwards. A state is 43 to
53 MB there.

Not checked on the device: a state carried over from an RG DS. `tests/guest64` checks on the host
that the 64-bit guest refuses one by name.

## Load refusals on the RG DS Plus

On 2026-12-20 the first 1700 frames of the kokiri recording ran in a disposable replay
directory. On 43c23b4, cutting the saved renderer file to 32 bytes ended the guest at
frame 804 with exit 7 and the next session failed to start. With the checks for issue #5,
a state saved at frame 355 was tried four times in the same run. Each fault was undone
before trying the next one.

| State | Result |
| --- | --- |
| First 32 bytes of renderer.bin | Refused at frame 711, GPU record |
| First 32 bytes of guest.bin | Refused at frame 844, record at byte 24 |
| Renderer frame set to 1 | Refused at frame 978, guest frame 355 |
| Original pair | Exit 7 at frame 1115, resumed at 355 and finished frame 1700 |

Both live save files had the same SHA-256 before and after the refusals. Neither log
showed a guest or PICA STOP. After the refusals the kernel reported a peak resident
size (VmHWM) of 101892 KiB for the app and 102492 KiB for the original guest, including
the save. After the restart the app's peak was 102848 KiB. These are process peaks,
which include shared pages. The slowdown after a successful load also occurred on
43c23b4 ([display clock after loading](open-points-history.md#24-display-clock-after-loading)).
