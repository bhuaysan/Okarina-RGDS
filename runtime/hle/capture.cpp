// --capture DIR: a recording of what the game hands to the GPU, frame by frame, for pica-replay
// (ROADMAP D13) and, one frame at a time, for the boundary's frame slots (D17). The format is
// docs/pica-capture.md; docs/overnight/058-a-capture.md is the card. Without --capture and
// --boundary every function here returns at once and nothing else in the process changes.
//
// What the GPU can read is VRAM and the linear heap. VRAM is written only by RequestDMA (ledger
// A76, A77), so its records rebuild it from zeros. The bytes of every range the game flushes from
// the CPU's data cache are recorded at the flush: FlushDataCache "calls svcFlushProcessDataCache
// with the specified KProcess handle, address, and size" (GSPGPU_FlushDataCache),
// FlushCacheRegions "calls svcFlushProcessDataCache for each buffer" (GSP Shared Memory). The
// game also rewrites linear-heap buffers its draws read without flushing them (review 119, A91
// invalidated), so before every GX command that reads memory the linear-heap bytes that changed
// since they were last recorded are recorded too, found by comparing the heap with a copy of
// what the recording holds (ledger A111). Nothing here decodes a PICA200 register.
//
// --boundary PATH (round 078, ROADMAP D17): each frame record, as it ends, is also published
// into the frame queue of the boundary file the app created (runtime/shared/boundary.h); the
// record is built by the same code whether it goes to capture.bin, to a slot, or to both. While
// the ring is full the guest waits for the app (back-pressure, S11). The app asking to stop ends
// the run with "guest: END the app asked to stop after <n> frames" (exit 5); the app found gone
// at a wait's timeout (its lock released) ends it with "guest: END the app is gone after <n>
// frames" (exit 6); a frame larger than a slot stops by name (exit 3). Every end of the process
// is written to the control page (run_state, exit_code).
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../guest/guest.h"
#include "../shared/boundary.h"
#include "ipc.h"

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

// --measure N (round 089): the guest's own frame time split into stages, as a mean per frame
// over each N frames, on one line "guest: MEASURE ..." (stderr). Off (0) by default: the times
// differ run to run and every other line of the log must not. The stages (ns, summed over the
// window): the compare of the linear heap with what the recording holds (record_changes without
// the copies it makes), the copies into the frame record (lists, memory ranges, framebuffer
// info), the writes of capture.bin, the wait for a free slot of the ring and the copy into it.
// The rest of the frame's wall time is the game's code and every other service call.
uint32_t g_measure = 0;       // N, 0 while off
uint64_t g_measure_at = 0;    // when the window began (0: at the next frame boundary)
uint32_t g_measure_from = 0;  // its first frame
enum Stage { kCompare, kCopy, kFile, kWait, kSlot, kStages };
uint64_t g_stage[kStages] = {};
uint64_t g_pages = 0, g_commands = 0, g_bytes = 0, g_faults = 0;   // summed over the window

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

[[noreturn]] void fail(const char* what) {
  // _exit: this also runs from the atexit handler, where exit() must not be called again.
  fprintf(stderr, "guest: FAIL capture: %s\n", what);
  _exit(2);
}

