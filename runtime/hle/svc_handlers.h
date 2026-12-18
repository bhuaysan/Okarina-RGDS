// Declarations of every service-call handler, so that svc.cpp can build its table from
// svc_list.inc and a handler can live in any .cpp file of this directory.
// This header is internal to runtime/hle: add a line here whenever you add a handler.
#ifndef RUNTIME_HLE_SVC_HANDLERS_H
#define RUNTIME_HLE_SVC_HANDLERS_H

#include "../guest/guest.h"

// A handler stops the process with this when the game asks for something that has no
// implementation: an unknown operation, an unknown service, a full table. It prints
//   guest: STOP <what>
// and exits with code 3. Never return a made-up success instead.
[[noreturn]] void hle_stop(const char* format, ...) __attribute__((format(printf, 1, 2)));

// Round 121: with --boundary (the app), the per-call "svc ..." lines are kept in memory, the last
// kSvcKept of them, and written when the process exits (svc.cpp). False until main() asks.
// Round 124: also written when a catchable fatal signal ends the process; main() calls this
// before --capture/--boundary install the write tracking, which chains to it (svc.cpp).
void svc_trace_in_memory();
// Round 239 (item 134): a data abort (SIGSEGV or SIGBUS sent by the kernel for a fault) ends
// with a named line first, `guest: STOP data abort at pc ...` (svc.cpp on_fatal), then the signal
// ends the process as before (exit 139 or 135). main() calls this before svc_trace_in_memory and
// before --capture/--boundary install the write tracking, which chains to it.
void fault_stop_install();
// Writes the kept lines now (once; nothing without --boundary): for a path that ends the
// process with _exit, where the atexit handler does not run.
void svc_kept_flush();
// Item 91 (ROADMAP D29, spike S16): --svc-trace <file> writes every call to <file> in the format
// of tools/azahar-svctrace.py, with the thread and, at SendSyncRequest, the first four words of
// the request and of the reply, for tools/trace-diff.py. False if the file cannot be made.
bool svc_trace_file_set(const char* path);

// The poll yield (threads_poll_yield): not a 3DS service call. The loader's stub for a patched spin
// loop (runtime/guest/main.cpp poll_patch) enters svc_common with this number, which no `svc`
// instruction can carry (they are 0x00-0xFF; patch.cpp rewrites those below 0x80).
constexpr uint32_t kSvcPollYield = 0x100;
// The calls of the picture in between (interp.h), from the stubs of runtime/guest/main.cpp interp_patch.
enum : uint32_t {
  kSvcInterpBegin = 0x101,
  kSvcInterpSort,
  kSvcInterpCamera,
  kSvcInterpUpdates,
  kSvcInterpScene,
  kSvcInterpBottom,
  kSvcInterpEnd,
  kSvcBoots,   // the boots on the d-pad (boots.h), from main.cpp boots_patch's stub
  kSvcStubLast = kSvcBoots,
};

void svc_exit_process(GuestCpu* cpu);          // 0x03, svc.cpp
void svc_output_debug_string(GuestCpu* cpu);   // 0x3D, svc.cpp
void svc_get_system_tick(GuestCpu* cpu);        // 0x28, svc.cpp
void svc_create_address_arbiter(GuestCpu* cpu);  // 0x21, svc_handles.cpp
void svc_arbitrate_address(GuestCpu* cpu);      // 0x22, svc_handles.cpp
void svc_close_handle(GuestCpu* cpu);           // 0x23, svc_handles.cpp
void svc_duplicate_handle(GuestCpu* cpu);        // 0x27, svc_handles.cpp
void svc_get_process_id(GuestCpu* cpu);         // 0x35, svc_reslimit.cpp
void svc_get_resource_limit(GuestCpu* cpu);     // 0x38, svc_reslimit.cpp
void svc_get_resource_limit_current_values(GuestCpu* cpu);  // 0x3A, svc_reslimit.cpp
void svc_control_memory(GuestCpu* cpu);         // 0x01, svc_memory.cpp
void svc_map_memory_block(GuestCpu* cpu);       // 0x1F, svc_memory.cpp
void svc_connect_to_port(GuestCpu* cpu);         // 0x2D, svc_ipc.cpp
void svc_send_sync_request(GuestCpu* cpu);      // 0x32, svc_ipc.cpp
void svc_create_thread(GuestCpu* cpu);          // 0x08, threads.cpp
void svc_exit_thread(GuestCpu* cpu);            // 0x09, threads.cpp
void svc_sleep_thread(GuestCpu* cpu);           // 0x0A, threads.cpp
void svc_release_mutex(GuestCpu* cpu);          // 0x14, svc_sync.cpp
void svc_create_event(GuestCpu* cpu);           // 0x17, svc_sync.cpp
void svc_signal_event(GuestCpu* cpu);           // 0x18, svc_sync.cpp
void svc_clear_event(GuestCpu* cpu);            // 0x19, svc_sync.cpp
void svc_wait_synchronization_n(GuestCpu* cpu);  // 0x25, svc_sync.cpp

#endif  // RUNTIME_HLE_SVC_HANDLERS_H
