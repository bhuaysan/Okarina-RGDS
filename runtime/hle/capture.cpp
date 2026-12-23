// --capture DIR: a recording of what the game hands to the GPU, frame by frame, for pica-replay
// (D13) and, one frame at a time, for the boundary's frame slots (D17). The format is
// docs/pica-capture.md; docs/overnight/058-a-capture.md is the card. Without --capture and
// --boundary every function here returns at once and nothing else in the process changes.
//
// What the GPU can read is VRAM and the linear heap. VRAM is written only by RequestDMA (ledger
// A76, A77), so its records rebuild it from zeros. The bytes of every range the game flushes from
// the CPU's data cache are recorded at the flush: FlushDataCache "calls svcFlushProcessDataCache
// with the specified KProcess handle, address, and size" (GSPGPU_FlushDataCache),
// FlushCacheRegions "calls svcFlushProcessDataCache for each buffer" (GSP Shared Memory). The
// game also rewrites linear-heap buffers its draws read without flushing them (A91
// invalidated), so before every GX command that reads memory the linear-heap bytes that changed
// since they were last recorded are recorded too, found by comparing the heap with a copy of
// what the recording holds (ledger A111). Only the pages written since their last
// compare are compared (write tracking, below). Nothing here decodes a PICA200 register.
//
// --boundary PATH (D17): each frame record, as it ends, is also published
// into the frame queue of the boundary file the app created (runtime/shared/boundary.h); the
// record is built by the same code whether it goes to capture.bin, to a slot, or to both. While
// the ring is full the guest waits for the app (back-pressure, S11). The app asking to stop ends
// the run with "guest: END the app asked to stop after <n> frames" (exit 5); the app found gone
// at a wait's timeout (its lock released) ends it with "guest: END the app is gone after <n>
// frames" (exit 6); a frame larger than a slot stops by name (exit 3). Every end of the process
// is written to the control page (run_state, exit_code).
//
// D24: When the app said it reads the boundary's audio ring
// (audio_consumer), each audio frame the DSP's mixer makes is written there too, the guest
// waiting at that idle while the app has the high-water mark's frames unread (boundary.h,
// "Audio"); the app's stop request and the app found gone end the run there as at the frame
// queue, a broken ring stops by name. Without --boundary, or without a consumer, nothing waits.
#if defined(BOSS_GAME) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../guest/guest.h"
#include "../shared/boundary.h"
#include "interp.h"
#include "ipc.h"
#include "svc_handlers.h"

namespace {

// docs/pica-capture.md: the two files, their headers and the record types.
constexpr uint32_t kVersion = 1;
constexpr uint32_t kFrameMagic = 0x4D415246;   // "FRAM"
constexpr uint32_t kRecordGx = 1, kRecordList = 2, kRecordMemory = 3, kRecordFbInfo = 4;
constexpr uint32_t kFbInfoBytes = 0x80;   // client 0's top (+0x200) and bottom (+0x240) blocks

FILE* g_data = nullptr;    // DIR/capture.bin
FILE* g_index = nullptr;   // DIR/index.bin
boundary::Map g_boundary;  // --boundary: the mapped file, while frames go there
bool g_on = false;         // either is open: frame records are built
bool g_exiting = false;    // at_exit is running: a publish must not call exit() again
bool g_frame_ended = false;  // the boundary ended the run after the last frame was ended
int g_exit_code = -1;      // the code the process exits with, once capture_exit_code() named it
uint64_t g_offset = 0;     // where the next frame record starts in capture.bin
uint32_t g_frame = 0;      // the frame being recorded: VBlank pairs raised before it
uint8_t* g_buf = nullptr;  // the frame record being built: header, then its records
uint32_t g_used = 0, g_size = 0, g_records = 0;

// --measure N: the guest's own frame time split into stages, as a mean per frame
// over each N frames, on one line "guest: MEASURE ..." (stderr). Off (0) by default: the times
// differ run to run and every other line of the log must not. The stages (ns, summed over the
// window): the compare of the linear heap with what the recording holds (record_changes without
// the copies it makes), the copies into the frame record (lists, memory ranges, framebuffer
// info), the writes of capture.bin, the wait for a free slot of the ring (including
// the audio ring's wait and copy: the audio frames' time inside the frame) and the copy into it.
// The rest of the frame's wall time is the game's code and every other service call.
// Two parts of that rest are named on the line's end, "in the game":
// the DSP's audio frames (ipc_dsp.cpp dsp_audio_frame: the voices, the mixer, --audio-out; without
// the audio ring's wait inside it, which is the wait stage's), as ms per frame, and the write
// tracking's fault handler (on_sigsegv), as the faults it let through and their time in us, both
// summed over the block ("over the block": the per-frame "write faults" before is their mean). Both stay inside the game's figure: it is the frame's time less the stages above.
uint32_t g_measure = 0;       // N, 0 while off
uint64_t g_measure_at = 0;    // when the window began (0: at the next frame boundary)
uint32_t g_measure_from = 0;  // its first frame
enum Stage { kCompare, kCopy, kFile, kWait, kSlot, kStages };
uint64_t g_stage[kStages] = {};
uint64_t g_pages = 0, g_commands = 0, g_bytes = 0, g_faults = 0;   // summed over the window (faults: at its start)
uint64_t g_dsp_ns = 0;                 // the audio frames' time in the window
uint64_t g_dsp_t0 = 0, g_dsp_wait0 = 0;  // the audio frame running: its start, the wait stage then
uint64_t g_fault_ns_from = 0;          // g_fault_ns at the window's start

uint64_t now_ns() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
}
uint64_t stage_start() { return g_measure != 0 ? now_ns() : 0; }
// Adds the time since t0 to a stage while --measure is on; returns now (0 while off).
uint64_t stage_add(Stage s, uint64_t t0) {
  if (g_measure == 0) return 0;
  const uint64_t t = now_ns();
  g_stage[s] += t - t0;
  return t;
}

// The linear heap as a replay of the recording has it so far: zeros at the start, like the heap
// (fresh anonymous memory, svc_memory.cpp), and every MEMORY record inside the heap is copied
// here too. g_shadow[i] is the byte at kLinear + i; g_shadow_size grows with the heap.
constexpr uint32_t kLinear = 0x14000000, kLinearEnd = 0x1C000000;   // Memory layout
// The heap is compared page by page (memcmp of a page whose bytes are all recorded is the fast
// path), and a changed page block by block: a run of changed 32-byte blocks is one record. A
// record costs 16 bytes of header, so a block of 32 keeps the overhead of a lone changed block at
// a third, where a whole page would record 4 KiB for the game's 60-byte vertex buffers.
constexpr uint32_t kPage = 0x1000, kBlock = 32;
uint8_t* g_shadow = nullptr;
uint32_t g_shadow_size = 0;