void put(const void* bytes, uint32_t size) {
  const uint64_t t0 = stage_start();
  if (size > g_size - g_used) {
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
void boundary_end(int code, const char* line) {
  fprintf(stderr, "%s\n", line);
  if (!g_exiting) g_exit_code = code;   // in at_exit the process ends with the code it has
  boundary::set_state(g_boundary, boundary::kStopped, g_exit_code);
  g_boundary.control = nullptr;   // nothing more is published
  // The frame was ended (and recorded) before the publish that ended the run: at_exit must not
  // end it a second time (review 178: it was then recorded twice and pica-replay refused it).
  g_frame_ended = true;
  if (!g_exiting) exit(code);
}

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
  const boundary::Publish published = boundary::publish(g_boundary, g_frame, g_buf, g_used);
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
  publish();
}

// --measure: at a frame boundary, the line for the window that ends here, every N frames.
void measure_reset(uint64_t at, uint32_t frame) {
  g_measure_at = at, g_measure_from = frame;
  for (uint64_t& v : g_stage) v = 0;
  g_pages = g_commands = g_bytes = g_faults = 0;
}
void measure_frame(uint32_t frame) {
  if (g_measure == 0) return;
  const uint64_t t = now_ns();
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
          "pages compared, %.1f write faults, %.0f record bytes\n",
          g_measure_from, frame - 1, double(all) / f, double(all - parts) / f,
          double(g_stage[kCompare]) / f, double(g_stage[kCopy]) / f, double(g_stage[kFile]) / f,
          double(g_stage[kWait]) / f, double(g_stage[kSlot]) / f, double(g_commands) / n,
          double(g_pages) / n, double(g_faults) / n, double(g_bytes) / n);
  measure_reset(t, frame);
}

// Any exit (ExitProcess, STOP, END) ends the frame being recorded; with --boundary it is
// published and the guest's end written to the control page.
void at_exit() {
  if (!g_on) return;
  g_exiting = true;
  if (!g_frame_ended) frame_end();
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

// The shadow covers the linear heap up to `end` (new bytes zero, as the heap's are).
void shadow_grow(uint32_t end) {
  const uint32_t want = end - kLinear;
  if (want <= g_shadow_size) return;
  uint8_t* grown = static_cast<uint8_t*>(realloc(g_shadow, want));
  if (grown == nullptr) fail("out of memory");
  memset(grown + g_shadow_size, 0, want - g_shadow_size);
  g_shadow = grown;
  g_shadow_size = want;
}

// One MEMORY record per run of 32-byte blocks of the linear heap whose bytes differ from what the
// recording holds, in address order; afterwards a replay's heap equals the guest's. A page that is
// not guest memory (freed) is skipped: nothing may read it.
void record_changes() {
  const uint64_t t0 = stage_start();
  const uint64_t copied = g_stage[kCopy];
  const uint32_t end = linear_heap_end();
  shadow_grow(end);
  uint32_t run = 0;   // the start of the open run, 0 while none is open
  const auto close = [&run](uint32_t at) {
    if (run != 0) capture_memory(run, at - run);
    run = 0;
  };
  for (uint32_t page = kLinear; page < end; page += kPage) {
    const uint8_t* now = reinterpret_cast<const uint8_t*>(page);
    const uint8_t* had = g_shadow + (page - kLinear);
    ++g_pages;
    if (!guest_range_ok(page, kPage) || memcmp(now, had, kPage) == 0) {
      close(page);
      continue;
    }
    for (uint32_t b = 0; b < kPage; b += kBlock) {
      if (memcmp(now + b, had + b, kBlock) == 0)
        close(page + b);
      else if (run == 0)
        run = page + b;
    }
  }
  close(end);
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
  if (!boundary::attach(path, &g_boundary, why)) {
    g_boundary.control = nullptr;
    return false;
  }
  boundary::set_state(g_boundary, boundary::kRunning, 0);
  start();
  return true;
}

void capture_exit_code(int code) { g_exit_code = code; }

// --boundary's input block (round 082): the app's latest sample, read without waiting.
bool capture_boundary_input(uint32_t* pad, uint32_t* touch_xy, uint32_t* touch_down) {
  if (g_boundary.control == nullptr) return false;
  static boundary::Input last;   // kept when every try met the app in a write (read_input)
  boundary::read_input(*g_boundary.control, &last);
  *pad = last.pad, *touch_xy = last.touch_xy, *touch_down = last.touch_down;
  return true;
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

bool capture_measure_set(const char* text, const char** why) {
  *why = "not a number of frames from 1 to 100000";
  char* end = nullptr;
  const unsigned long n = strtoul(text, &end, 10);
  if (text[0] < '1' || text[0] > '9' || *end != 0 || n > 100000) return false;
  g_measure = uint32_t(n);
  return true;
}
