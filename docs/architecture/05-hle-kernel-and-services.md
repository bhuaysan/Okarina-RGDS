# Kernel and services

The 3DS operating system does not run in the port. Our C++ code in the guest process answers each
kernel call and each service request of the game: this is the HLE. This chapter explains the
rule that decides which handlers exist, the dispatcher and the 23 kernel calls of the game. It
also explains the thread model, the virtual clock and the services. [Native execution](04-native-execution.md)
explains how a kernel call gets from the game code to `svc_dispatch()`.

## The rule: a handler only for a request the game makes

We write a handler only when a log line shows the game asking for it. Any other request stops the
guest process with a STOP line that names the request. A handler never returns a made-up answer.

The reason is the cost of a wrong answer. A guessed result does not fail at the call. The game
stores it, uses it thousands of instructions later and then crashes at a place that has no
connection to the cause. A STOP line names the cause directly, and the same run always stops at
the same line.

The rule also applies inside a handler. An operation, a command or a parameter value that the
handler does not support ends in `hle_stop("…")`, declared in `runtime/hle/svc_handlers.h`. Some
real STOP lines:

```
guest: STOP unimplemented svc 0x21 CreateAddressArbiter at site 0x0041a4a8
guest: STOP service srv: command 0x…
guest: STOP GetServiceHandle '…'
guest: STOP ConnectToPort '…'
guest: STOP no guest thread can run: every one is waiting or has ended
```

This rule gave the order of the work. On 2026-11-25 the guest stopped at the first kernel call,
`CreateAddressArbiter`. Each later step implemented the call that the last STOP line named. The
first eleven calls of the game, in order, were `CreateAddressArbiter`, `GetResourceLimit`,
`GetResourceLimitCurrentValues`, `CloseHandle`, `ControlMemory` twice, `DuplicateHandle`,
`ConnectToPort("srv:")`, two requests to `srv:`, then `CreateThread`. The log was identical on the
host and on the device.

One lesson from that phase: only seeing the next STOP line hid the size of the remaining work. A
throwaway run with guessed answers, on a branch that we never merged, showed the rest of the
phase in advance. We used its list to plan, not its guesses.

## The dispatcher

`svc_dispatch()` in `runtime/hle/svc.cpp` receives every kernel call with the registers of the
calling thread in a `GuestCpu`. It does these steps:

