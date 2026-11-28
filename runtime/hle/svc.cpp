// Service-call dispatch. Every guest `svc N` arrives here with the thread's registers in
// *cpu, whether it came through a rewritten site (entry.s) or the seccomp net (trap.cpp).
// A handler reads its arguments from cpu->r[] and writes its results back into cpu->r[];
// every register it does not write returns to the game unchanged.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "ipc.h"
#include "svc_handlers.h"
#include "threads.h"

void hle_init() {
  // The configuration page and the shared page are writable while this runs.
  // Configuration memory +0x40, APPMEMALLOC: the total memory the application may allocate
  // (docs/reference/Configuration Memory - 3dbrew.html). 64 MiB is the size of the application
  // region on a retail original 3DS (docs/reference/Memory layout - 3dbrew.html, the
  // APPMEMTYPE table, type 0). That the game reads this word and sizes its heap from it is
  // measured.
  *reinterpret_cast<uint32_t*>(kConfigPage + 0x40) = 0x04000000;
  // Shared page DATETIME_0 at +0x20 (docs/reference/Configuration Memory - 3dbrew.html): u64
  // milliseconds since 1900-01-01, u64 system tick at which that was written, u32 0x0FFB0FF0 (the
  // page: "set by PTM"), three u32 zero. The selector at +0 (bit 0) stays 0, so the game reads this
  // slot. The game's reader (sub_004538b8, 0x0045399C-0x004539F0) takes a GetSystemTick count now,
  // subtracts the tick field and scales the difference by 1000 / the u32 at +0x10, so a value
  // written once against the virtual clock (A79; tick 0 at process start, A46) keeps the date right
  // as the clock moves: no later update is needed. The start date is a choice (ledger A214).
  constexpr uint64_t kDaysTo2026 = 126ull * 365 + 31;  // 1900-01-01 to 2026-01-01; 31 leap years
  volatile uint32_t* dt = reinterpret_cast<volatile uint32_t*>(kSharedPage + 0x20);
  const uint64_t ms = kDaysTo2026 * 86400000ull;
  dt[0] = uint32_t(ms);
  dt[1] = uint32_t(ms >> 32);
  dt[2] = 0;  // tick at update: the virtual clock's start
  dt[3] = 0;
  dt[4] = 0x0FFB0FF0;  // 268,111,856: the tick rate (A46), the divisor the reader uses
  gsp_vram_map();
  threads_init();
}

void hle_stop(const char* format, ...) {
  va_list args;
  va_start(args, format);
  fputs("guest: STOP ", stderr);
  vfprintf(stderr, format, args);
  fputc('\n', stderr);
  va_end(args);
  capture_exit_code(3);
  exit(3);
}

// Reached from entry.s (guest_return_trap) when a guest thread, the main thread included,
// returns from its entry function instead of calling ExitThread. The reference gives a new
// thread only sp and r0 (docs/reference/Multi-threading - 3dbrew.html, CreateThread), so
// where such a return goes on a 3DS is unknown: stop (docs/overnight/024-thread-return.md).
extern "C" [[noreturn]] void guest_thread_returned(uint32_t entry) {
  hle_stop("guest thread returned from its entry 0x%08x", unsigned(entry));
}

// svc 0x03 ExitProcess: no arguments, does not return (3dbrew "SVC").
void svc_exit_process(GuestCpu*) {
  fprintf(stderr, "guest: EXIT ExitProcess\n");
  capture_exit_code(0);
  exit(0);
}

// svc 0x3D OutputDebugString(const char* text, s32 length): no result (3dbrew "SVC").
// The pointer comes from the game, so it is range-checked before it is read.
void svc_output_debug_string(GuestCpu* cpu) {
  const uint32_t text = cpu->r[0], length = cpu->r[1];
  if (length > 4096 || !guest_range_ok(text, length)) {
    fprintf(stderr, "guest: OutputDebugString with a bad range 0x%08x+0x%x\n", unsigned(text),
            unsigned(length));
    return;
  }
  fprintf(stderr, "debug: %.*s\n", int(length), reinterpret_cast<const char*>(text));
}