// Write tracking: which pages of the linear heap may differ from the
// shadow, so that a compare reads those pages only, not the whole heap before every GX command
// (49 of 50 s of a host run, docs/pica-capture.md "Size"; most of the guest's frame time on the
// RG DS). A page that a compare left equal to the shadow is made read-only
// (mprotect, docs/reference/mprotect(2) - Linux man-pages 6.13.txt); the first write to it
// raises SIGSEGV, and the handler makes it writable again and marks it dirty: only dirty pages
// are compared at the next command, and every other page still equals the shadow. Invariant,
// for each page below g_seen_end: guarded (read-only, equal to the shadow), or dirty (compared at
// the next command; a read-only commit stays dirty), or freed (not guest memory; never compared
// again, as the full compare skipped it: a freed linear range is never committed again, since
// svc_memory.cpp hands linear memory out upwards). Writes that do not fault: the kernel's own,
// into a system call's buffer (EFAULT, docs/reference/read(2) - Linux man-pages 6.13.txt); the
// one such call into guest memory is FSFile Read's pread, which calls
// capture_will_write first (ledger A217). The fault-ahead and the bridged re-guard (below) keep
// this invariant: a page unguarded ahead of a fault is dirty, a freed or not-writable page is never unguarded, and a
// bridged re-guard never makes a dirty or a freed page read-only. Soft-dirty bits and
// userfaultfd's write protection were the other candidates; neither works on the RG DS's kernel.
// That the store runs again after the handler returns is ledger A216.
constexpr uint32_t kPages = (kLinearEnd - kLinear) / kPage;
uint32_t g_dirty[kPages / 32];     // bit i: page i may differ from the shadow (compare it)
uint32_t g_guarded[kPages / 32];   // bit i: page i is read-only here and equals the shadow
uint32_t g_seen_end = kLinear;     // the pages below were handed to the tracking, dirty at first
struct sigaction g_old_segv;       // the action before ours, for a fault that is not ours
volatile uint32_t g_fault_count = 0;   // tracked writes let through (--measure)
// The handler's time for those writes, with --measure (ns). Written by the handler
// only, read by measure_frame(); one guest thread runs at a time and the handler runs on it, so
// the two never overlap (a 64-bit store is two on this CPU).
volatile uint64_t g_fault_ns = 0;

// Lever 2: With --measure the shape of the faults and of the
// re-guard, summed over the run; all of it is touched only while g_measure != 0 (no clock for it
// in the handler, one load and a branch otherwise). A "frame" is the span between two
// capture_frame calls. g_seen_now bit i: page i faulted in this frame; g_seen_prev: in the last.
struct FaultShape {
  uint64_t distinct = 0;     // first fault of a page in a frame
  uint64_t refault = 0;      // a fault on a page that already faulted in the same frame
  uint64_t hot = 0;          // distinct pages that had also faulted in the previous frame
  uint64_t adjacent = 0;     // distinct pages whose neighbour page had faulted in the frame
  uint64_t guards = 0;       // re-guard mprotect calls (guard())
  uint64_t guard_pages = 0;  // the pages they covered
  uint64_t guard_multi = 0;  // calls that covered a run of more than one page
  uint64_t guard_bridge = 0; // calls starting within kBridge pages after the compare's previous call
                             // over pages that are all guarded: one call could have covered both
  uint64_t guard_ns = 0;     // their time (the mprotect only)
};
FaultShape g_shape, g_shape_from;   // g_shape_from: at the window's start
uint32_t g_seen_now[kPages / 32], g_seen_prev[kPages / 32];
uint32_t g_guard_last_to = 0;   // the page after the previous guard() call of this compare, 0: none
constexpr uint32_t kBridge = 8;

bool bit(const uint32_t* set, uint32_t i) { return ((set[i >> 5] >> (i & 31)) & 1u) != 0; }
void bit_set(uint32_t* set, uint32_t i) { set[i >> 5] |= 1u << (i & 31); }
void bit_clear(uint32_t* set, uint32_t i) { set[i >> 5] &= ~(1u << (i & 31)); }

// The fault path made cheaper, the records unchanged. Measured on p5-scene2 on the RG DS
// (docs/perf.md, the write-fault path row): 64.6 faults a VBlank, 37.2 of the pages next to one faulted before in the frame; a fault's round trip costs
// 17.4-30.6 us, a 4 KiB compare 1.75-3.9 us, and an mprotect about the same for 1 page or 8.
// (a) Fault ahead: the handler unguards the faulting page and up to kAhead pages after it in the
//     same mprotect call, each guarded and writable guest memory (the run stops at the first that
//     is not), and marks them all dirty: a page unguarded ahead is compared at the next command
//     like a written one, and one the game did not write compares equal and makes no record.
// (b) Bridged re-guard: the compare's guard() call covers a gap of at most kBridgeMax pages
//     between two runs when every page of the gap is guarded, not dirty and writable guest
//     memory: mprotect(PROT_READ) of a page that is already read-only changes nothing for it, so
//     one call replaces two. A freed page (PROT_NONE, svc_memory.cpp) keeps a stale guard bit,
//     hence the writable check: a bridge never makes a freed or a dirty page read-only.
// Both keep the invariant of the write tracking (below): every page below g_seen_end is guarded,
// dirty or freed.
// ASSUMPTION: the game fills linear-heap buffers upwards, so the pages after a faulting one are
// written soon after; flips if the faults a VBlank do not fall with the fault-ahead. A host run of
// p5-scene2's input (6731 frames, --capture): of the pages whose neighbour faulted earlier in the
// frame, 216803 had the one below, 36453 the one above (upwards, hence no downward run); faults a
// VBlank 64.6 without it, with K = 2/4/8/16: 33.2/25.8/19.4/14.7, pages compared 92/113/
// 147/208 (65 without). At the RG DS's costs (a fault 17.4-30.6 us, a compare 1.75-3.9 us) K = 8
// saves the most: 45 faults less for 82 compares more; K = 16 saves 5 faults more for 61 compares.
constexpr uint32_t kAhead = 8;
#ifdef BOSS_GAME
uint32_t g_ahead = kAhead;
bool g_history, g_list_ahead;
// Last record covering this page, from either memory ranges or lists.
// A hint only: ahead_run still checks each candidate before unguarding it.
volatile uint32_t g_recent[kPages], g_epoch;
#endif
constexpr uint32_t kBridgeMax = kBridge;   // mprotect of 8 pages costs as much as of 1 (same row)

// Pages [i, i + n) (all guarded) become writable and dirty in one call; false if mprotect refused.
bool unguard_run(uint32_t i, uint32_t n) {
  const uint32_t page = kLinear + i * kPage;
  if (mprotect(reinterpret_cast<void*>(page), n * kPage, PROT_READ | PROT_WRITE) != 0) return false;
  for (uint32_t k = i; k < i + n; ++k) {
    bit_clear(g_guarded, k);
    bit_set(g_dirty, k);
  }
  return true;
}
// A guarded page becomes writable and dirty; false if mprotect refused.
bool unguard(uint32_t i) { return unguard_run(i, 1); }

// (a): the number of pages to unguard for a fault on guarded page i, 1 + those after it that are
// guarded and writable guest memory, at most kAhead of them in the player.
uint32_t ahead_run(uint32_t i) {
  uint32_t n = 1;
#ifdef BOSS_GAME
  const uint32_t limit = g_ahead;
#else
  constexpr uint32_t limit = kAhead;
#endif
  while (n <= limit && i + n < kPages && bit(g_guarded, i + n)) {
#ifdef BOSS_GAME
    // ASSUMPTION: recent consecutive writes predict the next bulk
    // update. Test faults and compare time together on the late state.
    if ((g_history || (g_list_ahead && n > kAhead)) && g_epoch - g_recent[i + n] > 4)
      break;
#endif
    if (!guest_range_writable(kLinear + (i + n) * kPage, kPage)) break;
    ++n;
  }
  return n;
}