1. It finds the entry for the call number in a table of 0x80 entries.
2. It writes the `svc 0xNN Name r0=… … site=…` log line.
3. If the number has no handler, or is 0x80 or higher, it stops with `unimplemented svc`.
4. It moves the virtual clock by one step (see [The virtual clock](#the-virtual-clock)).
5. It calls the handler, which reads its arguments from `cpu->r[0]`–`cpu->r[4]` and writes its results.
6. It calls `threads_preempt()`: if the call made a higher-priority thread ready, that thread runs first.

Some numbers are outside the 3DS range: `0x100` (`kSvcPollYield`), which only the poll yield stub
of the title patch uses, and `0x101` to `0x107` (`kSvcInterpBegin` on), which only the stubs of the
picture-in-between lever use. No `svc` instruction can carry them.

The table comes from `runtime/hle/svc_list.inc`. It has one line for each 3DS kernel call
number from `0x01` to `0x3D`:

```
SVC(0x01, ControlMemory, svc_control_memory)  // partial: commit and free, heap and linear; other actions stop
SVC_TODO(0x02, QueryMemory)
SVC(0x03, ExitProcess, svc_exit_process)  // done
```

`SVC(number, Name, handler)` means that the handler exists. `SVC_TODO(number, Name)` means that
the name is known and the process stops if the game calls it. The comment at the end of each
`SVC` line is the status of the handler. No other place keeps that status.
`python3 tools/hle-status.py` prints all status lines as one table, and a test checks that every
handler has one.

The status words:

| Status | Meaning |
| --- | --- |
| todo | The game uses the call, and no handler exists. The process stops. |
| stubbed | The handler gives a fixed answer. |
| partial | The handler does the main path. The other cases stop by name. |
| done | The handler does all that the 3DS documentation describes. |

## The kernel calls of the game

The game code contains 23 different kernel call numbers. A scan of the whole code segment on
2026-11-25 found 322 unconditional `svc` sites and 4 conditional ones (three `CloseHandle`, one
`ExitProcess`). A number that is not in the table below does not occur in the game.

`r0` after each call is the result code: 0 is success, and bit 31 set is a failure. The game tests
exactly bit 31 after most calls. The "In" and "Out" registers were read from the game code around
a call site: the game loads these registers before the call and reads these after it.

| Nr | Name | Sites | In | Out | What the port does | Status |
| --- | --- | --- | --- | --- | --- | --- |
| `0x01` | ControlMemory | 1 | `r0` operation, `r1` address, `r2` address 1, `r3` size, `r4` permission | `r1` address | Commits and frees pages of the heap and the linear heap with `mmap(MAP_FIXED)`. Other operations stop. | partial |
| `0x03` | ExitProcess | 2 | none | does not return | Prints `guest: EXIT ExitProcess` and exits with code 0. | done |
| `0x08` | CreateThread | 1 | `r0` priority, `r1` entry, `r2` argument, `r3` stack top, `r4` processor | `r1` thread handle | Starts a Linux thread. Processor −2, 0 and 1, priorities 0x18 to 0x3F, at most 16 threads. A stack top in read-only memory stops. | partial |
| `0x09` | ExitThread | 1 | none | does not return | Ends the thread. A thread that still holds a mutex stops. | partial |
| `0x0A` | SleepThread | 14 | `r0`, `r1` nanoseconds | none | Sleeps on the virtual clock. A time of 0 or less yields. | partial |
| `0x14` | ReleaseMutex | 21 | `r0` mutex | none | Releases one lock of the caller. The last release wakes a waiter. A mutex that the caller does not hold stops. | partial |
| `0x17` | CreateEvent | 1 | `r1` reset type | `r1` event | ONESHOT and STICKY events. PULSE stops; the game never asks for it. | partial |
| `0x18` | SignalEvent | 11 | `r0` event | none | Signals the event and wakes its waiters. | done |
| `0x19` | ClearEvent | 8 | `r0` event | none | Clears the event. | done |
| `0x1F` | MapMemoryBlock | 1 | `r0` block, `r1` address, `r2`, `r3` permissions | none | Maps a block that `gsp::Gpu` or `hid:USER` gave out, once, page-aligned in `0x10000000`–`0x14000000`. | partial |
| `0x20` | UnmapMemoryBlock | 1 | `r0` block, `r1` address | none | No handler. The process stops. | todo |
| `0x21` | CreateAddressArbiter | 1 | none | `r1` arbiter | Makes an arbiter object. | done |
| `0x22` | ArbitrateAddress | 48 | `r0` arbiter, `r1` address, `r2` type, `r3` value, `r4`, `r5` timeout | none | Types 0 (signal), 1 (wait if less than) and 2 (decrement and wait if less than). The timeout types stop. | partial |
| `0x23` | CloseHandle | 64 | `r0` handle | none | Closes the handle. The last handle of a thread that has not ended stops. | partial |
| `0x25` | WaitSynchronizationN | 1 | `r0` timeout low, `r1` handle array, `r2` count, `r3` wait-all, `r4` timeout high | `r1` index | Waits on events, threads, semaphores, mutexes and the current-thread alias. Any-of only. Timeouts on the virtual clock. | partial |
| `0x27` | DuplicateHandle | 1 | `r1` handle | `r1` new handle | Any open handle and the current thread. The current process stops. | partial |
| `0x28` | GetSystemTick | 36 | none | `r0` low, `r1` high | Returns the virtual clock, never the real time. No result code. | done |
| `0x2D` | ConnectToPort | 1 | `r1` port name | `r1` session | Only the ports `srv:` and `err:f`. | partial |
| `0x32` | SendSyncRequest | 104 | `r0` session | reply in the request buffer | Sends the request to the service of the session. | partial |
| `0x35` | GetProcessId | 1 | `r1` process | `r1` process id | The current process only. Only the `err:f` report uses the value. | partial |
| `0x38` | GetResourceLimit | 1 | `r1` process | `r1` resource limit | The current process only. | partial |
| `0x3A` | GetResourceLimitCurrentValues | 1 | `r0` output array, `r1` resource limit, `r2` name array, `r3` count | values in the array | Only name 1, the committed memory. | partial |
| `0x3C` | Break | 1 | `r0` reason | unknown | No handler. The process stops. | todo |

A 24th line, `0x3D OutputDebugString`, is done, but only our test programs use it. The game code
has no `svc 0x3D`. Its text appears in the log as `debug: …`.

`UnmapMemoryBlock` and `Break` stay todo. No run of the game has called them so far. A return
instruction follows the `Break` site, so we do not assume that `Break` never returns.

### Calls the game never makes

- **`CreateMutex` (`0x13`).** The game releases mutexes at 21 sites but never creates one. Its
  mutex handles come from service replies. One is traced: the lock handle in the reply of `APT:U`
  `GetLockHandle`. Do not add `CreateMutex` because it "must be needed".
- **`WaitSynchronization1` (`0x24`).** Every wait of the game goes through `WaitSynchronizationN`,
  which has a single site in a shared wrapper. No word of the game image is an ARM `svc 0x24`, and
  the image has no Thumb code. The 3DS documentation gives no register list for this call, so it
  stays a STOP.

## Handles and kernel objects

The game names kernel objects with 32-bit handles. One table in `runtime/hle/handles.cpp` maps
each handle to a `KObject`.

| Item | Value |
| --- | --- |
| Object kinds | address arbiter, event, mutex, thread, session, memory block, resource limit, semaphore |
| Handle slots | 1024 (`kHandleSlots`) |
| Handle value 0 | never given out |
| Current-thread alias | `0xFFFF8000` |
| Current-process alias | `0xFFFF8001` |
| Result for a handle that is not open or of the wrong kind | `0xD8E007F7` |

The game passes exactly the two aliases: `GetResourceLimit` gets `0xFFFF8001`, and
`DuplicateHandle` gets `0xFFFF8000`.

Each object counts its references: open handles, threads that wait on it, and the thread itself
until it ends. The object is deleted when the count reaches zero. A service keeps its own
reference to the objects it signals later. For example, `gsp::Gpu` keeps the relay event, and
`APT:U` keeps the lock and its two events. So these objects stay alive when the game closes its
handles.

All live objects are on one list, oldest first. A savestate counts every reference against its
holder and refuses to save if a count does not match.

## Guest pointers

Many kernel calls and service requests carry pointers into game memory. A handler never reads or
writes through such a pointer before it checks it.

| Function | Returns true when | Use |
| --- | --- | --- |
| `guest_range_ok(addr, len)` | the whole range lies in one range that the guest process mapped for the game | before any read |
| `guest_range_writable(addr, len)` | the whole range lies in one range that the game may write | before any write, after `guest_range_ok` |
| `guest_range_add(addr, len, writable)` | (registers a range) | each time the HLE maps memory for the game |

On a false result for a read, the handler returns an error result and does not touch the memory.
On a false result for a write, the handler stops by name.

Both checks are necessary because the guest process and the game share one address space. A bad
pointer from the game would crash our own code, and the fault would name our handler, not the
game. The write check is separate because the code, the system pages and VRAM are mapped but
read-only for the game. A write by a handler to such a region kills the guest process.

The `writable` argument of `guest_range_add` is the protection that the game will have, not the
protection during set-up. The loader maps the code read-write for the patcher but registers it as
read-only. The stub area is never registered, so no game pointer into it is accepted. The checks
compare in a way that cannot overflow at the top of the 32-bit range.

## Threads

The thread model is fixed in `runtime/hle/threads.cpp`. Its rules come from the 3DS documentation
of the scheduler of the application core. The scheduler always runs the highest-priority ready
thread and never divides time between threads. It interrupts a thread only when a higher-priority
thread becomes ready. The game code is written against these rules.

| Rule | In the port |
| --- | --- |
| One Linux thread per game thread | Each has its own `g_cpu`, its own thread-local block, its own handler stack and a 64 KiB signal stack. |
| One game thread runs at a time | The guest lock. A thread holds it while it runs game code or a handler. |
| The lock changes owner only inside a kernel call | When the owner waits, sleeps or ends, or when it made a higher-priority thread ready. |
| Priority | A lower number is a higher priority. Applications use 0x18 to 0x3F. The main thread starts at 0x30. |
| Choice of the next owner | The ready thread with the lowest priority number; with equal priority, the one that became ready first. |
| Hand-over | When a handler makes a higher-priority thread ready (an event signal, a mutex release), the caller gives the lock to it before it returns to the game. |
| Maximum | 16 threads, the main thread included, one thread-local block each. |
| Processor 1 | The sound thread of the game is made on processor 1, a helper on processor 0. Both run under the same guest lock as all others. |

The game runs one guest thread at a time, also for its processor-1 thread. On a 3DS that thread
runs in parallel on the second core. Two game threads that run truly in parallel would create
races that the original never had, and they would look like random memory corruption. So we
accept the difference: the port has exactly one game core.

The guest lock is a direct hand-over. Each game thread waits on its own condition variable, and a
hand-over signals only the new owner. The Linux scheduler never chooses. In an earlier version all
threads waited on one shared condition variable and every hand-over woke all of them. That cost
about a third of the CPU time of the guest process (measurement log).

A thread that gives the lock away inside a kernel call keeps its continuation as data, not on its
stack. Its `GuestCpu` holds the registers that the game will get back. The thread that ends the
wait (a signal, a timeout, an arbiter release) writes the result registers there. A savestate can
therefore store a waiting thread, and a load can continue it on a new Linux thread.

The continuation kinds are: not yet started, waiting (`WaitSynchronizationN`), waiting on an
arbiter, sleeping, ready but preempted, and parked in a poll yield.

A thread can not be interrupted between two of its kernel calls. A VBlank or an audio frame that
makes a higher-priority thread ready only takes effect at the next idle or kernel call. On a 3DS,
an interrupt can preempt a running thread at once. This difference is a known risk, and no run has
shown an effect of it so far.

The poll yield (see [Title patches](04-native-execution.md#title-patches)) adds one more state. A
thread that calls it is parked: it is not ready until the next idle event. While only parked
threads remain, the clock moves to the next VBlank, audio frame or wake time, and the parked
threads become ready again after that. If no such event can come, a parked thread continues with
the clock unchanged.

## The virtual clock

The game sees time only through the virtual clock. It counts ticks of the ARM11 clock:
268 111 856 ticks in one second, from 0 at the start of the guest process. `GetSystemTick` returns
it. The shared page holds a date and time that the game computes from the same clock.

The clock moves in two ways:

1. **At each kernel call.** `svc_dispatch` adds 268 ticks, about 1 µs, before the handler runs. Due sleepers wake.
2. **At an idle.** When no thread can run, the clock jumps to the earliest of these events. It raises what is due there and looks again:
   - the next VBlank grid point;
   - the next audio frame;
   - the earliest wake time of a sleeping thread or of a wait with a timeout.

The real time never moves the clock.

| Event | Grid | Formula for event k |
| --- | --- | --- |
| VBlank pair | 60 a second, from tick 0 | tick `ceil(k × 268 111 856 / 60)` |
| Audio frame | 204.55 a second (160 samples at 32728 Hz), from tick 0 | tick `ceil(k × 268 111 856 × 160 / 32728)`, about 1 310 740 ticks apart |

At a VBlank pair, `gsp::Gpu` queues the VBlank interrupts of the top screen (PDC0) and the bottom
screen (PDC1) and signals the relay event of the game. HID writes the input of that frame. Each
VBlank pair counts as one frame for `--frames`.

At an audio frame, the DSP code mixes one block of 160 samples and signals the event that the game
registered. The audio frames start when the game starts the DSP and stop while the DSP sleeps.

The clock never passes a VBlank grid point without its pair. A sleep across k grid points raises
k pairs, each at its own grid point. The threads that a pair wakes run before the clock moves on. Until 2026-11-30 a long sleep skipped the grid points that it passed. The game then saw
59.44 to 59.75 VBlanks a second on the device, while the audio clock was at its correct rate. Each
skipped VBlank was a late picture. A 3DS raises VBlank whatever its threads do, so we changed
this.

At equal ticks the order is: pending GX completions, VBlank, wake time or timeout, audio frame.
No documentation gives this order. It is an assumption in the code, and tests fix it.

If no thread can run and no event can wake one, the run stops with
`guest: STOP no guest thread can run: every one is waiting or has ended`. A hang that has no
STOP line is a wait that nobody signals.

### Why a virtual clock

A clock that follows only the progress of the game makes every run the same. The same image,
arguments and input give the same log, byte for byte, on the host under `qemu-arm` and on the
device. So a STOP line is reproducible, two logs can be compared, and a savestate is exact.

We learned this early. When `GetSystemTick` returned the real time, logs stopped being identical
in the same step in which the main loop first ran. A timer thread for VBlank would have done the
same. The first virtual clock moved only at `GetSystemTick`, and a loop that yielded while it
waited for a sleeper never ended. Now the clock moves at every kernel call.

### Real time

The real-time speed comes from outside the guest process. With the boundary, the app plays the
sound. At an idle, the guest waits while the audio ring holds more than 8 unread audio frames
(39 ms). So the speed of the sound output of the device sets the speed of the game. Runs on the
host never wait, so tests stay deterministic. [Sound](07-audio.md) and
[Boundary and app](08-boundary-and-app.md) explain the ring.

## Services

The game reaches a service in two steps. It connects to the port `srv:` with `ConnectToPort` and
asks `srv:` for a service by name with the `GetServiceHandle` request. Then it sends requests on
the session that it got back with `SendSyncRequest`.

A request travels in the thread-local block of the calling thread, at `+0x80`. The first word is
the header: the command number and the sizes of the parameters. The handler reads the request and
writes the reply into the same place. `svc_send_sync_request()` in `runtime/hle/svc_ipc.cpp`
selects the service by the session. Each service answers its commands in its own
`runtime/hle/ipc_*.cpp` file. An unknown command stops with `guest: STOP service <name> command 0x…`.

Each service file has one status line, for example:

```
// HLE-STATUS [ndm:u] partial: SuspendScheduler, result 0, no effect
```

| Service | File | What the game uses it for | Status |
| --- | --- | --- | --- |
| `srv:` | `ipc_srv.cpp` | RegisterClient, EnableNotification, GetServiceHandle | partial |
| `err:f` | `ipc_err.cpp` | The report of a fatal error | partial |
| `APT:U` | `ipc_apt.cpp` | Start-up, the APT lock, HOME and sleep | partial |
| `fs:USER` | `ipc_fs.cpp` | RomFS and save data | partial |
| `gsp::Gpu` | `ipc_gsp.cpp` | GX commands, VBlank interrupts, VRAM | partial |
| `dsp::DSP` | `ipc_dsp.cpp` | Sound | partial |
| `cfg:u` | `ipc_cfg.cpp` | Console settings and region | partial |
| `hid:USER` | `ipc_hid.cpp` | Buttons, circle pad, touch, accelerometer, gyroscope | partial |
| `ndm:u` | `ipc_ndm.cpp` | Suspends network daemons | partial |
| `y2r:u` | `ipc_y2r.cpp` | YUV to RGB conversion of movie frames | partial |

No run has asked for `ptm:u`, `mic:u`, `ir:u`, `cam:u`, `soc:U`, `ssl:C`, `cecd:u`, `boss:U`,
`news:u`, `ac:u` or `am:u`. They have no handler.

### srv:

The service manager. It answers RegisterClient and EnableNotification, and gives out a session
for each service in the table above. A name that is not in the table stops with
`GetServiceHandle '<name>'`.

### err:f

The error display port. The game connects to it with `ConnectToPort`, not through `srv:`, and
only when it reports a fatal error. It sends one `Throw` request with an error type, the failed
result and the address of the caller. On a 3DS the error screen then appears and the game does not
continue. In the port, `Throw` is a STOP line with the reported type, result and address.

### APT:U

The applet manager. At start-up the game asks for the APT lock (a mutex) and two events, and it
receives a start parameter. The lock starts free, because no other applet exists in the port.

APT also carries HOME and sleep. The app process can send HOME and SLEEP over the boundary. APT gives the game the matching notification, and the game answers it. When the
game jumps to the Home Menu, the port has no Home Menu to show, so APT wakes the game again at
once.

### fs:USER

The file service. It has two archives.

**RomFS.** The game reads its models, textures, sound and text from the RomFS. The port never
extracts the RomFS. The guest process gets a byte range of the user's own ROM file
(`--romfs <file>:<offset>:<size>`). Each read of the game is a `pread` from that range into game
memory. The buffer that the game names is checked like any other game pointer.

**Save data.** Each guest file is one plain file under the directory that `--save-dir` names, in
`savedata/`. Plain files are easy to inspect and need no container format. The game writes
through to these files, so its own reads see its writes at once.

A later run must never see a save that a kill tore in half. So the archive uses a commit with an
undo copy, and the game's reply never waits for an `fsync` (on the RG DS Plus's exFAT card one
`fsync` held the game up to 430 ms, spike S43):

1. At the run's first change, `savedata/` is copied to `savedata.work`, the run's view. From then on
   the game's changes and reads go to the view; `savedata/` holds the last commit.
2. The game sends `ControlArchive` action 0 (commit). The view's files are copied into memory and
   handed to a helper thread; the reply goes back at once.
3. The helper, one commit at a time and in order: copies `savedata/` to `savedata.undo` (via a
   temporary name, with `fsync`), writes the commit's files into `savedata/`, syncs them, and
   renames `savedata.undo` aside and removes it. The rename is the commit point. A failed step
   stops the run by name on the guest thread (at its next fs:USER request or VBlank).
4. Before END, ExitProcess, a STOP and a savestate, the guest waits for the helper; the view is
   removed at the end.
5. At the start of a run, a `savedata.undo` that a killed run left is put back in place of
   `savedata/`, and a left view is removed. A kill or power loss while the helper works loses at
   most that last commit.

The code assumes that the game commits after every change: the call sites that we read all do. A
close of the archive with uncommitted changes stops, so a wrong assumption shows as a STOP line.

### gsp::Gpu

The graphics service. The game gets the rendering rights and registers its interrupt relay event
and a shared memory block at `0x10000000`. It puts GX commands into a queue in that block. The
handlers check each command and its addresses:

| GX command | What the port does |
| --- | --- |
| 0 RequestDMA | Copies from game memory into VRAM. GSP is the only writer of VRAM. |
| 1 ProcessCommandList | Checks the PICA200 command list; with a recording or the boundary, adds it to the frame record. |
| 2 MemoryFill | Stops. |
| 3 DisplayTransfer | Checks the transfer; with a recording or the boundary, adds it to the frame record. |
| 4 TextureCopy | Supported in one mode only. |
| 5 FlushCacheRegions | Nothing to flush: the port models no cache. |

Each command queues its completion interrupt (PSC0, PSC1, PPF or P3D) by the clock rules above.
VRAM is mapped at `0x1F000000`, zero-filled and read-only for the game, as the extended header of
the game asks.
The guest process draws nothing: it hands each frame record to the app. [Graphics](06-graphics.md)
explains the drawing.

For HOME, GSP also answers ReleaseRight, SaveVramSysArea, RestoreVramSysArea and
ImportDisplayCaptureInfo.

### dsp::DSP

The sound service. The DSP firmware never runs. Our C++ code in the guest process does its work
on the DSP memory once per audio frame: the voices, the filters and the mixer. The game's sound
thread waits for the DSP event every audio frame. [Sound](07-audio.md) explains it.

### cfg:u

The console settings. The game reads three configuration blocks and the region:

| Request | Answer |
| --- | --- |
| Block 0x00070001, sound output mode | 1, stereo |
| Block 0x000A0002, language | 1, English |
| Block 0x00050005, stereo display settings | the fixed values that the 3DS documentation gives |
| SecureInfoGetRegion | 1, USA |

### hid:USER

The input service. The game gets a shared memory block of one page and five events. It maps the
block read-only. The HLE writes the block at each VBlank pair, with `mprotect` around the write:

- the buttons and the circle pad;
- the touch screen;
- the accelerometer, once the game enables it;
- the gyroscope, once the game enables it, as ring entries with the turn of the device.

The input comes from the app process over the boundary, or from an input script
(`--input-script`) in tests. Without either, no button is pressed, the circle pad is centred and
nothing touches the screen. The gyroscope calibration values are chosen values, because no real
3DS gives them here.

### ndm:u

The network daemon manager. The game sends one SuspendScheduler request. The port has no network
and no daemons, so the answer is success with no effect.

### y2r:u

The YUV to RGB converter. The game uses it for the movie of a Sheikah stone vision and opens it
again after HOME. For each movie picture, the game sets the formats, the size (400×240), the
coefficients and the buffers, then sends StartConversion and waits for the transfer-end event.

The port converts the whole picture before it replies, then signals the event. So the game never
sees a busy converter. It supports only YUV 4:2:0 8-bit planes to 24-bit RGB in 8×8 tiles, without
rotation, with coefficient set 2. Other settings stop. The colour coefficients (ITU-R BT.601,
limited range) and the byte order are assumptions that wait for the maintainer's look.

## Adding a handler

When a STOP line names a kernel call `0xNN`:

1. In `runtime/hle/svc_list.inc`, change `SVC_TODO(0xNN, Name)` to `SVC(0xNN, Name, svc_name)`.
2. Add the status comment at the end of that line: `// partial: <limits>`.
3. Write `void svc_name(GuestCpu* cpu)` in a `.cpp` file in `runtime/hle/`.
4. Declare it in `runtime/hle/svc_handlers.h`. Add a new file to `tools/build-guest.sh`.
5. Read the arguments from `cpu->r[0]`–`cpu->r[4]` as `docs/hle-services.md` lists them.
6. Write the result code to `cpu->r[0]` and an output value to `cpu->r[1]`. Change nothing else.
7. Check every game pointer with `guest_range_ok`, and before a write also with `guest_range_writable`.
8. Write a test program in `tests/guest/` (see below). It must fail when the handler is removed.

For a new service, add its name to `srv:`, write its `ipc_<name>.cpp` with a
`// HLE-STATUS [<name>] <status>: <limits>` line, and answer only the commands that the STOP line
names.

A complete handler:

```cpp
// svc 0x28 GetSystemTick: no arguments; returns a 64-bit tick count in r0 (low) and r1 (high).
void svc_get_system_tick(GuestCpu* cpu) {
  const uint64_t ticks = threads_system_tick();
  cpu->r[0] = uint32_t(ticks);
  cpu->r[1] = uint32_t(ticks >> 32);
}
```

Set-up that must happen before the first game instruction goes into `hle_init()` in
`runtime/hle/svc.cpp`. It runs while the system pages are still writable.

## Tests inside the loader

The HLE tests are small C programs that the real guest loader loads and runs, with real `svc`
instructions. So each test goes through the patcher, the stubs, `entry.s`, the dispatcher and the
handler. The header `tests/guest/guest_test.h` gives `svc_call()`, `CHECK()` and `PASS()`.
`tests/guest/run.sh` builds and runs every file by its name prefix:

| File | What the program must do | Expected end |
| --- | --- | --- |
| `t_<name>.c` | Make real kernel calls and check the answers | `PASS`, exit 0 |
| `s_<name>.c` | Ask for something with no implementation; line 1 is `// expect-stop: <text>` | a STOP line with that text, exit 3 |
| `x_<name>.c` | Fail a `CHECK` on purpose | the check failure |
| `c_<name>.c` | Write memory that the game may only read, or read through null | one `data abort … (guest code)` line, exit 139 |
| `f_<name>.c` | Never end by itself; line 1 is `// frames: <n>` | `--frames` ends it, exit 4 |
| `b_<name>.c` | An `f_` program that needs the input block of the boundary | run by `tests/boundary/` |

To add a test, add the file. `tests/guest/run.sh` finds every `t_`, `s_`, `x_`, `c_` and `f_` file.

The `s_` programs prove that the process stops instead of guessing. The `x_` programs prove that a
failed check really fails the test. The `c_` programs prove that a forbidden write kills the
process and that the fault handler names it.

These programs run under `qemu-arm` on the host. Under `qemu-arm` there is no safety net, so a test
program must never execute a `svc` that the patcher did not rewrite.

## Sources

- `docs/hle-services.md`: registers and call sites of each kernel call, services and requests seen, calls the game never makes
- `docs/guest-process.md` §7, §9, §10: handler procedure, rules, test kinds, thread facts
- `python3 tools/hle-status.py` (run 2026-12-09): status and limits of each kernel call and service
- `runtime/hle/svc_list.inc`: the kernel call table and status lines
- `runtime/hle/svc.cpp`: `svc_dispatch`, `hle_stop`, `hle_init`
- `runtime/hle/svc_ipc.cpp`: `ConnectToPort`, `SendSyncRequest`, the request buffer
- `runtime/hle/handles.h`: object kinds, handle slots, aliases, invalid-handle result
- `runtime/guest/loader.cpp`: `guest_range_ok`, `guest_range_writable`, `guest_range_add`
- `runtime/hle/threads.cpp`: thread model, guest lock, continuations, virtual clock, grids, idle order
- `runtime/hle/ipc_*.cpp`: header comments and status lines of each service
