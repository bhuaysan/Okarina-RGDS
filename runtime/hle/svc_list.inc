// The 3DS kernel's service calls, by number (3dbrew "SVC").
//
//   SVC(number, Name, handler)   implemented: `void handler(GuestCpu* cpu)` exists
//   SVC_TODO(number, Name)       known name, no handler yet: the process stops and says so
//
// To implement one: change its line from SVC_TODO to SVC, write the handler in a .cpp file
// in this directory, add that file to tools/build-guest.sh, and end the SVC line with its
// status, `// <stubbed|partial|done>: <limits in one line>` (ROADMAP D28; tools/hle-status.py
// prints the table, tests/docs checks it). This file is not a header on purpose, so adding a
// handler changes no public interface.
//
// The names below were written from memory of the 3dbrew table. Before a handler relies on
// an argument order, confirm it against the saved page in docs/reference/ (docs/guest-process.md).
SVC(0x01, ControlMemory, svc_control_memory)  // partial: commit and free, heap and linear; other actions stop
SVC_TODO(0x02, QueryMemory)
SVC(0x03, ExitProcess, svc_exit_process)  // done
SVC_TODO(0x04, GetProcessAffinityMask)
SVC_TODO(0x05, SetProcessAffinityMask)
SVC_TODO(0x06, GetProcessIdealProcessor)
SVC_TODO(0x07, SetProcessIdealProcessor)
SVC(0x08, CreateThread, svc_create_thread)  // partial: processor -2, 0 and 1, priorities 0x18-0x3F, at most 16 threads (A62, A139); a stack top in read-only memory stops
SVC(0x09, ExitThread, svc_exit_thread)  // partial: a thread that holds a mutex stops; its object goes with the last handle
SVC(0x0A, SleepThread, svc_sleep_thread)  // partial: on the virtual clock (A79, A80); a time of 0 or less yields, from memory (A41)
SVC_TODO(0x0B, GetThreadPriority)
SVC_TODO(0x0C, SetThreadPriority)
SVC_TODO(0x0D, GetThreadAffinityMask)
SVC_TODO(0x0E, SetThreadAffinityMask)
SVC_TODO(0x0F, GetThreadIdealProcessor)
SVC_TODO(0x10, SetThreadIdealProcessor)
SVC_TODO(0x11, GetCurrentProcessorNumber)
SVC_TODO(0x12, Run)
SVC_TODO(0x13, CreateMutex)
SVC(0x14, ReleaseMutex, svc_release_mutex)  // partial: one lock of the caller's; the last wakes a waiter (A45); a mutex not held stops
SVC_TODO(0x15, CreateSemaphore)
SVC_TODO(0x16, ReleaseSemaphore)
SVC(0x17, CreateEvent, svc_create_event)  // partial: ONESHOT and STICKY; PULSE stops (unknown for events per 3dbrew; the game never asks)
SVC(0x18, SignalEvent, svc_signal_event)  // done
SVC(0x19, ClearEvent, svc_clear_event)  // done
SVC_TODO(0x1A, CreateTimer)
SVC_TODO(0x1B, SetTimer)
SVC_TODO(0x1C, CancelTimer)
SVC_TODO(0x1D, ClearTimer)
SVC_TODO(0x1E, CreateMemoryBlock)
SVC(0x1F, MapMemoryBlock, svc_map_memory_block)  // partial: only a block gsp::Gpu or hid:USER handed out, once, page-aligned in 0x10000000-0x14000000 (A53, A66)
SVC_TODO(0x20, UnmapMemoryBlock)
SVC(0x21, CreateAddressArbiter, svc_create_address_arbiter)  // done
SVC(0x22, ArbitrateAddress, svc_arbitrate_address)  // partial: types 0, 1 and 2 (A49); the timeout types and an address outside guest memory stop
SVC(0x23, CloseHandle, svc_close_handle)  // partial: closing the last handle of a thread that has not exited stops
SVC_TODO(0x24, WaitSynchronization1)  // stays a stop: the game never issues it (no svc 0x24 in code.elf; its waits use 0x25), and no saved page gives its registers
SVC(0x25, WaitSynchronizationN, svc_wait_synchronization_n)  // partial: events, threads, semaphores, mutexes (A45), the current-thread alias, any-of, timeouts on the virtual clock (D30)
SVC_TODO(0x26, SignalAndWait)
SVC(0x27, DuplicateHandle, svc_duplicate_handle)  // partial: any open handle and the current thread; the current process stops
SVC(0x28, GetSystemTick, svc_get_system_tick)  // done: the virtual clock, never host time (A46, A79, A80)
SVC_TODO(0x29, GetHandleInfo)
SVC_TODO(0x2A, GetSystemInfo)
SVC_TODO(0x2B, GetProcessInfo)
SVC_TODO(0x2C, GetThreadInfo)
SVC(0x2D, ConnectToPort, svc_connect_to_port)  // partial: only the ports srv: and err:f
SVC_TODO(0x2E, SendSyncRequest1)
SVC_TODO(0x2F, SendSyncRequest2)
SVC_TODO(0x30, SendSyncRequest3)
SVC_TODO(0x31, SendSyncRequest4)
SVC(0x32, SendSyncRequest, svc_send_sync_request)  // partial: sessions of the services srv: hands out, of the port err:f and of the files fs:USER opens
SVC_TODO(0x33, OpenProcess)
SVC_TODO(0x34, OpenThread)
SVC(0x35, GetProcessId, svc_get_process_id)  // partial: the current process only; its ID a constant only err:f's report carries
SVC_TODO(0x36, GetProcessIdOfThread)
SVC_TODO(0x37, GetThreadId)
SVC(0x38, GetResourceLimit, svc_get_resource_limit)  // partial: the committed-memory name (1) of the current process only
SVC_TODO(0x39, GetResourceLimitLimitValues)
SVC(0x3A, GetResourceLimitCurrentValues, svc_get_resource_limit_current_values)  // partial: the committed-memory name (1) of the current process only
SVC_TODO(0x3B, GetThreadContext)
SVC_TODO(0x3C, Break)
SVC(0x3D, OutputDebugString, svc_output_debug_string)  // done