// SIGSEGV: a write to a guarded page is let through once (the instruction runs again when the
// handler returns, sigaction(2)); every other fault goes to the action that was there before,
// by restoring it and returning: the instruction faults again under it, so a write to memory the
// game may only read (VRAM, HID's block, a freed page) still ends the process as without
// --capture (exit 139). A page the game freed is no longer writable guest memory: its stale
// guard bit does not let a write through. Runs on the thread's signal stack (SA_ONSTACK; each
// guest thread has one, trap.cpp, threads.cpp); only one guest thread runs at a time.
// With --measure the handler times itself, from its start to the page let through.
// clock_gettime is async-signal-safe (`docs/reference/signal-safety(7) - Linux man-pages
// 6.13.txt`, the list), and errno is saved and restored around it as that page asks. Without
// --measure the cost is one load of g_measure and a branch, twice per fault; no clock is read.
// The FPSCR and d0-d15 the store faulted with come back from the signal frame at sigreturn
// (tests/guest/f_measure_fault.c checks them around a fault with --measure on).
void on_sigsegv(int, siginfo_t* info, void*) {
  const int saved = errno;
  const uint64_t t0 = g_measure != 0 ? now_ns() : 0;
  const uint32_t addr = uint32_t(reinterpret_cast<uintptr_t>(info->si_addr));
  // A signal that was sent (kill, tgkill: si_code <= 0) is no fault of ours, whatever si_addr
  // holds: hand it on below, raised again under the old action, not run as a tracked write.
  const bool sent = info->si_code <= 0;
  if (!sent && addr >= kLinear && addr < kLinearEnd) {
    const uint32_t i = (addr - kLinear) / kPage;
    if (bit(g_guarded, i) && guest_range_writable(kLinear + i * kPage, kPage) &&
        unguard_run(i, ahead_run(i))) {
      g_fault_count = g_fault_count + 1;
      if (t0 != 0) {
        if (bit(g_seen_now, i)) {
          ++g_shape.refault;
        } else {
          bit_set(g_seen_now, i);
          ++g_shape.distinct;
          if (bit(g_seen_prev, i)) ++g_shape.hot;
          if ((i > 0 && bit(g_seen_now, i - 1)) || (i + 1 < kPages && bit(g_seen_now, i + 1)))
            ++g_shape.adjacent;
        }
        g_fault_ns = g_fault_ns + (now_ns() - t0);
      }
      errno = saved;
      return;
    }
  }
  sigaction(SIGSEGV, &g_old_segv, nullptr);
  // A sent signal does not fault again on return: raise it under the restored action (pending
  // while this handler runs, delivered at its return). raise is async-signal-safe.
  if (sent) raise(SIGSEGV);
  errno = saved;
}

void tracking_start() {
  struct sigaction sa{};
  sa.sa_sigaction = on_sigsegv;
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigemptyset(&sa.sa_mask);
  if (sigaction(SIGSEGV, &sa, &g_old_segv) != 0) {
    fprintf(stderr, "guest: FAIL capture: cannot install the write tracking\n");
    svc_kept_flush();   // _exit runs no atexit handler: --boundary's kept svc lines now (svc.cpp)
    _exit(2);
  }
}

[[noreturn]] void fail(const char* what) {
  // _exit: this also runs from the atexit handler, where exit() must not be called again.
  fprintf(stderr, "guest: FAIL capture: %s\n", what);
  svc_kept_flush();   // as in tracking_start
  _exit(2);
}

#ifdef BOSS_GAME
bool g_inplace = false, g_vector = false, g_proof = false, g_quad = false;
// Only for the forced-pose image check. Hash the entire streams before
// publication, including bytes the renderer might never read.
struct StreamCheck {
  uint64_t hash = 14695981039346656037ull;
  unsigned count = 0;
  void add(const void* data, uint32_t size) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (uint32_t i = 0; i < size; ++i) hash = (hash ^ p[i]) * 1099511628211ull;
    ++count;
  }
};
StreamCheck g_frames_check, g_audio_check;

// Sample the lead-in, slowdown and recovery of the recorded encounter.
// Defer I/O until playback ends so DSP writes cannot block on the log.
struct FlowEvent {
  uint64_t ns;
  uint32_t frame, backlog, written, unread;
  char kind;
};
// Read the process clock because the scheduler can hand work to a
// different guest thread between publication and the next DSP frame.
struct Span {
  uint64_t wall, cpu, compare, pages;
  uint32_t frame, faults, guards;
  char kind;
};
Span g_spans[4096];
unsigned g_span_count, g_guards;
bool g_span_trace, g_span_open;
uint64_t g_compare;
void span(char kind) {
  if (!g_span_trace) return;
  if (kind == 'P') {
    if (g_frame < 15400 || g_frame >= 16300) return;
    if (g_span_open) fail("STOP publication without intervening DSP write");
    g_span_open = true;
  }
  if (!g_span_open) return;
  if (g_span_count == sizeof g_spans / sizeof *g_spans) fail("STOP span trace full");
  timespec t;
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t)) fail("STOP span process clock");
  g_spans[g_span_count++] = {boundary::BossWait::now(), uint64_t(t.tv_sec) * 1000000000 + t.tv_nsec,
                             g_compare, g_pages, g_frame, g_fault_count, g_guards, kind};
  if (kind == 'D') g_span_open = false;
}

FlowEvent g_flow[8192];
unsigned g_events;
bool g_trace_flow;
void flow(char kind) {
  if (!g_trace_flow || g_frame < 15400 || g_frame >= 16300) return;
  if (g_events == sizeof g_flow / sizeof *g_flow) fail("STOP flow trace full");
  auto& c = *g_boundary.control;
  const auto written = boundary::load(c.audio_written);
  g_flow[g_events++] = {boundary::BossWait::now(), g_frame, capture_backlog(),
                         written, written - boundary::load(c.audio_read), kind};
}

#if defined(__ARM_NEON)
// Only equality matters. Compare the entire block, including its last
// byte, without a library call between each pair of 32-byte blocks.
uint32x2_t difference(const uint8_t* a, const uint8_t* b) {
  static_assert(kBlock == 32);
  const uint8x16_t x = veorq_u8(vld1q_u8(a), vld1q_u8(b));
  const uint8x16_t y = veorq_u8(vld1q_u8(a + 16), vld1q_u8(b + 16));
  const uint32x4_t bits = vreinterpretq_u32_u8(vorrq_u8(x, y));
  return vorr_u32(vget_high_u32(bits), vget_low_u32(bits));
}
bool equal_block(const uint8_t* a, const uint8_t* b) {
  const uint32x2_t bits = difference(a, b);
  return vget_lane_u32(vpmax_u32(bits, bits), 0) == 0;
}

// Four independent blocks per scalar result. Each byte is 0xff for
// a changed block and zero otherwise, in ascending address order.
uint32_t changed_four(const uint8_t* a, const uint8_t* b) {
  const auto lo = vpmax_u32(difference(a, b), difference(a + 32, b + 32));
  const auto hi = vpmax_u32(difference(a + 64, b + 64), difference(a + 96, b + 96));
  const auto changed = vcgtq_u32(vcombine_u32(lo, hi), vdupq_n_u32(0));
  const auto half = vmovn_u32(changed);
  const auto bytes = vmovn_u16(vcombine_u16(half, half));
  return vget_lane_u32(vreinterpret_u32_u8(bytes), 0);
}
#endif
uint8_t* g_local = nullptr;
uint32_t g_local_size = 0, g_direct_frames = 0;
bool g_in_slot = false;
void try_slot() {
  // The acquired done count releases this slot to the sole producer.
  // If the renderer is still reading it, keep working in the local
  // buffer and let publish() wait as usual at the end of the record.
  if (g_boundary.control && capture_backlog() < boundary::kFrameSlots) {
    g_local = g_buf;
    g_local_size = g_size;
    g_buf = boundary::slot(g_boundary, g_frame) + boundary::kSlotHeaderBytes;
    g_size = boundary::kFrameSlotBytes - boundary::kSlotHeaderBytes;
    g_in_slot = true;
    ++g_direct_frames;
  }
}
#endif

