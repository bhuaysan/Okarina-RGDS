# HLE — kernel calls and services

Kept by whoever changes a handler (`AGENTS.md` §7). This page holds what the game does: the registers of each kernel call, the
requests it sends each service, and where that was read. It holds **no status** (ROADMAP D28): a
handler's status is one line at the handler — the comment on its `SVC(...)` line in
`runtime/hle/svc_list.inc`, or `// HLE-STATUS [<service>] <status>: <limits>` in the service's
`runtime/hle/ipc_*.cpp` — and `python3 tools/hle-status.py` prints the table (`tests/docs` checks
that every handler has its line). Statuses: `todo` (the game uses it, no handler), `stubbed` (a
fixed answer), `partial` (the main path; the rest stops by name), `done`. The status texts kept here
until D28, with their test names, are in `git show 31befb3:docs/hle-services.md`.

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

| Nr | Name | Sites | In | Out | Register evidence |
| --- | --- | --- | --- | --- | --- |
| `0x01` | ControlMemory | 1 | `r0` operation, `r1` addr0, `r2` addr1, `r3` size, `r4` permissions | `r0` result, `r1` address | verified, site `0x00301A18` |
| `0x03` | ExitProcess | 2 | none | does not return | — |
| `0x08` | CreateThread | 1 | `r0` priority (0x18–0x3F for applications, lower is higher), `r1` entry point, `r2` argument, `r3` stack top, `r4` processor id (−2 = the process's default core) | `r0` result, `r1` thread handle | verified, site `0x0042218C`; processor 1 from `0x004660A0` (the sound thread), 0 from `0x0046624C` (its helper); the same register list is stated in the reference (Multi-threading) |
| `0x09` | ExitThread | 1 | none | does not return | verified, site `0x00447F84` |
| `0x0A` | SleepThread | 14 | `r0` nanoseconds low, `r1` nanoseconds high | none | two registers verified, site `0x00208CF4` (both zero there, so which is low and which is high is from memory) |
| `0x14` | ReleaseMutex | 21 | `r0` mutex handle | `r0` result | verified, site `0x002C32BC` |
| `0x17` | CreateEvent | 1 | `r1` reset type | `r0` result, `r1` event handle | verified, site `0x0030DD68`; its seven callers pass reset type 1 (`0x002FA2C4`) or 0 (`0x004019CC`, `0x004182C8`, `0x0041832C`, `0x00418388`, `0x00497464`, `0x004974A4`), never 2 (PULSE) |
| `0x18` | SignalEvent | 11 | `r0` event handle | `r0` result | verified, site `0x002135E8` |
| `0x19` | ClearEvent | 8 | `r0` event handle | `r0` result | verified, site `0x002C34FC` |
| `0x1F` | MapMemoryBlock | 1 | `r0` block handle, `r1` address, `r2` my permissions, `r3` other permissions | `r0` result | verified, site `0x0030DD34` |
| `0x20` | UnmapMemoryBlock | 1 | `r0` block handle, `r1` address | `r0` result | `r0`/`r1` from memory; result test verified, site `0x0030E360` |
| `0x21` | CreateAddressArbiter | 1 | none | `r0` result, `r1` arbiter handle | verified, site `0x0041A4A8` |
| `0x22` | ArbitrateAddress | 48 | `r0` arbiter handle, `r1` address, `r2` type, `r3` value, `r4`/`r5` timeout ns low/high | `r0` result | `r0`, `r2`, `r3` verified, site `0x002135E0`; type 1 seen at site `0x002DF2E4`; `r1`, `r4`, `r5` from memory. Types (reference, Multi-threading): 0 signal, 1 wait-if-less-than, 2 decrement-and-wait, 3 and 4 the same with a timeout |
| `0x23` | CloseHandle | 64 | `r0` handle | `r0` result | verified, site `0x002C136C` |
| `0x25` | WaitSynchronizationN | 1 | `r0` timeout ns low, `r1` pointer to handle array, `r2` handle count, `r3` wait-all flag, `r4` timeout ns high | `r0` result, `r1` index of the handle that woke it (on a timeout `r0` = `0x09401BFE`, `r1` as passed; round 135) | verified, site `0x0030DBE0` |
| `0x27` | DuplicateHandle | 1 | `r1` original handle | `r0` result, `r1` new handle | verified, site `0x00100068` |
| `0x28` | GetSystemTick | 36 | none | `r0` ticks low, `r1` ticks high (no result code) | verified, site `0x002CE514` |
| `0x2D` | ConnectToPort | 1 | `r1` pointer to the port name (a C string) | `r0` result, `r1` session handle | verified, site `0x002FA7BC` |
| `0x32` | SendSyncRequest | 104 | `r0` session handle; the request is in the thread-local block at `+0x80` | `r0` result; the reply is in the same place | `r0` verified, site `0x002C48A4`; the `+0x80` buffer per reference (Thread Local Storage) |
| `0x35` | GetProcessId | 1 | `r1` process handle | `r0` result, `r1` process id | verified, site `0x00307950` |
| `0x38` | GetResourceLimit | 1 | `r1` process handle | `r0` result, `r1` resource-limit handle | verified, site `0x00416CB0` |
| `0x3A` | GetResourceLimitCurrentValues | 1 | `r0` pointer to the output array of 64-bit values, `r1` resource-limit handle, `r2` pointer to the array of limit names (32-bit each), `r3` count | `r0` result | verified, site `0x0041659C` |
| `0x3C` | Break | 1 | `r0` reason | unknown — a return instruction follows the call site, so do not assume it never returns | `r0` passed through unchanged, site `0x002FB92C` |
| `0x3D` | OutputDebugString | 0 in the game; used by our test programs | `r0` pointer to text, `r1` length | none | signature per reference (SVC) |

Notes that follow from the table:

- The game never calls `CreateMutex` (`0x13`), yet releases mutexes 21 times. The mutex
  handles therefore come from somewhere else — a service reply. One is traced: the lock
  handle in the reply to `APT:U` GetLockHandle, which the game waits on next (round 023).
  Do not add `CreateMutex` because it "must be needed".
- The game never calls `WaitSynchronization1` (`0x24`); every wait goes through
  `WaitSynchronizationN`, which has a single site (a shared wrapper). Checked again for
  ROADMAP item 123: no word of `code.elf` (any offset) is an ARM `svc 0x24`, and the image
  has no Thumb code — of the three `0xDF24` halfwords, the one in `.text` is the low half of
  the ARM `bl` at `0x004810DC`, the other two are in `.data` and the symbol table. The saved
  SVC page gives only its C signature, `Result WaitSynchronization1(Handle handle, s64
  timeout_nanoseconds)`, not its registers. So it stays a stop by name
  (`tests/guest/s_wait_sync1.c`); a game site or a page with its registers would settle it.
- Two handle values are not real handles but aliases the kernel understands:
  `0xFFFF8001` = the current process, `0xFFFF8000` = the current thread (reference, SVC).
  The game passes exactly these values: `GetResourceLimit` gets `0xFFFF8001`,
  `DuplicateHandle` gets `0xFFFF8000` (measured).
- The result code for a handle that is not open, or is of the wrong kind, is `0xD8E007F7`
  (reference, SVC).
- **Order of the first calls** (measured 2026-11-25, identical on host and device):
  `0x21`, `0x38`, `0x3A`, `0x23`, `0x01`, `0x01`, `0x27`, `0x2D`, `0x32`, `0x32`, `0x08`.
  All eleven have handlers (`runtime/hle/svc_list.inc`).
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

| Service | Requests seen and where |
| --- | --- |
| `srv:` service manager | requests `0x00010002`, `0x00020000`, `0x00050100` seen |
| `fs:USER` (RomFS + saves) | requests `0x08010002` (Initialize), `0x08030204` (OpenFileDirectly) twice, file `0x080200C2` (Read) and `0x08080000` (Close) seen; `0x080C00C2` (OpenArchive SaveData, site `0x00435D44`), `0x080E0080` (CloseArchive, site `0x004000EC`) and `0x080201C2` (OpenFile of a root file, read, not found, site `0x00400034`) seen; with `docs/input/save-files.input`: OpenFile flags 6 of `/save00.bin`-`/save02.bin`, file `0x08050080` (SetSize 0x14DC), `0x08030102` (Write, 0x14DC bytes, option 0x101), Close, `0x080D0144` (ControlArchive action 0, site `0x00435E4C`, from `0x002FC0B0`), then OpenFile flags 1 and Read of the file; from the owner's recording of the file select, `0x08040142` (DeleteFile of a save file in the open SaveData archive, wrapper `0x004001A8`): answered with result 0 for a closed, existing file; a missing or still open file stops; the same replay with `--svc-trace` shows DeleteFile, then `0x080D0144` (commit), then CloseArchive: every change the game makes is committed before it closes the archive |
| `hid:USER` | GetServiceHandle `hid:USER` (from `0x0041B5A8`), request `0x000A0000` (GetIPCHandles, site `0x00423250`), MapMemoryBlock of its block at `0x10002000`, read-only (site `0x0030DD34`), `0x00110000` (EnableAccelerometer, site `0x004370CC`), `0x00130000` (EnableGyroscopeLow, site `0x004232B4`); `0x00160000` (GetGyroscopeLowCalibrateParam, site `0x0044A548`), `0x00150000` (GetGyroscopeLowRawToDpsCoefficient, site `0x0044A590`); later also `0x00120000` (DisableAccelerometer) and `0x00140000` (DisableGyroscopeLow) |
| `gsp::Gpu` (framebuffers, command lists, vblank) | requests `0x00160042` (AcquireRight), `0x00130042` (RegisterInterruptRelayQueue), `0x000C0000` (TriggerCmdReqQueue: GX command 5 FlushCacheRegions, then GX command 1 ProcessCommandList) seen; after the P3D the game asks for `dsp::DSP`; after the processor-1 thread, `0x001E0080` (SetInternalPriorities, site `0x004236FC`) and `0x00080082` (FlushDataCache, site `0x004663A8`); the game then asks `cfg:u` for `0x00020000`; the frame wait `0x003101DC` ends after an idle VBlank (interrupts 2 and 3, handlers `0x00415B24` and `0x00415B68`); after two the game queues GX command 3 (DisplayTransfer from VRAM to the linear heap: the top screen twice, then the bottom); after the third, with its three PPFs still pending (no idle), the game asks `fs:USER` for `0x080C00C2`; after it, `0x000B0040` (SetLcdForceBlack, flag 0, site `0x003FD3FC`) and DisplayTransfers with a 2x1 downscale (flags `0x01001000`) each frame; then GX command 0 RequestDMA (header `0x01000100`, flush 1, from the linear heap into VRAM, 537 in the run) and direct reads of VRAM (`0x0045924C`); for HOME and sleep also `0x00170000` (ReleaseRight), `0x00190000` (SaveVramSysArea), `0x001A0000` (RestoreVramSysArea) and `0x00180000` (ImportDisplayCaptureInfo) |
| `APT:U` (lifecycle, lid) | requests `0x00010040` (GetLockHandle), `0x00020080` (Initialize), `0x00030040` (Enable), `0x00430040` (NotifyToWait), `0x000D0080` (ReceiveParameter), `0x004B00C2` (AppletUtility 7, then 4) seen; for HOME and sleep (rounds 132, 135) also `0x000B0040` (InquireNotification), `0x003E0080` (ReplySleepQuery), `0x003F0040` (ReplySleepNotificationComplete), `0x00090040` (IsRegistered), `0x00050040` (GetAppletManInfo), `0x002B0000` (PrepareToJumpToHomeMenu), `0x000C0104` (SendParameter), `0x002C0044` (JumpToHomeMenu), `0x00400042` (SendCaptureBufferInfo) and `0x000E0080` (GlanceParameter) |
| `cfg:u` (console configuration) | request `0x00010082` (GetConfigInfoBlk2, block 0x00070001) seen, then CloseHandle of the session; the game next creates a thread on processor 1. Later `0x00020000` (SecureInfoGetRegion, site `0x00435FF8`, from `0x00422D04`), block 0x000A0002 (from `0x0041B4F8`) and, in a second session, block 0x00050005 (from `0x004180D0`); the game then asks `srv:` for `hid:USER` |
| `ptm:u` / `ptm:s` | — |
| `ndm:u` | GetServiceHandle `ndm:u` (`0x00417DD0`, from `0x00416B18`), request `0x00080040` (SuspendScheduler, site `0x0041BB58`, from `0x00416B48`); the game then waits for a VBlank (`0x003101DC`: GSP interrupts 2 and 3, counted by `0x00415B24` and `0x00415B68`), which GSP raises when no thread can run (ROADMAP D9) |
| `y2r:u` | round 135, only on the wake-up from the Home Menu: GetServiceHandle `y2r:u` (through `0x002DB3B8`, from the HOME handler `sub_0031BEBC`), `0x002A0000` (PingProcess, Connected Number 1), `0x002B0000` (DriverInitialize); at the next HOME `0x002C0000` (DriverFinalize) and the session's close (`0x002DB500`). At a Sheikah stone (round 200, the owner's recording 20261204-105437): the movie player opens it (`sub_004934D0`), `0x000D0040` (SetTransferEndInterrupt 1, site `0x004A410C`), `0x000F0000` (GetTransferEndEvent, site `0x004A07DC`; STICKY, y2r keeps it), ClearEvent; it then creates its movie thread (priority 0x34, entry through `0x00447F48`), whose state loop `sub_004946B4` polls its state byte under a lock without a service call (`0x00494BC8`-`0x00494BE4`), which the guest rewrites into a poll yield (docs/guest-process.md section 5, ROADMAP D48, which amends D30). Per conversion (`sub_0049FD00`, from `sub_004983EC`): StopConversion (`0x00270000`), IsBusyConversion (`0x00280000`, never busy: a conversion is done within StartConversion) until 0, ClearEvent, SetInputFormat 1 (`0x00010040`), SetOutputFormat 1 (`0x00030040`), SetRotation 0 (`0x00050040`), SetBlockAlignment 1 (`0x00070040`), SetTransferEndInterrupt 1, SetInputLineWidth 400 (`0x001A0040`), SetInputLines 240 (`0x001C0040`), SetStandardCoefficient 2 (`0x00200040`), SetAlpha 0xFF (`0x00220040`), SetSendingY/U/V (`0x00100102`-`0x00120102`: planes of 400x240 and 200x120 in rows 512 apart), SetReceiving (`0x00180102`: 8 rows of a 512-wide RGB8 texture at a time); the settings are stored and checked (values in their enums, buffers in guest memory), saved in the Y2RCONV record; then StartConversion (`0x00260000`: converted whole before the reply, ITU-R BT.601 limited-range coefficients, B, G, R bytes in Morton-ordered 8x8 tiles, then the transfer-end event signalled; both colour facts are ASSUMPTIONs for the owner's eye); then a wait on the event, which returns at once. The vision runs to its end and the game returns to its Visions menu (host replay to frame 6200, 482 conversions, no STOP) |
| `err:f` (ErrDisp, a port) | only on a fatal error of the game: ConnectToPort `err:f` (site `0x002FA7BC`, from the handler `0x00422E80`, entered from `0x003351B4`), GetProcessId of the current process (site `0x00307950`), request `0x00010800` (Throw, type 0 Generic, site `0x004360B4`); seen in the cutscene-setup sweep (item 153), result `0xE0E046BC` from `0x0042C938` |
| `ndsp` / `dsp::DSP` (audio, risk R4) | requests `0x001100C2`, `0x00150082`, `0x00160000`, `0x00170040`, then `0x000D0082` (WriteProcessPipe, channel 2), `0x00070040` (SetSemaphore 0x4000, twice), `0x001000C0` (ReadPipeIfPossible, twice), `0x000C0040` (Convert, 30 times), `0x001F0000` (GetHeadphoneStatus) seen; the game then asks srv: for `cfg:u`. Later its sound thread (priority 0x18, processor 1) waits for the event every audio frame (`0x002E1C40`, from `0x00489A8C`); without the audio frame the run stopped after the VBlanks woke only the interrupt thread; with it the game runs its main loop (round 055; 60 frames end with `guest: END after 60 frames`). After HOME or SLEEP (round 135): WriteProcessPipe state 3 (sleep; the event once, no audio frames), `0x00020040` RecvDataIsReady and `0x00010040` RecvData of register 0 (1), `0x00150082` with handle 0 (unregister), `0x00120000` UnloadComponent; waking (HOME, round 135), LoadComponent, a new event, GetSemaphoreEventHandle again, state 2. Not explained, and not needed for the sound (review 190): the debug statistics (structure 10, 0x260 bytes) the game copies every frame stay zero (no page names a field, no reader found); the byte `0x005B76DD` picks one of two status areas, so both are written; buffers reach state 3 also without the voice protocol, so a count of state 3 does not measure it; also `0x00130082` (FlushDataCache) and `0x00140082` (InvalidateDCache) |
| `mic:u` / `ir:u` / `cam:u` | — |
| `soc:U` / `ssl:C` | — |
| `cecd:u` / `boss:U` / `news:u` / `ac:u` | — |
| `am:net` / `am:u` (title/save data) | — |