// svc 0x28 GetSystemTick. In: nothing. Out: r0 ticks low, r1 ticks high, no result code.
// "the total CPU ticks elapsed since the CPU was powered-on" (docs/reference/SVC - 3dbrew.html);
// the counter runs at the ARM11 clock, 268,111,856 Hz on an original 3DS
// (docs/reference/Hardware - 3dbrew.html, ARM11 and "svcGetSystemTick uses a tick counter
// running at 268MHz"). The count is virtual, not host time, so that runs are the same
// (ledger A79): it starts at 0 and every service call adds a fixed step (A80), this one's
// before it is read; threads.cpp keeps it.
void svc_get_system_tick(GuestCpu* cpu) {
  const uint64_t ticks = threads_system_tick();
  cpu->r[0] = uint32_t(ticks);
  cpu->r[1] = uint32_t(ticks >> 32);
}

namespace {
struct Entry {
  const char* name;
  void (*handler)(GuestCpu*);
};
const Entry kSvc[0x80] = {
#define SVC(number, name, fn) [number] = {#name, fn},
#define SVC_TODO(number, name) [number] = {#name, nullptr},
#include "svc_list.inc"
#undef SVC
#undef SVC_TODO
};

// Round 121: on the RG DS the line written per call (line-buffered stderr: one write() each, to
// the app's guest.log) took 1.6 ms of every guest frame and 25 ms of a scene load's 100 ms frame
// (docs/perf.md); the guest's late frames are underruns. With --boundary the lines are kept in
// a ring instead and written at exit, the last kSvcKept of them, in the same format: what a
// stop's diagnosis reads. Host runs, which every test greps, print each line as before.
// The ring needs no lock: exactly one guest thread runs, and makes service calls, at a time
// (threads.cpp), and the exit that writes it is that thread's.
constexpr uint32_t kSvcKept = 64;
struct SvcCall {
  uint32_t svc, r[5], lr, site;
};
SvcCall g_svc_kept[kSvcKept];
uint64_t g_svc_calls = 0;
bool g_svc_in_memory = false;

void svc_line(const SvcCall& c) {
  const char* name = c.svc < 0x80 && kSvc[c.svc].name ? kSvc[c.svc].name : "unknown";
  fprintf(stderr, "svc 0x%02x %s r0=%08x r1=%08x r2=%08x r3=%08x r4=%08x lr=%08x site=%08x\n",
          unsigned(c.svc), name, unsigned(c.r[0]), unsigned(c.r[1]), unsigned(c.r[2]),
          unsigned(c.r[3]), unsigned(c.r[4]), unsigned(c.lr), unsigned(c.site));
}

void svc_kept_write() {
  const uint64_t n = g_svc_calls < kSvcKept ? g_svc_calls : kSvcKept;
  fprintf(stderr, "svc: the last %llu of %llu calls (kept in memory with --boundary):\n",
          (unsigned long long)n, (unsigned long long)g_svc_calls);
  for (uint64_t k = g_svc_calls - n; k < g_svc_calls; ++k) svc_line(g_svc_kept[k % kSvcKept]);
}
}  // namespace

void svc_trace_in_memory() {
  if (g_svc_in_memory) return;
  g_svc_in_memory = true;
  atexit(svc_kept_write);
}

extern "C" void svc_dispatch(GuestCpu* cpu) {
  const Entry& e = kSvc[cpu->svc & 0x7Fu];
  const char* name = (cpu->svc < 0x80 && e.name) ? e.name : "unknown";
  const SvcCall call = {cpu->svc, {cpu->r[0], cpu->r[1], cpu->r[2], cpu->r[3], cpu->r[4]},
                        cpu->lr, cpu->svc_site};
  if (g_svc_in_memory) g_svc_kept[g_svc_calls++ % kSvcKept] = call;
  else svc_line(call);
  if (cpu->svc >= 0x80 || e.handler == nullptr) {
    // Stop instead of guessing a return value: a wrong answer here surfaces thousands of
    // instructions later as a crash nobody can trace back.
    hle_stop("unimplemented svc 0x%02x %s at site 0x%08x", unsigned(cpu->svc), name,
             unsigned(cpu->svc_site));
  }
  threads_clock_step();   // every call moves the virtual clock and wakes due sleepers (A80)
  e.handler(cpu);
  threads_preempt();   // a higher-priority thread made ready by this call runs first
}