void put(const void* bytes, uint32_t size) {
  const uint64_t t0 = stage_start();
  if (size > g_size - g_used) {
#ifdef BOSS_GAME
    if (g_in_slot) fail("STOP boundary: record exceeds the frame slot");
#endif
    uint32_t want = g_size == 0 ? 0x10000 : g_size;
    while (want - g_used < size) {
      if (want > 0x80000000u) fail("a frame record is larger than 2 GiB");
      want *= 2;
    }
    uint8_t* grown = static_cast<uint8_t*>(realloc(g_buf, want));
    if (grown == nullptr) fail("out of memory");
    g_buf = grown;
    g_size = want;
  }
  memcpy(g_buf + g_used, bytes, size);
  g_used += size;
  stage_add(kCopy, t0);
}

void put_u32(uint32_t value) { put(&value, 4); }

// A record: type, size in bytes (header included, a multiple of 4), then its payload.
void record(uint32_t type, uint32_t payload) {
  put_u32(type);
  put_u32(8 + payload);
  ++g_records;
}

void frame_begin() {
  g_used = 0;
#ifdef BOSS_GAME
  g_epoch = g_frame;
  if (g_inplace) try_slot();
#endif
  g_records = 0;
  put_u32(kFrameMagic);
  put_u32(g_frame);
  put_u32(0);   // the record's size and number of records, filled in by frame_end
  put_u32(0);
}

void fbinfo() {
  static const uint8_t zeros[kFbInfoBytes] = {};
  const uint8_t* info = gsp_framebuffer_info();
  record(kRecordFbInfo, kFbInfoBytes);
  put(info != nullptr ? info : zeros, kFbInfoBytes);
}

// The frame record ends with the framebuffer info as it is now; it goes to capture.bin and its
// entry to index.bin, and both are flushed, so a run that is killed leaves whole frames.
// The boundary's end of this run: the line, the control page, and (outside at_exit) the exit.
// ended: the frame being recorded was ended before (a publish); an end at an audio frame comes
// in the middle of one, which at_exit ends as at any other exit.
void boundary_end(int code, const char* line, bool ended = true) {
  state_save_end();   // a save behind the game ends and is answered while the boundary is there
  if (!g_exiting) interp_report();   // a replay the app stops ends here, not at --frames
  // A failure here already printed its STOP. Do not call exit recursively from at_exit,
  // or publish the last frame twice via hle_stop.
  if (!fs_save_end()) code = 3;
  else fprintf(stderr, "%s\n", line);
  if (!g_exiting) g_exit_code = code;   // in at_exit the process ends with the code it has
  boundary::set_state(g_boundary, boundary::kStopped, g_exit_code);
  g_boundary.control = nullptr;   // nothing more is published
  // The frame was ended (and recorded) before the publish that ended the run: at_exit must not
  // end it a second time or pica-replay will reject the duplicate.
  g_frame_ended = ended;
  if (!g_exiting) exit(code);
}

}  // namespace

uint32_t capture_backlog() {
  if (g_boundary.control == nullptr) return 0;
  return g_frame - boundary::load(g_boundary.control->frame_done);
}

uint32_t g_interp_told = 0;   // capture_interp_tell's word, for a boundary set after it

bool capture_interp_wanted(bool otherwise) {
  return g_boundary.control == nullptr ? otherwise : boundary::load(g_boundary.control->app_interp) != 0;
}

void capture_interp_tell(uint32_t word) {
  g_interp_told = word;
  if (g_boundary.control != nullptr) boundary::store(g_boundary.control->guest_interp, word);
}

uint32_t g_boots_told = 0;   // capture_boots_tell's word, for a boundary set after it

uint32_t capture_boots(uint32_t otherwise) {
  if (g_boundary.control == nullptr) return otherwise;
  const uint32_t word = boundary::load(g_boundary.control->app_boots);
  return boundary::boots_ok(word) ? word : 0;
}

void capture_boots_tell(uint32_t word) {
  g_boots_told = word;
  if (g_boundary.control != nullptr) boundary::store(g_boundary.control->guest_boots, word);
}

uint32_t capture_app_busy_us() {
  return g_boundary.control == nullptr ? 0 : boundary::load(g_boundary.control->app_busy_us);
}

#ifdef BOSS_GAME
uint32_t boss_unread() {
  if (!g_boundary.control) return 0;
  const auto& c = *g_boundary.control;
  const uint32_t read = boundary::load(c.audio_read);
  return boundary::load(c.audio_written) - read;
}
#endif

boundary::InterpAudio capture_interp_audio() {
  if (g_boundary.control == nullptr || !dsp_started()) return boundary::InterpAudio::kInactive;
#ifdef BOSS_GAME
  // Keep the 22-block Vulkan player's audio ahead of optional poses.
  // The Plus replay from frame 11601 is documented in 12-vulkan.md.
  static const bool player = getenv("OKARINA_VULKAN_PLAY") != nullptr;
  if (player && boundary::load(g_boundary.control->audio_high_water) == 22)
    return boundary::interp_audio(*g_boundary.control, 16);
#endif
  return boundary::interp_audio(*g_boundary.control);
}

