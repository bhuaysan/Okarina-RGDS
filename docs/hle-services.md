# HLE status — kernel calls and services

Owner: `hle-kernel`. Update the row in the same change that touches the handler.

Status legend: `unknown` (never observed) | `todo` (the game uses it, no handler) |
`stubbed` (returns a fixed answer) | `partial` (main path works, limits listed) |
`done` (exercised by a test or a milestone demo).

How to add a handler: `docs/guest-process.md` §7.

## 1. Kernel calls (`svc`)

These are **all** the service-call numbers that occur as an unconditional `svc` in the
game's code: 23 numbers, 322 sites (measured over the whole `.text` of the USA image,
2026-11-25). Four more sites are conditional: three `CloseHandle` and one `ExitProcess`,
both already in the table. A number that is not in this table is not called by this game.

Register columns: what the game puts in each register before the `svc`, and where it reads
the answer afterwards. **Verified** means it was read off the game's own code around the
call site named in the last column — the game loads those registers before the call and
reads those registers after it. `r0` after every call is the result code: `0` = success,
bit 31 set = failure. The names and C signatures of all calls below agree with the saved
page `docs/reference/SVC - 3dbrew.html`.

| Nr | Name | Sites | In | Out | Status | Register evidence |
| --- | --- | --- | --- | --- | --- | --- |
| `0x01` | ControlMemory | 1 | `r0` operation, `r1` addr0, `r2` addr1, `r3` size, `r4` permissions | `r0` result, `r1` address | partial — commit and free, heap and linear; other actions stop; `tests/run.sh` "guest test memory" | verified, site `0x00301A18` |
| `0x03` | ExitProcess | 2 | none | does not return | done — `tests/run.sh` "guest runs the synthetic program" | — |
| `0x08` | CreateThread | 1 | `r0` priority (0x18–0x3F for applications, lower is higher), `r1` entry point, `r2` argument, `r3` stack top, `r4` processor id (−2 = the process's default core) | `r0` result, `r1` thread handle | partial — processor -2, 0 and 1, all three under the one guest lock and priority rule (ledger A62), and priorities 0x18–0x3F; at most 8 threads; `tests/run.sh` "guest test threads", "guest test thread_processor" | verified, site `0x0042218C`; processor 1 from `0x004660A0` (the sound thread), 0 from `0x0046624C` (its helper); the same register list is stated in the reference (Multi-threading) |
| `0x09` | ExitThread | 1 | none | does not return | partial — a thread that holds a mutex stops (releasing it on exit is not implemented); the object goes with its last handle, the host thread and signal stack at the next CreateThread; `tests/run.sh` "guest test threads", "guest test thread_cycles" | verified, site `0x00447F84` |
| `0x0A` | SleepThread | 14 | `r0` nanoseconds low, `r1` nanoseconds high | none | partial — 2026-11-25: the 0-or-less "yield to the same or higher priority" meaning is from memory (`docs/assumptions.md` A41); `tests/run.sh` "guest test threads", "guest test sleep_yield" | two registers verified, site `0x00208CF4` (both zero there, so which is low and which is high is from memory) |
| `0x14` | ReleaseMutex | 21 | `r0` mutex handle | `r0` result | partial — undoes one lock of the caller's, the last one frees the mutex and wakes a waiter (ledger A45); a mutex the caller does not hold stops; `tests/run.sh` "guest test mutex_recursive" | verified, site `0x002C32BC` |
| `0x17` | CreateEvent | 1 | `r1` reset type | `r0` result, `r1` event handle | partial — ONESHOT and STICKY; PULSE stops; `tests/run.sh` "guest test threads" | verified, site `0x0030DD68` |
| `0x18` | SignalEvent | 11 | `r0` event handle | `r0` result | done — `tests/run.sh` "guest test threads" | verified, site `0x002135E8` |
| `0x19` | ClearEvent | 8 | `r0` event handle | `r0` result | done — `tests/run.sh` "guest test apt_initialize" | verified, site `0x002C34FC` |
| `0x1F` | MapMemoryBlock | 1 | `r0` block handle, `r1` address, `r2` my permissions, `r3` other permissions | `r0` result | partial — only a block gsp::Gpu or hid:USER handed out, once, at a page-aligned address in `0x10000000`–`0x14000000`, with the permission its service gives it (gsp::Gpu read-write, hid:USER read-only, mapped read-only) for this process and DONTCARE (`0x10000000`) for the other; anonymous memory, zero at first (ledgers A53, A66), registered with `guest_range_add`; the block keeps its address; everything else stops; `tests/run.sh` "guest test map_memory_block", "guest test hid" | verified, site `0x0030DD34` |
| `0x20` | UnmapMemoryBlock | 1 | `r0` block handle, `r1` address | `r0` result | todo | `r0`/`r1` from memory; result test verified, site `0x0030E360` |
| `0x21` | CreateAddressArbiter | 1 | none | `r0` result, `r1` arbiter handle | done — `tests/run.sh` "guest test handles" | verified, site `0x0041A4A8` |
| `0x22` | ArbitrateAddress | 48 | `r0` arbiter handle, `r1` address, `r2` type, `r3` value, `r4`/`r5` timeout ns low/high | `r0` result | partial — types 0 SIGNAL (up to `r3` waiters of that arbiter and address, highest priority first; negative: all), 1 WAIT_IF_LESS_THAN and 2 DECREMENT_AND_WAIT_IF_LESS_THAN (ledger A49); the timeout types 3 and 4 and an address outside guest memory stop; `tests/run.sh` "guest test arbiter", "guest test apt_initialize" | `r0`, `r2`, `r3` verified, site `0x002135E0`; type 1 seen at site `0x002DF2E4`; `r1`, `r4`, `r5` from memory. Types (reference, Multi-threading): 0 signal, 1 wait-if-less-than, 2 decrement-and-wait, 3 and 4 the same with a timeout |
| `0x23` | CloseHandle | 64 | `r0` handle | `r0` result | partial — 2026-11-25: closing the last handle of a thread that has not exited stops (the reference says CloseHandle on a thread handle ends the thread only when its reference count reaches 0; we do not model that and stop by name instead); `tests/run.sh` "guest test handles", "guest program s_close_running_thread" | verified, site `0x002C136C` |
| `0x25` | WaitSynchronizationN | 1 | `r0` timeout ns low, `r1` pointer to handle array, `r2` handle count, `r3` wait-all flag, `r4` timeout ns high | `r0` result, `r1` index of the handle that woke it | partial — events, threads, semaphores and mutexes (a mutex the caller already holds is locked once more, ledger A45), the current-thread alias `0xFFFF8000`, any-of, no timeout; a handle list outside guest memory and everything else stops; `tests/run.sh` "guest test threads", "guest test semaphore", "guest test wait_self", "guest test apt_lock", "guest test mutex_recursive", "guest program s_wait_bad_list" | verified, site `0x0030DBE0` |
| `0x27` | DuplicateHandle | 1 | `r1` original handle | `r0` result, `r1` new handle | partial — any open handle and the current thread; the current process stops; `tests/run.sh` "guest test duplicate" | verified, site `0x00100068` |
| `0x28` | GetSystemTick | 36 | none | `r0` ticks low, `r1` ticks high (no result code) | done — 268,111,856 ticks per second, counted from the start of the process (ledger A46); `tests/run.sh` "guest test system_tick" | verified, site `0x002CE514` |
| `0x2D` | ConnectToPort | 1 | `r1` pointer to the port name (a C string) | `r0` result, `r1` session handle | partial — only the port `srv:`; every other port stops; `tests/run.sh` "guest test srv" | verified, site `0x002FA7BC` |
| `0x32` | SendSyncRequest | 104 | `r0` session handle; the request is in the thread-local block at `+0x80` | `r0` result; the reply is in the same place | partial — sessions to `srv:` and, from its GetServiceHandle, to `APT:U`, `fs:USER`, `gsp::Gpu` and the file sessions `fs:USER` opens (`runtime/hle/svc_ipc.cpp`); a request to any other session kind stops, and so does any command of these services that is not listed in section 2; `tests/run.sh` "guest test srv", "guest test apt_lock", "guest test fs_initialize", "guest test gsp" | `r0` verified, site `0x002C48A4`; the `+0x80` buffer per reference (Thread Local Storage) |
| `0x35` | GetProcessId | 1 | `r1` process handle | `r0` result, `r1` process id | todo | verified, site `0x00307950` |
| `0x38` | GetResourceLimit | 1 | `r1` process handle | `r0` result, `r1` resource-limit handle | partial — only the committed-memory name (1) and only the current process; `tests/run.sh` "guest test reslimit" | verified, site `0x00416CB0` |
| `0x3A` | GetResourceLimitCurrentValues | 1 | `r0` pointer to the output array of 64-bit values, `r1` resource-limit handle, `r2` pointer to the array of limit names (32-bit each), `r3` count | `r0` result | partial — only the committed-memory name (1) and only the current process; `tests/run.sh` "guest test reslimit" | verified, site `0x0041659C` |
| `0x3C` | Break | 1 | `r0` reason | unknown — a return instruction follows the call site, so do not assume it never returns | todo | `r0` passed through unchanged, site `0x002FB92C` |
| `0x3D` | OutputDebugString | 0 in the game; used by our test programs | `r0` pointer to text, `r1` length | none | done — `tests/run.sh` "guest runs the synthetic program" | signature per reference (SVC) |

Notes that follow from the table:

- The game never calls `CreateMutex` (`0x13`), yet releases mutexes 21 times. The mutex
  handles therefore come from somewhere else — a service reply. One is traced: the lock
  handle in the reply to `APT:U` GetLockHandle, which the game waits on next (round 023).
  Do not add `CreateMutex` because it "must be needed".
- The game never calls `WaitSynchronization1` (`0x24`); every wait goes through
  `WaitSynchronizationN`, which has a single site (a shared wrapper).
- Two handle values are not real handles but aliases the kernel understands:
  `0xFFFF8001` = the current process, `0xFFFF8000` = the current thread (reference, SVC).
  The game passes exactly these values: `GetResourceLimit` gets `0xFFFF8001`,
  `DuplicateHandle` gets `0xFFFF8000` (measured).
- The result code for a handle that is not open, or is of the wrong kind, is `0xD8E007F7`
  (reference, SVC).
- **Order of the first calls** (measured 2026-11-25, identical on host and device):
  `0x21`, `0x38`, `0x3A`, `0x23`, `0x01`, `0x01`, `0x27`, `0x2D`, `0x32`, `0x32`, `0x08`.
  Rounds 016-020 in `docs/overnight/` implement them in that order, up to but not
  including `0x08`.
- `ControlMemory`: the game's two start-up calls pass `r4 = 3` (read and write), measured.
- `CreateThread`: the game's first call passes `r0 = 0x18` (priority), `r4 = 0xFFFFFFFE`
  (processor id), and a stack top inside the program's own data segment, measured.

## 2. Services (reached through `ConnectToPort` and `SendSyncRequest`)

Observed so far (2026-11-25): the game connects to the port `srv:`, sends it the requests
with headers `0x00010002` and `0x00020000`, creates a thread, and then asks `srv:` for
`APT:U` (header `0x00050100`). A throwaway run that answered loosely also saw `fs:USER`
and the error port `err:f`, in that order; those two are not reliable beyond their names,
because by then the answers the game had been given were wrong.

A row changes only when a log line of a build **in the tree** shows the game asking for
that service.

| Service | Status | Since | Evidence |
| --- | --- | --- | --- |
| `srv:` service manager | partial — RegisterClient, EnableNotification (its semaphore is never signalled: nothing publishes a notification), GetServiceHandle("APT:U", "fs:USER", "gsp::Gpu", "dsp::DSP", "cfg:u", "hid:USER", "ndm:u"); `tests/run.sh` "guest test srv", "guest test semaphore", "guest test fs_initialize", "guest test gsp", "guest test dsp", "guest test cfg", "guest test hid", "guest test ndm" | 2026-11-25 | requests `0x00010002`, `0x00020000`, `0x00050100` seen |
| `fs:USER` (RomFS + saves) | partial — Initialize (word 1 `0x20` only); OpenFileDirectly of the RomFS level-3 image only (archive `0x3`, empty archive path, 12-byte binary path of zeros, read; ledger A47), read in place from the `--romfs` range, without which it stops; its file answers Read (inside the image) and Close (A48); every other command stops; `tests/run.sh` "guest test fs_initialize", "guest test fs_open", "guest test fs_romfs" | 2026-11-25 | requests `0x08010002` (Initialize), `0x08030204` (OpenFileDirectly) twice, file `0x080200C2` (Read) and `0x08080000` (Close) seen |
| `hid:USER` | partial — no input exists yet (`PLAN.md` §4.6); GetIPCHandles (once; result 0, a new 0x1000-byte shared memory block, read-only for the game, and five new events, clear, ONESHOT; HID keeps the block and the events; the block stays zero: no button, circle pad centred, no touch, ledger A66); EnableAccelerometer and EnableGyroscopeLow (result 0, no effect, A66); GetGyroscopeLowCalibrateParam (result 0; chosen values, per axis zero point 0, unit points +468 and -468, ledger A67) and GetGyroscopeLowRawToDpsCoefficient (result 0; chosen 0.0625, A67); every other command stops; `tests/run.sh` "guest test hid", "guest test hid_gyro" | 2026-11-25 | GetServiceHandle `hid:USER` (from `0x0041B5A8`), request `0x000A0000` (GetIPCHandles, site `0x00423250`), MapMemoryBlock of its block at `0x10002000`, read-only (site `0x0030DD34`), `0x00110000` (EnableAccelerometer, site `0x004370CC`), `0x00130000` (EnableGyroscopeLow, site `0x004232B4`); `0x00160000` (GetGyroscopeLowCalibrateParam, site `0x0044A548`), `0x00150000` (GetGyroscopeLowRawToDpsCoefficient, site `0x0044A590`) |
| `gsp::Gpu` (framebuffers, command lists, vblank) | partial — AcquireRight (flag 0 for the current process only, once; result 0); RegisterInterruptRelayQueue (flags 1 and an event only, once; result 0, thread index 0, a new handle to a 0x1000-byte shared memory block, ledger A52; GSP keeps the event and the block; the block gets its memory when the game maps it, svc `0x1F`); TriggerCmdReqQueue (runs client 0's GX command queue on the calling thread until it is empty; command 5 FlushCacheRegions, which flushes nothing and raises no interrupt, ledger A54; command 1 ProcessCommandList, acknowledged without running the list: it raises P3D in client 0's interrupt queue and signals the relay event, ledger A55; every other GX command stops); SetInternalPriorities (0x19 and 0x1A only; result 0, no effect, ledger A63); FlushDataCache (a buffer inside guest memory in the linear region, the current process only; result 0, flushes nothing, ledger A64); every other command stops. VBlank: when no guest thread can run, PDC0 then PDC1 go into client 0's interrupt queue and the relay event is signalled (not with "skip PDC" set or before the memory is mapped; a count of 0x20 stops; not again while only the threads it woke have run; ledgers A69, A70); `tests/run.sh` "guest test gsp", "guest test map_memory_block", "guest test gsp_queue", "guest test gsp_command_list", "guest test gsp_priorities", "guest test gsp_flush_data", "guest test gsp_vblank" | 2026-11-25 | requests `0x00160042` (AcquireRight), `0x00130042` (RegisterInterruptRelayQueue), `0x000C0000` (TriggerCmdReqQueue: GX command 5 FlushCacheRegions, then GX command 1 ProcessCommandList) seen; after the P3D the game asks for `dsp::DSP`; after the processor-1 thread, `0x001E0080` (SetInternalPriorities, site `0x004236FC`) and `0x00080082` (FlushDataCache, site `0x004663A8`); the game then asks `cfg:u` for `0x00020000`; the frame wait `0x003101DC` ends after an idle VBlank (interrupts 2 and 3, handlers `0x00415B24` and `0x00415B68`); after two the game queues GX command 3 |
| `APT:U` (lifecycle, lid) | partial — GetLockHandle (flags 0 only; the lock is one mutex, free at start); Initialize (AppID `0x300` and AppletAttr 0 only, once; two STICKY events, the resume event signalled at start, and the start parameter waiting); Enable (AppletAttr 0 only, once, after Initialize; ledger A50); NotifyToWait (returns 0); ReceiveParameter (AppID `0x300` only; returns the start parameter once, command 1 WAKEUP from `0x101` without data or handle, A50; with no parameter waiting it stops); AppletUtility (only 7 UnlockTransition of transition `0x14` and 4 SleepIfShellClosed with input 0, each with a 1-byte output; result and Applet Result 0, no output, ledger A51); every other command stops; `tests/run.sh` "guest test apt_lock", "guest test apt_initialize", "guest test apt_enable", "guest test apt_utility" | 2026-11-25 | requests `0x00010040` (GetLockHandle), `0x00020080` (Initialize), `0x00030040` (Enable), `0x00430040` (NotifyToWait), `0x000D0080` (ReceiveParameter), `0x004B00C2` (AppletUtility 7, then 4) seen |
| `cfg:u` (console configuration) | partial — GetConfigInfoBlk2 of block 0x00070001 (sound output mode, size 1; stereo, 1), 0x000A0002 (language, size 1; EN, 1) and 0x00050005 (stereo display settings, size 0x20; the eight floats of `Config Savegame`), each with its own size and the whole buffer in guest memory; result 0, ledger A61; SecureInfoGetRegion (result 0, USA, 1, ledger A61); every other block and command stops; `tests/run.sh` "guest test cfg", "guest test cfg_region", "guest test cfg_blocks" | 2026-11-25 | request `0x00010082` (GetConfigInfoBlk2, block 0x00070001) seen, then CloseHandle of the session; the game next creates a thread on processor 1. Later `0x00020000` (SecureInfoGetRegion, site `0x00435FF8`, from `0x00422D04`), block 0x000A0002 (from `0x0041B4F8`) and, in a second session, block 0x00050005 (from `0x004180D0`); the game then asks `srv:` for `hid:USER` |
| `ptm:u` / `ptm:s` | unknown | — | — |
| `ndm:u` | partial — no network and no daemon exist here; SuspendScheduler (only the low byte of word 1 is read, 0 only: wait for completion; result 0, no effect, ledger A68); every other command stops; `tests/run.sh` "guest test ndm" | 2026-11-25 | GetServiceHandle `ndm:u` (`0x00417DD0`, from `0x00416B18`), request `0x00080040` (SuspendScheduler, site `0x0041BB58`, from `0x00416B48`); the game then waits for a VBlank (`0x003101DC`: GSP interrupts 2 and 3, counted by `0x00415B24` and `0x00415B68`), which nothing raises yet |
| `ndsp` / `dsp::DSP` (audio, risk R4) | partial — no DSP runs and no audio is built; LoadComponent (masks 0xFF, the buffer in guest memory, once; result 0, component loaded 1, the component is not read, ledger A56; maps DSP memory 0x1FF00000, 0x80000 bytes, read-write); RegisterInterruptEvents (interrupt 2, channel 2 and an event only, once; result 0; DSP keeps the event); GetSemaphoreEventHandle (once; result 0, a handle to a new event, clear, ONESHOT, ledger A57); SetSemaphoreMask (mask 0x2000 only; result 0, no effect); WriteProcessPipe (channel 2, 4 bytes, first halfword 0 only, once; result 0; puts count 15 and 15 structure addresses on pipe 2, ledger A58); SetSemaphore (0x4000 only; result 0; the first after the pipe write signals the registered event, later ones nothing, ledger A59); ReadPipeIfPossible (channel 2, peer 0 only; copies what is queued, at most the size; result 0 and the read size); ConvertProcessAddressFromDspDram (DSP 0x8000-0xBFFF and 0x18000-0x1BFFF only; result 0, (a << 1) + 0x1FF40000); GetHeadphoneStatus (result 0, not inserted, ledger A60); every other command stops; `tests/run.sh` "guest test dsp", "guest test dsp_pipe" | 2026-11-25 | requests `0x001100C2`, `0x00150082`, `0x00160000`, `0x00170040`, then `0x000D0082` (WriteProcessPipe, channel 2), `0x00070040` (SetSemaphore 0x4000, twice), `0x001000C0` (ReadPipeIfPossible, twice), `0x000C0040` (Convert, 30 times), `0x001F0000` (GetHeadphoneStatus) seen; the game then asks srv: for `cfg:u` |
| `y2r:u` | unknown | — | — |
| `mic:u` / `ir:u` / `cam:u` | unknown | — | — |
| `soc:U` / `ssl:C` | unknown | — | — |
| `cecd:u` / `boss:U` / `news:u` / `ac:u` | unknown | — | — |
| `am:net` / `am:u` (title/save data) | unknown | — | — |
