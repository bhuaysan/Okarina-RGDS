// --capture DIR: a recording of what the game hands to the GPU, frame by frame, for pica-replay
// (ROADMAP D13) and, one frame at a time, for the boundary's frame slots (D17). The format is
// docs/pica-capture.md; docs/overnight/058-a-capture.md is the card. Without --capture every
// function here returns at once and nothing else in the process changes.
//
// What the GPU can read is VRAM and the linear heap. VRAM is written only by RequestDMA (ledger
// A76, A77), so its records rebuild it from zeros. A CPU write to the linear heap reaches the GPU
// once the game flushes it from the CPU's data cache: FlushDataCache "calls
// svcFlushProcessDataCache with the specified KProcess handle, address, and size"
// (GSPGPU_FlushDataCache), FlushCacheRegions "calls svcFlushProcessDataCache for each buffer"
// (GSP Shared Memory). So the bytes of every flushed range are recorded at the flush (A91).
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ipc.h"

namespace {

// docs/pica-capture.md: the two files, their headers and the record types.
constexpr uint32_t kVersion = 1;
constexpr uint32_t kFrameMagic = 0x4D415246;   // "FRAM"
constexpr uint32_t kRecordGx = 1, kRecordList = 2, kRecordMemory = 3, kRecordFbInfo = 4;
constexpr uint32_t kFbInfoBytes = 0x80;   // client 0's top (+0x200) and bottom (+0x240) blocks

FILE* g_data = nullptr;    // DIR/capture.bin
FILE* g_index = nullptr;   // DIR/index.bin
uint64_t g_offset = 0;     // where the next frame record starts in capture.bin
uint32_t g_frame = 0;      // the frame being recorded: VBlank pairs raised before it
uint8_t* g_buf = nullptr;  // the frame record being built: header, then its records
uint32_t g_used = 0, g_size = 0, g_records = 0;

[[noreturn]] void fail(const char* what) {
  // _exit: this also runs from the atexit handler, where exit() must not be called again.
  fprintf(stderr, "guest: FAIL capture: %s\n", what);
  _exit(2);
}

void put(const void* bytes, uint32_t size) {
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
void frame_end() {
  fbinfo();
  memcpy(g_buf + 8, &g_used, 4);
  memcpy(g_buf + 12, &g_records, 4);
  const uint32_t entry[4] = {g_frame, g_used, uint32_t(g_offset), uint32_t(g_offset >> 32)};
  if (fwrite(g_buf, 1, g_used, g_data) != g_used || fwrite(entry, 4, 4, g_index) != 4 ||
      fflush(g_data) != 0 || fflush(g_index) != 0)
    fail("cannot write the recording");
  g_offset += g_used;
}

// Any exit (ExitProcess, STOP, END) ends the frame being recorded.
void at_exit() {
  if (g_data == nullptr) return;
  frame_end();
  if (fclose(g_data) != 0 || fclose(g_index) != 0) fail("cannot write the recording");
  g_data = nullptr;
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
  frame_begin();
  atexit(at_exit);
  return true;
}

void capture_gx(const uint32_t* entry) {
  if (g_data == nullptr) return;
  record(kRecordGx, 32);
  put(entry, 32);
}

void capture_list(uint32_t addr, uint32_t size) {
  if (g_data == nullptr) return;
  record(kRecordList, 8 + size);   // ProcessCommandList: size is a multiple of 8
  put_u32(addr);
  put_u32(size);
  put(reinterpret_cast<const void*>(addr), size);
}

void capture_memory(uint32_t addr, uint32_t size) {
  if (g_data == nullptr) return;
  static const uint8_t zeros[3] = {};
  const uint32_t pad = (4 - size % 4) % 4;
  if (size > 0xFFFFFFF0u - pad) fail("a memory range is larger than 4 GiB");
  record(kRecordMemory, 8 + size + pad);
  put_u32(addr);
  put_u32(size);
  put(reinterpret_cast<const void*>(addr), size);
  put(zeros, pad);
}

void capture_framebuffer_info() {
  if (g_data == nullptr) return;
  fbinfo();
}

void capture_frame(uint32_t frame) {
  if (g_data == nullptr) return;
  frame_end();
  g_frame = frame;
  frame_begin();
}