namespace {

// --boundary: the finished frame record into the next slot (boundary.h, publish()).
void publish() {
  if (g_boundary.control == nullptr) return;
  char line[160];
  uint64_t t0 = stage_start();
  if (g_measure != 0) {
    // The wait for a free slot apart from the copy into it: publish()'s own wait, run here first
    // (one wait at most per try, as there); publish() then finds the slot free, or the stop, or
    // after its own timeout the app gone, and says so as without --measure.
    boundary::Control& c = *g_boundary.control;
    for (;;) {
      const uint32_t seen = boundary::load(c.app_signal);
      if (boundary::load(c.app_request) == boundary::kStop ||
          g_frame - boundary::load(c.frame_done) < boundary::kFrameSlots ||
          !boundary::wait(c.app_signal, seen, c.wait_ms))
        break;
    }
    t0 = stage_add(kWait, t0);
  }
#ifdef BOSS_GAME
  flow('B');
#endif
  const boundary::Publish published = boundary::publish(g_boundary, g_frame, g_buf, g_used);
#ifdef BOSS_GAME
  flow('P');
  span('P');
#endif
  stage_add(kSlot, t0);
  switch (published) {
    case boundary::Publish::kOk:
      return;
    case boundary::Publish::kStop:
      snprintf(line, sizeof line, "guest: END the app asked to stop after %u frames", g_frame);
      return boundary_end(5, line);
    case boundary::Publish::kGone:
      snprintf(line, sizeof line, "guest: END the app is gone after %u frames", g_frame);
      return boundary_end(6, line);
    case boundary::Publish::kTooBig:
      snprintf(line, sizeof line,
               "guest: STOP boundary: frame %u is %u bytes, a slot holds %u", g_frame, g_used,
               boundary::kFrameSlotBytes - boundary::kSlotHeaderBytes);
      return boundary_end(3, line);
  }
}

void frame_end() {
  fbinfo();
  memcpy(g_buf + 8, &g_used, 4);
  memcpy(g_buf + 12, &g_records, 4);
  g_bytes += g_used;
  if (g_data != nullptr) {
    const uint64_t t0 = stage_start();
    const uint32_t entry[4] = {g_frame, g_used, uint32_t(g_offset), uint32_t(g_offset >> 32)};
    if (fwrite(g_buf, 1, g_used, g_data) != g_used || fwrite(entry, 4, 4, g_index) != 4 ||
        fflush(g_data) != 0 || fflush(g_index) != 0)
      fail("cannot write the recording");
    g_offset += g_used;
    stage_add(kFile, t0);
  }
#ifdef BOSS_GAME
  if (g_proof) g_frames_check.add(g_buf, g_used);
#endif
  publish();
#ifdef BOSS_GAME
  if (g_in_slot) {
    g_buf = g_local;
    g_size = g_local_size;
    g_in_slot = false;
  }
#endif
}

// --measure (spike S43): a frame whose game time (its wall time less the stages above, as on the
// MEASURE line) reaches kStallNs prints "guest: STALL frame <f> game <ms> ms of <ms> | in it:
// save <ms> dsp <ms> write-fault handler <ms> | process: <n> voluntary switches, <n> involuntary,
// <n> major faults, <n> minor, user <ms> system <ms>". The rusage is the whole process's
// (RUSAGE_SELF, docs/reference/getrusage(2) - Linux man-pages 6.19.txt) from frame boundary to
// frame boundary: a game time far above user + system is time the guest was blocked, not busy.
// The game's own frame takes 4-8 ms on the RG DS Plus (docs/perf.md, 2026-12-11); at most
// kStallCap lines a run.
constexpr uint64_t kStallNs = 30000000;
constexpr uint32_t kStallCap = 200;
uint64_t g_stall_t = 0, g_stall_parts = 0, g_stall_dsp = 0, g_stall_fault = 0;
uint64_t g_save_ns = 0, g_stall_save = 0;   // the save steps' time (capture_measure_save)
rusage g_stall_ru{};
uint32_t g_stall_lines = 0;
uint64_t stage_sum() {
  uint64_t parts = 0;
  for (uint64_t v : g_stage) parts += v;
  return parts;
}
void stall_check(uint32_t frame, uint64_t t) {
  rusage ru;
  getrusage(RUSAGE_SELF, &ru);
  if (g_stall_t != 0 && g_stall_lines < kStallCap) {
    const uint64_t wall = t - g_stall_t, other = stage_sum() - g_stall_parts;
    const uint64_t game = wall > other ? wall - other : 0;
    if (game >= kStallNs) {
      ++g_stall_lines;
      const auto ms = [](const timeval& a, const timeval& b) {
        return double(a.tv_sec - b.tv_sec) * 1e3 + double(a.tv_usec - b.tv_usec) / 1e3;
      };
      const rusage& r0 = g_stall_ru;
      fprintf(stderr,
              "guest: STALL frame %u game %.3f ms of %.3f | in it: save %.3f dsp %.3f write-fault "
              "handler %.3f ms | process: %ld voluntary switches, %ld involuntary, %ld major "
              "faults, %ld minor, user %.3f system %.3f ms\n",
              frame - 1, double(game) / 1e6, double(wall) / 1e6,
              double(g_save_ns - g_stall_save) / 1e6, double(g_dsp_ns - g_stall_dsp) / 1e6,
              double(g_fault_ns - g_stall_fault) / 1e6, long(ru.ru_nvcsw - r0.ru_nvcsw),
              long(ru.ru_nivcsw - r0.ru_nivcsw), long(ru.ru_majflt - r0.ru_majflt),
              long(ru.ru_minflt - r0.ru_minflt), ms(ru.ru_utime, r0.ru_utime),
              ms(ru.ru_stime, r0.ru_stime));
    }
  }
  g_stall_t = t, g_stall_ru = ru, g_stall_save = g_save_ns, g_stall_fault = g_fault_ns;
}

// --measure: at a frame boundary, the line for the window that ends here, every N frames.
void measure_reset(uint64_t at, uint32_t frame) {
  g_measure_at = at, g_measure_from = frame;
  for (uint64_t& v : g_stage) v = 0;
  g_pages = g_commands = g_bytes = 0;
  g_faults = g_fault_count;
  g_dsp_ns = 0, g_fault_ns_from = g_fault_ns;
  g_shape_from = g_shape;
}
void measure_window(uint32_t frame, uint64_t t);
void measure_frame(uint32_t frame) {
  if (g_measure == 0) return;
  memcpy(g_seen_prev, g_seen_now, sizeof g_seen_now);   // the frame that ends here is the previous one
  memset(g_seen_now, 0, sizeof g_seen_now);
  const uint64_t t = now_ns();
  stall_check(frame, t);
  measure_window(frame, t);
  g_stall_parts = stage_sum(), g_stall_dsp = g_dsp_ns;   // after the window's reset, if any
}
void measure_window(uint32_t frame, uint64_t t) {
  if (g_measure_at == 0) return measure_reset(t, frame);   // the first window starts here
  const uint32_t n = frame - g_measure_from;
  if (n < g_measure) return;
  const double f = 1e6 * n;
  const uint64_t all = t - g_measure_at;
  uint64_t parts = 0;
  for (uint64_t v : g_stage) parts += v;
  fprintf(stderr,
          "guest: MEASURE frames %u-%u, mean ms per frame: frame %.3f | game %.3f | compare %.3f "
          "copy %.3f file %.3f | wait %.3f slot %.3f | per frame: %.1f GX commands, %.0f heap "
          "pages compared, %.1f write faults, %.0f record bytes | in the game: dsp %.3f ms per "
          "frame, the write-fault handler over the block: %u faults, %.0f us\n",
          g_measure_from, frame - 1, double(all) / f, double(all - parts) / f,
          double(g_stage[kCompare]) / f, double(g_stage[kCopy]) / f, double(g_stage[kFile]) / f,
          double(g_stage[kWait]) / f, double(g_stage[kSlot]) / f, double(g_commands) / n,
          double(g_pages) / n, double(g_fault_count - g_faults) / n, double(g_bytes) / n,
          double(g_dsp_ns) / f, unsigned(g_fault_count - g_faults),
          double(g_fault_ns - g_fault_ns_from) / 1e3);
  const FaultShape& s1 = g_shape;
  const FaultShape& s0 = g_shape_from;
  const double distinct = double(s1.distinct - s0.distinct);
  const double guards = double(s1.guards - s0.guards);
  fprintf(stderr,
          "guest: MEASURE faults frames %u-%u, per frame: %.1f faults, %.1f distinct pages, %.1f "
          "re-faults, %.1f adjacent to an earlier page | hot pages %.1f of those %.1f (%.1f%%) | "
          "re-guard per frame: %.1f mprotect calls, %.1f pages, %.1f multi-page, %.1f bridgeable, "
          "%.3f ms (%.1f us a call)\n",
          g_measure_from, frame - 1, double(g_fault_count - g_faults) / n, distinct / n,
          double(s1.refault - s0.refault) / n, double(s1.adjacent - s0.adjacent) / n,
          double(s1.hot - s0.hot) / n, distinct / n,
          distinct > 0 ? 100.0 * double(s1.hot - s0.hot) / distinct : 0.0, guards / n,
          double(s1.guard_pages - s0.guard_pages) / n, double(s1.guard_multi - s0.guard_multi) / n,
          double(s1.guard_bridge - s0.guard_bridge) / n, double(s1.guard_ns - s0.guard_ns) / f,
          guards > 0 ? double(s1.guard_ns - s0.guard_ns) / 1e3 / guards : 0.0);
  measure_reset(t, frame);
}

// Any exit (ExitProcess, STOP, END) ends the frame being recorded; with --boundary it is
// published and the guest's end written to the control page.
void at_exit() {
  if (!g_on) return;
  g_exiting = true;
  if (!g_frame_ended) frame_end();
#ifdef BOSS_GAME
  fprintf(stderr, "guest: pace %u\n", boundary::pace_reserve);
  for (unsigned i = 0; i < g_events; ++i) {
    const auto& e = g_flow[i];
    fprintf(stderr, "FLOW %c %u %llu %u %u %u\n", e.kind, e.frame,
            (unsigned long long)e.ns, e.backlog, e.written, e.unread);
  }
  for (unsigned i = 0; i < g_span_count; ++i) {
    const auto& e = g_spans[i];
    fprintf(stderr, "SPAN %c %u %llu %llu %llu %llu %u %u\n", e.kind, e.frame,
            (unsigned long long)e.wall, (unsigned long long)e.cpu,
            (unsigned long long)e.compare, (unsigned long long)e.pages, e.faults, e.guards);
  }
  if (g_proof)
    fprintf(stderr, "STREAMS %u %016llx %u %016llx\n", g_frames_check.count,
            (unsigned long long)g_frames_check.hash, g_audio_check.count,
            (unsigned long long)g_audio_check.hash);
  fprintf(stderr, "guest: vector %d\n", g_vector);
  fprintf(stderr, "guest: inplace %d frames %u\n", g_inplace, g_direct_frames);
#endif
  if (g_data != nullptr && (fclose(g_data) != 0 || fclose(g_index) != 0))
    fail("cannot write the recording");
  g_data = nullptr;
  if (g_boundary.control != nullptr) boundary::set_state(g_boundary, boundary::kStopped, g_exit_code);
  g_on = false;
}

// Frame records are built from the first --capture or --boundary on, once.
void start() {
  if (g_on) return;
  g_on = true;
#ifdef BOSS_GAME
#ifdef __ARM_NEON
  g_vector = getenv("VECTOR_BLOCKS") != nullptr;
  g_quad = getenv("QUAD_BLOCKS") != nullptr;
#else
  if (getenv("QUAD_BLOCKS")) fail("STOP quad blocks need NEON");
#endif
  if (getenv("SHORT_AHEAD")) g_ahead = 3;
  g_history = getenv("HISTORY_AHEAD") != nullptr;
  if (g_history) g_ahead = 32;
  g_list_ahead = getenv("LIST_AHEAD") != nullptr;
  if (g_list_ahead) g_ahead = 96;
  fprintf(stderr, "guest: quad %d ahead %u\n", g_quad, g_ahead);
#endif
  tracking_start();
  frame_begin();
  atexit(at_exit);
}

FILE* create(const char* dir, const char* name, const char magic[8], uint32_t third) {
  char path[4096];
  if (snprintf(path, sizeof path, "%s/%s", dir, name) >= int(sizeof path)) return nullptr;
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
  FILE* file = fd < 0 ? nullptr : fdopen(fd, "wb");
  if (file == nullptr) return nullptr;
  const uint32_t words[2] = {kVersion, third};
  if (fwrite(magic, 1, 8, file) != 8 || fwrite(words, 4, 2, file) != 2) return nullptr;
  return file;
}

// The shadow covers the linear heap up to `end`, in whole pages (new bytes zero, as the heap's
// are): a savestate stores it by the page (capture_shadow_page).
void shadow_grow(uint32_t end) {
  const uint32_t want = (end - kLinear + kPage - 1) & ~(kPage - 1);
  if (want <= g_shadow_size) return;
  uint8_t* grown = static_cast<uint8_t*>(realloc(g_shadow, want));
  if (grown == nullptr) fail("out of memory");
  memset(grown + g_shadow_size, 0, want - g_shadow_size);
  g_shadow = grown;
  g_shadow_size = want;
}

// Write-protects pages [from, to) (indices) that a compare left equal to the shadow.
void guard(uint32_t from, uint32_t to) {
  if (from == to) return;
#ifdef BOSS_GAME
  if (g_span_open) ++g_guards;
#endif
  const uint64_t t0 = stage_start();
  if (mprotect(reinterpret_cast<void*>(kLinear + from * kPage), (to - from) * kPage, PROT_READ) != 0)
    fail("cannot write-protect the linear heap");
  if (g_measure != 0) {
    g_shape.guard_ns += now_ns() - t0;
    ++g_shape.guards;
    g_shape.guard_pages += to - from;
    if (to - from > 1) ++g_shape.guard_multi;
    bool bridge = g_guard_last_to != 0 && from > g_guard_last_to && from - g_guard_last_to <= kBridge;
    for (uint32_t k = g_guard_last_to; bridge && k < from; ++k) bridge = bit(g_guarded, k);
    if (bridge) ++g_shape.guard_bridge;
    g_guard_last_to = to;
  }
  for (uint32_t i = from; i < to; ++i) bit_set(g_guarded, i);
}

// (b): whether the open guard run [from, to) may grow to page `at` over the pages between: at most
// kBridgeMax of them, each guarded, not dirty and writable guest memory (a freed page's guard bit
// may be stale), so the call that makes them read-only again changes none of them.
bool bridgeable(uint32_t from, uint32_t to, uint32_t at) {
  if (from == to || at - to > kBridgeMax) return false;
  for (uint32_t k = to; k < at; ++k)
    if (!bit(g_guarded, k) || bit(g_dirty, k) || !guest_range_writable(kLinear + k * kPage, kPage))
      return false;
  return true;
}

// One MEMORY record per run of 32-byte blocks of the linear heap whose bytes differ from what the
// recording holds, in address order; afterwards a replay's heap equals the guest's. Only the
// dirty pages are compared (write tracking, above); every other page equals the shadow, so the
// records are those a compare of every page writes (a run that reaches a page not compared ends
// at its start, as it ends at a page found equal). A page that is not guest memory (freed) is
// skipped: nothing may read it. A compared page that is writable guest memory is guarded again;
// one that is not writable (a read-only commit) stays dirty and is compared at every command.
void record_changes() {
#ifdef BOSS_GAME
  const uint64_t begin = g_span_open ? boundary::BossWait::now() : 0;
#endif
  const uint64_t t0 = stage_start();
  const uint64_t copied = g_stage[kCopy];
  const uint32_t end = linear_heap_end();
  shadow_grow(end);
  for (; g_seen_end < end; g_seen_end += kPage) bit_set(g_dirty, (g_seen_end - kLinear) / kPage);
  uint32_t run = 0;   // the start of the open run, 0 while none is open
  const auto close = [&run](uint32_t at) {
    if (run != 0) capture_memory(run, at - run);
    run = 0;
  };
  const uint32_t pages = (end - kLinear) / kPage;
  uint32_t next = 0;                  // the page after the last one compared
  uint32_t guard_from = 0, guard_to = 0;   // the pages to guard, a run of indices
  g_guard_last_to = 0;
  for (uint32_t w = 0; w < (pages + 31) / 32; ++w) {
    for (uint32_t bits = g_dirty[w]; bits != 0; bits &= bits - 1) {
      const uint32_t i = w * 32 + uint32_t(__builtin_ctz(bits));
      const uint32_t page = kLinear + i * kPage;
      if (i != next) close(kLinear + next * kPage);   // the pages between equal the shadow
      next = i + 1;
      ++g_pages;
      if (!guest_range_ok(page, kPage)) {   // freed: never guest memory again
        close(page);
        bit_clear(g_dirty, i);
        continue;
      }
      const uint8_t* now = reinterpret_cast<const uint8_t*>(page);
      const uint8_t* had = g_shadow + (page - kLinear);
      if (memcmp(now, had, kPage) == 0) {
        close(page);
#if defined(BOSS_GAME) && defined(__ARM_NEON)
      } else if (g_quad) {
        for (uint32_t b = 0; b < kPage; b += 4 * kBlock) {
          uint32_t mask = changed_four(now + b, had + b);
          if (!mask) {
            close(page + b);
          } else if (mask == UINT32_MAX) {
            if (!run) run = page + b;
          } else {
            for (uint32_t offset = 0; offset < 4 * kBlock; offset += kBlock, mask >>= 8) {
              if (!(mask & 255)) close(page + b + offset);
              else if (!run) run = page + b + offset;
            }
          }
        }
#endif
      } else {
        for (uint32_t b = 0; b < kPage; b += kBlock) {
#if defined(BOSS_GAME) && defined(__ARM_NEON)
          if (g_vector ? equal_block(now + b, had + b) : memcmp(now + b, had + b, kBlock) == 0)
#else
          if (memcmp(now + b, had + b, kBlock) == 0)
#endif
            close(page + b);
          else if (run == 0)
            run = page + b;
        }
      }
      if (!guest_range_writable(page, kPage)) continue;
      bit_clear(g_dirty, i);
      if (i != guard_to && !bridgeable(guard_from, guard_to, i))
        guard(guard_from, guard_to), guard_from = i;
      guard_to = i + 1;
    }
  }
  close(kLinear + next * kPage);
  // After the compare and its records (which read the pages): nothing has written since.
  guard(guard_from, guard_to);
#ifdef BOSS_GAME
  if (begin) g_compare += boundary::BossWait::now() - begin;
#endif
  if (g_measure != 0) g_stage[kCompare] += now_ns() - t0 - (g_stage[kCopy] - copied);
}

}  // namespace

bool capture_set(const char* dir, const char** why) {
  *why = "the directory name is empty";
  if (dir[0] == 0) return false;
  *why = "cannot make the directory";
  if (mkdir(dir, 0755) != 0 && errno != EEXIST) return false;
  *why = "cannot create capture.bin and index.bin in the directory";
  g_data = create(dir, "capture.bin", "PICACAP", 16);   // version, offset of the first frame
  g_index = create(dir, "index.bin", "PICAIDX", 16);    // version, bytes per entry
  if (g_data == nullptr || g_index == nullptr) return false;
  g_offset = 16;
  start();
  return true;
}

bool capture_boundary_set(const char* path, const char** why) {
  // The first frame published is the one being recorded: 0, or a loaded state's.
  if (!boundary::attach(path, &g_boundary, why, g_frame)) {
    g_boundary.control = nullptr;
    return false;
  }
#ifdef BOSS_GAME
  if (const char* reserve = getenv("PACE_RESERVE")) {
    if (strcmp(reserve, "14") && strcmp(reserve, "18")) fail("STOP bad PACE_RESERVE");
    boundary::pace_reserve = atoi(reserve);
  }
  g_trace_flow = getenv("FLOW_TRACE") != nullptr;
  g_span_trace = getenv("SPAN_TRACE") != nullptr;
  g_proof = getenv("BOSS_PATTERN") != nullptr;
  g_inplace = getenv("DIRECT_RECORD") != nullptr;
#endif
  boundary::set_state(g_boundary, boundary::kRunning, 0);
  if (g_interp_told != 0) boundary::store(g_boundary.control->guest_interp, g_interp_told);
  if (g_boots_told != 0) boundary::store(g_boundary.control->guest_boots, g_boots_told);
  start();
  return true;
}

// --- savestates over the boundary (boundary.h "Savestates") ------------------------
// Both writers hold the save queue lock. The boundary stays attached until the queue drains.
void capture_commit(uint32_t status) {
  if (g_boundary.control != nullptr) boundary::store(g_boundary.control->guest_commit, status);
}

bool capture_boundary_on() { return g_boundary.control != nullptr; }

uint32_t g_state_taken = 0;    // the request word taken last (app_state starts 0)
uint32_t g_state_word = 0;     // the one being answered

uint32_t capture_boundary_state_request(char* dir) {
  if (g_boundary.control == nullptr) return 0;
  const uint32_t word = boundary::load_state_request(*g_boundary.control, dir);
  if (word == g_state_taken) return 0;
  g_state_taken = g_state_word = word;
  return word & 0xFF;
}

void capture_boundary_state_answer(uint32_t result) {
  if (g_boundary.control != nullptr) boundary::answer_state(g_boundary, g_state_word, result);
}

bool capture_boundary_ask_begin(uint32_t frame, const char* dir) {
  return g_boundary.control != nullptr && boundary::ask_begin(g_boundary, frame, dir);
}

bool capture_boundary_ask_wait() {
  if (g_boundary.control == nullptr) return false;
  char line[160];
  switch (boundary::ask_wait(g_boundary)) {
    case boundary::Ask::kWritten:
      return true;
    case boundary::Ask::kNotWritten:
      return false;
    case boundary::Ask::kStop:
      // At the save point frame `frame` was begun and holds nothing: at_exit ends it.
      snprintf(line, sizeof line, "guest: END the app asked to stop after %u frames", g_frame);
      boundary_end(5, line, false);
      return false;
    case boundary::Ask::kGone:
      snprintf(line, sizeof line, "guest: END the app is gone after %u frames", g_frame);
      boundary_end(6, line, false);
      return false;
  }
  return false;
}

bool capture_boundary_check_renderer(uint32_t frame) {
  return boundary::ask_begin(g_boundary, frame, "", boundary::kStateLoad) && capture_boundary_ask_wait();
}

void capture_boundary_load_end(const char* dir) {
  char line[600];
  snprintf(line, sizeof line, "guest: END the app asked for a load of %s after %u frames", dir, g_frame);
  boundary_end(7, line, false);
  exit(7);   // not reached: boundary_end exits outside at_exit
}

void capture_exit_code(int code) { g_exit_code = code; }

// --- savestates (state.cpp, docs/savestate.md) -------------------------------------------------
// What the frame records depend on from before the save point is the frame number and the shadow
// (the recording's delta base): from equal shadows the compares find the same bytes and write the
// same records. The write tracking is not stored: a loaded run starts with every page dirty
// (g_seen_end at the heap's start), and a compare of a page equal to the shadow writes nothing,
// so its records are those of the run that was never stopped (docs/pica-capture.md, A111). The
// files, the boundary's mapping and the frame record being built are not stored either: at the
// save point the frame record of frame `frame` holds no record yet (capture_frame just began it).
bool capture_measure_on() { return g_measure != 0; }
void capture_measure_save(uint64_t ns) { g_save_ns += ns; }
bool capture_state_on() { return g_on; }
uint32_t capture_state_frame() { return g_frame; }
uint32_t capture_shadow_size() { return g_shadow_size; }
const char* capture_state_refusal() {
  return g_on && g_records != 0 ? "--capture or --boundary: the frame record already holds records"
                                : nullptr;
}

// The shadow's page at heap offset `offset` (a multiple of the page, below capture_shadow_size())
// when it is guest memory and its bytes differ from the guest's there; else nullptr. Only those
// pages are stored: a load takes every other page of the shadow from the loaded heap (a page
// that is not guest memory is never compared again, record_changes, so its shadow is not kept).
const uint8_t* capture_shadow_page(uint32_t offset) {
  const uint32_t page = kLinear + offset;
  if (!guest_range_ok(page, ::kPage)) return nullptr;
  const uint8_t* had = g_shadow + offset;
  return memcmp(had, reinterpret_cast<const void*>(page), ::kPage) != 0 ? had : nullptr;
}

// A load, after guest memory is in place and before capture_set/capture_boundary_set: the frame
// being recorded is `frame`, and the shadow `size` bytes (a multiple of the page), each guest page
// of it the heap's bytes, every other page zero; the stored pages follow (capture_shadow_at).
bool capture_state_load(uint32_t frame, uint32_t size) {
  g_frame = frame;
  free(g_shadow);
  g_shadow = nullptr;
  g_shadow_size = 0;
  if (size == 0) return true;
  g_shadow = static_cast<uint8_t*>(calloc(size, 1));
  if (g_shadow == nullptr) return false;
  g_shadow_size = size;
  for (uint32_t at = 0; at < size; at += ::kPage)
    if (guest_range_ok(kLinear + at, ::kPage))
      memcpy(g_shadow + at, reinterpret_cast<const void*>(kLinear + at), ::kPage);
  return true;
}
// Where the shadow's byte at heap offset `offset` (below the size capture_state_load gave) is.
uint8_t* capture_shadow_at(uint32_t offset) { return g_shadow + offset; }

// --boundary's audio ring: one audio frame of the mixer, at the idle that raised it.
#ifdef BOSS_GAME
void boss_span_step() { span('S'); }
#endif

// --measure excludes waits for space in the ring from the DSP time.
void capture_dsp_begin() {
#ifdef BOSS_GAME
  span('M');
#endif
  if (g_measure == 0) return;
  g_dsp_wait0 = g_stage[kWait];
  g_dsp_t0 = now_ns();
}
void capture_dsp_end() {
  if (g_measure == 0 || g_dsp_t0 == 0) return;
  g_dsp_ns += (now_ns() - g_dsp_t0) - (g_stage[kWait] - g_dsp_wait0);
  g_dsp_t0 = 0;
}

void capture_boundary_audio(const int16_t* frame) {
  if (g_boundary.control == nullptr || g_boundary.control->audio_consumer == 0) return;
#ifdef BOSS_GAME
  if (g_proof) g_audio_check.add(frame, boundary::kAudioFrameBytes);
#endif
  static boundary::AudioWriter writer;
  char line[160];
  const uint64_t t0 = stage_start();
  const boundary::Audio a = boundary::write_audio(g_boundary, writer, frame);
#ifdef BOSS_GAME
  if (a == boundary::Audio::kWritten) {
    span('D');
    flow('D');
  }
#endif
  stage_add(kWait, t0);
  switch (a) {
    case boundary::Audio::kWritten:
    case boundary::Audio::kDropped:
      return;
    case boundary::Audio::kStop:
      snprintf(line, sizeof line, "guest: END the app asked to stop after %u frames", g_frame);
      return boundary_end(5, line, false);
    case boundary::Audio::kGone:
      snprintf(line, sizeof line, "guest: END the app is gone after %u frames", g_frame);
      return boundary_end(6, line, false);
    case boundary::Audio::kBad:
      snprintf(line, sizeof line,
               "guest: STOP boundary: audio_read %u is not within the ring behind audio_written %u",
               boundary::load(g_boundary.control->audio_read),
               boundary::load(g_boundary.control->audio_written));
      return boundary_end(3, line, false);
  }
}

// --boundary's input block: the app's latest sample, read without waiting; the
// latch applied by boundary::take_input, which also acknowledges the sample.
bool capture_boundary_input(uint32_t* pad, uint32_t* latched, uint32_t* touch_xy,
                            uint32_t* touch_down, uint32_t* cpad, uint32_t* gyro, int32_t* grav) {
  if (g_boundary.control == nullptr) return false;
  static boundary::Reader reader;   // its sample is kept when every try met the app in a write
  *pad = boundary::take_input(*g_boundary.control, reader);
  const boundary::Input& last = reader.last;
  *latched = last.pressed, *touch_xy = last.touch_xy, *touch_down = last.touch_down;
  *cpad = last.cpad;
  gyro[0] = last.gyro_yaw, gyro[1] = last.gyro_pitch, gyro[2] = last.gyro_roll;
  grav[0] = last.grav_x, grav[1] = last.grav_y, grav[2] = last.grav_z;
  return true;
}

// --boundary's marks: the count the app wrote last; 0 without the boundary.
uint32_t capture_boundary_mark() {
  return g_boundary.control == nullptr ? 0 : boundary::load_mark(*g_boundary.control);
}

// --boundary's system event: the word the app wrote last, against the last one taken.
uint32_t capture_boundary_event(uint32_t frame, bool can_take) {
  if (g_boundary.control == nullptr) return 0;
  static uint32_t taken = 0, held = 0;   // app_event starts 0 (create() empties the file)
  const uint32_t word = boundary::load_event(*g_boundary.control);
  if (word == taken) return 0;
  const uint32_t kind = word & 0xFF;
  if (kind != boundary::kEventHome && kind != boundary::kEventSleep)
    hle_stop("boundary event: app_event 0x%08x is not an event the app writes", unsigned(word));
  const char* name = kind == boundary::kEventHome ? "HOME" : "SLEEP";
  if (!can_take) {
    if (held != word)
      fprintf(stderr, "guest: app %s at frame %u held: APT cannot take a notification yet\n", name,
              unsigned(frame));
    held = word;
    return 0;
  }
  fprintf(stderr, "guest: app %s at frame %u queued with APT\n", name, unsigned(frame));
  taken = word;
  return kind == boundary::kEventHome ? 1 : 3;
}

void capture_gx(const uint32_t* entry) {
  if (!g_on) return;
  // Every command reads memory but FlushCacheRegions (5), which records its buffers itself.
  ++g_commands;
  if ((entry[0] & 0xFF) != 5) record_changes();
  record(kRecordGx, 32);
  put(entry, 32);
}

void capture_list(uint32_t addr, uint32_t size) {
  if (!g_on) return;
#ifdef BOSS_GAME
  // A repeated list is a sequential write candidate. The hint may
  // add dirty pages. It never exempts a page from a writable-range
  // check or a subsequent comparison.
  if (g_list_ahead && addr >= kLinear && addr < kLinearEnd && size && size <= kLinearEnd - addr) {
    const uint32_t last = (addr - kLinear + size - 1) / ::kPage;
    for (uint32_t i = (addr - kLinear) / ::kPage; i <= last; ++i) g_recent[i] = g_epoch;
  }
#endif
  record(kRecordList, 8 + size);   // ProcessCommandList: size is a multiple of 8
  put_u32(addr);
  put_u32(size);
  put(reinterpret_cast<const void*>(addr), size);
}

void capture_memory(uint32_t addr, uint32_t size) {
  if (!g_on) return;
  static const uint8_t zeros[3] = {};
  const uint32_t pad = (4 - size % 4) % 4;
  if (size > 0xFFFFFFF0u - pad) fail("a memory range is larger than 4 GiB");
  record(kRecordMemory, 8 + size + pad);
  put_u32(addr);
  put_u32(size);
  put(reinterpret_cast<const void*>(addr), size);
  put(zeros, pad);
  if (addr >= kLinear && addr < kLinearEnd) {   // what a replay now holds there
    const uint32_t n = size < kLinearEnd - addr ? size : kLinearEnd - addr;
    shadow_grow(addr + n);
#ifdef BOSS_GAME
    if (g_history && n) {
      const uint32_t last = (addr - kLinear + n - 1) / ::kPage;
      for (uint32_t i = (addr - kLinear) / ::kPage; i <= last; ++i) g_recent[i] = g_epoch;
    }
#endif
    memcpy(g_shadow + (addr - kLinear), reinterpret_cast<const void*>(addr), n);
  }
}

void capture_framebuffer_info() {
  if (!g_on) return;
  fbinfo();
}

void capture_frame(uint32_t frame) {
  if (!g_on) return;
  frame_end();
  g_frame = frame;
  frame_begin();
  measure_frame(frame);
}

// A system call is about to write [addr, addr+size) of guest memory: the kernel's write does not
// fault (pread(2) via read(2): EFAULT), so the guarded pages there become writable and dirty now.
void capture_will_write(uint32_t addr, uint32_t size) {
  if (!g_on || size == 0) return;
  const uint64_t from = addr > kLinear ? addr : kLinear;
  const uint64_t to = uint64_t(addr) + size < kLinearEnd ? uint64_t(addr) + size : kLinearEnd;
  constexpr uint32_t page = 0x1000;   // the tracking's page (capture.cpp's kPage)
  for (uint64_t i = (from - kLinear) / page; from < to && kLinear + i * page < to; ++i)
    if (bit(g_guarded, uint32_t(i)) && !unguard(uint32_t(i))) fail("cannot make the linear heap writable");
}

bool capture_measure_set(const char* text, const char** why) {
  *why = "not a number of frames from 1 to 100000";
  char* end = nullptr;
  const unsigned long n = strtoul(text, &end, 10);
  if (text[0] < '1' || text[0] > '9' || *end != 0 || n > 100000) return false;
  g_measure = uint32_t(n);
  return true;
}
