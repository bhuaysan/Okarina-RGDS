// The replay of a --capture recording (replay.h). The format is docs/pica-capture.md, version 1;
// this is its second reader after tests/capture-check.py and refuses what that document does not
// allow. What the replay does with each record:
//   MEMORY  copied, where it stands in the recording, into its own image of VRAM or the linear
//           heap, which start as zeros (the document's "The memory a replay starts from");
//           anywhere else stops by name. No assumption about which event wrote it.
//   LIST    fed to runtime/pica as one command list (pica::Gpu::submit_list), in order; its
//           FRAMEBUFFER_FLUSH and _INVALIDATE act on the GL targets (targets.h), which hold the
//           colour and depth buffers between VRAM and GL.
//   GX      RequestDMA and FlushCacheRegions have done their work through the MEMORY records that
//           follow them, ProcessCommandList through its LIST; each must be followed by those
//           records, in order, before the next GX or FBINFO record (other MEMORY records may come
//           between them). Every other GX command has no implementation yet and stops by name
//           (ROADMAP D16; ledger A108).
//   FBINFO  not read yet: it describes the screens, which nothing presents yet.
#include "replay.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pica.h"
#include "png.h"
#include "targets.h"

namespace {

// docs/pica-capture.md: the headers, the frame record and the record types.
constexpr uint32_t kVersion = 1, kFrameMagic = 0x4D415246;  // "FRAM"
constexpr uint32_t kGx = 1, kList = 2, kMemory = 3, kFbInfo = 4;
constexpr uint32_t kFbInfoBytes = 0x80;
// docs/reference/Memory layout - 3dbrew.html: VRAM at 0x1F000000, 0x600000 bytes; the linear
// heap from 0x14000000, 0x08000000 bytes (the Old3DS kernel's range).
constexpr uint32_t kVramBase = 0x1F000000, kVramSize = 0x00600000;
constexpr uint32_t kLinearBase = 0x14000000, kLinearSize = 0x08000000;
// docs/reference/GSP Shared Memory - 3dbrew.html, "Commands": the GX command ids 0-5.
const char* const kGxNames[] = {"RequestDMA",      "ProcessCommandList", "MemoryFill",
                                "DisplayTransfer", "TextureCopy",        "FlushCacheRegions"};

char g_line[200];  // the FAIL or STOP line

__attribute__((format(printf, 1, 2))) bool bad(const char* format, ...) {
  va_list args;
  va_start(args, format);
  vsnprintf(g_line, sizeof g_line, format, args);
  va_end(args);
  return false;
}

uint32_t u32(const uint8_t* p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return v;
}

// A record that the last GX command causes and that must come next.
struct Expected {
  uint32_t type, addr, size;
};

struct State {
  uint8_t* vram = nullptr;
  uint8_t* linear = nullptr;
  pica::Gpu gpu;
  Expected expected[3];
  int expect_next = 0, expect_end = 0;
  uint32_t gx = 0;  // the GX command whose records are expected
};

// The frame record at `frame` (its header included, `size` bytes): every record's type and size
// as docs/pica-capture.md allows them, the count in the header, and an FBINFO last.
bool check_frame(const uint8_t* frame, uint32_t size, uint32_t k) {
  if (size < 16 || u32(frame) != kFrameMagic || u32(frame + 4) != k || u32(frame + 8) != size)
    return bad("frame %u: the frame header is not \"FRAM\", %u, %u bytes", k, k, size);
  uint32_t count = 0, last = 0;
  for (uint32_t p = 16; p < size; ++count) {
    const uint32_t left = size - p;
    const uint32_t type = left >= 8 ? u32(frame + p) : 0, rsize = left >= 8 ? u32(frame + p + 4) : 0;
    if (left < 8 || rsize < 8 || rsize % 4 != 0 || rsize > left)
      return bad("frame %u record %u: size %u", k, count, rsize);
    if (type == kGx && rsize != 40) return bad("frame %u record %u: GX of %u bytes", k, count, rsize);
    if (type == kList || type == kMemory) {
      const uint64_t n = rsize >= 16 ? u32(frame + p + 12) : 0, pad = (4 - n % 4) % 4;
      if (rsize < 16 || rsize != 16 + n + pad || (type == kList && (n == 0 || n % 8 != 0)))
        return bad("frame %u record %u: %s of %u bytes holds %u bytes", k, count,
                   type == kList ? "LIST" : "MEMORY", rsize, uint32_t(n));
      for (uint64_t i = 16 + n; i < rsize; ++i)
        if (frame[p + i] != 0) return bad("frame %u record %u: padding is not zero", k, count);
    }
    if (type == kFbInfo && rsize != 8 + kFbInfoBytes)
      return bad("frame %u record %u: FBINFO of %u bytes", k, count, rsize);
    if (type < kGx || type > kFbInfo) return bad("frame %u record %u: unknown type %u", k, count, type);
    last = type;
    p += rsize;
  }
  if (count != u32(frame + 12))
    return bad("frame %u: the header says %u records, it holds %u", k, u32(frame + 12), count);
  if (last != kFbInfo) return bad("frame %u: does not end with an FBINFO record", k);
  return true;
}

// The record's place in our memory image, or nullptr (VRAM and the linear heap only).
uint8_t* place(State& s, uint32_t addr, uint32_t size) {
  if (addr >= kVramBase && addr - kVramBase <= kVramSize && size <= kVramSize - (addr - kVramBase))
    return s.vram + (addr - kVramBase);
  if (addr >= kLinearBase && addr - kLinearBase <= kLinearSize &&
      size <= kLinearSize - (addr - kLinearBase))
    return s.linear + (addr - kLinearBase);
  return nullptr;
}

// One record. Returns false with g_line set: *stop tells a STOP line from a FAIL.
bool act(State& s, const uint8_t* r, uint32_t k, uint32_t index, bool* stop) {
  const uint32_t type = u32(r), addr = u32(r + 8), size = u32(r + 12);
  const bool expecting = s.expect_next < s.expect_end;
  const Expected* want = expecting ? &s.expected[s.expect_next] : nullptr;
  const char* gx = s.gx < 6 ? kGxNames[s.gx] : "";
  if (type == kGx || type == kFbInfo) {
    if (expecting)
      return bad("frame %u record %u: GX %s is not followed by the records it causes", k, index, gx);
    if (type == kFbInfo) return true;
    uint32_t w[8];
    memcpy(w, r + 8, sizeof w);
    s.gx = w[0] & 0xFF;
    s.expect_next = s.expect_end = 0;
    *stop = true;
    if (s.gx == 0) {  // RequestDMA: word 2 the destination, word 3 the size
      s.expected[s.expect_end++] = {kMemory, w[2], w[3]};
    } else if (s.gx == 1) {  // ProcessCommandList: word 1 the address, 2 the size, 3 gas update
      if (w[3] != 0) return bad("pica: STOP GX ProcessCommandList gas update frame %u", k);
      s.expected[s.expect_end++] = {kList, w[1], w[2]};
    } else if (s.gx == 5) {  // FlushCacheRegions: three (address, size), up to the first size 0
      for (int b = 0; b < 3 && w[2 + 2 * b] != 0; ++b)
        s.expected[s.expect_end++] = {kMemory, w[1 + 2 * b], w[2 + 2 * b]};
    } else if (s.gx < 6) {
      return bad("pica: STOP GX %s frame %u", kGxNames[s.gx], k);
    } else {
      return bad("pica: STOP GX 0x%02X frame %u", s.gx, k);
    }
    *stop = false;
    return true;
  }
  // Every MEMORY record is applied where it stands, in recording order, whatever caused it: the
  // next one the last GX command announced is checked off, any other is memory the GPU sees from
  // now on (FlushDataCache; bytes the game changed without a flush, which the recorder writes
  // before the GX command that reads them, ledger A111; anything else it may add).
  // A LIST must be the one ProcessCommandList announced; only MEMORY records may come before it.
  const bool matches =
      want != nullptr && want->type == type && want->addr == addr && want->size == size;
  if (matches) ++s.expect_next;
  if (type == kList) {
    if (want == nullptr)
      return bad("frame %u record %u: a LIST that no ProcessCommandList announced", k, index);
    if (!matches)
      return bad("frame %u record %u: LIST 0x%08X+0x%X, but GX %s names %s 0x%08X+0x%X", k, index,
                 addr, size, gx, want->type == kList ? "LIST" : "MEMORY", want->addr, want->size);
    const pica::Status& st =
        s.gpu.submit_list(reinterpret_cast<const uint32_t*>(r + 16), size / 4);
    if (st.stop == pica::Stop::kNone) return true;
    *stop = true;
    pica::format_stop(st, g_line, sizeof g_line);
    return false;
  }
  uint8_t* to = place(s, addr, size);
  if (to == nullptr) {
    *stop = true;
    return bad("pica: STOP MEMORY 0x%08X+0x%X outside VRAM and the linear heap frame %u", addr,
               size, k);
  }
  memcpy(to, r + 16, size);
  return true;
}

// The whole replay; false with g_line set, *stop as in act().
bool run(State& s, FILE* data, FILE* index, uint32_t* frames, bool* stop) {
  uint8_t head[16];
  if (fread(head, 1, 16, data) != 16 || memcmp(head, "PICACAP", 8) != 0 || u32(head + 8) != kVersion ||
      u32(head + 12) != 16)
    return bad("capture.bin: the header is not \"PICACAP\", version 1, first frame at 16");
  if (fread(head, 1, 16, index) != 16 || memcmp(head, "PICAIDX", 8) != 0 || u32(head + 8) != kVersion ||
      u32(head + 12) != 16)
    return bad("index.bin: the header is not \"PICAIDX\", version 1, 16 bytes per entry");
  if (fseek(data, 0, SEEK_END) != 0) return bad("capture.bin: cannot seek");
  const uint64_t data_size = uint64_t(ftell(data));
  uint64_t at = 16;
  uint8_t* frame = nullptr;
  bool ok = true;
  uint32_t k = 0;
  for (uint8_t entry[16]; ok; ++k) {
    const size_t got = fread(entry, 1, 16, index);
    if (got == 0 && k > 0) break;
    if (got != 16) {
      ok = bad(k == 0 ? "index.bin: no frame was recorded" : "index.bin: entry %u is cut", k);
      break;
    }
    const uint32_t size = u32(entry + 4);
    const uint64_t offset = u32(entry + 8) | uint64_t(u32(entry + 12)) << 32;
    if (u32(entry) != k) ok = bad("index.bin: entry %u names frame %u", k, u32(entry));
    else if (offset != at)
      ok = bad("frame %u: index offset 0x%llX, the frame before ends at 0x%llX", k,
               (unsigned long long)offset, (unsigned long long)at);
    else if (size < 16 || size > data_size - at)
      ok = bad("frame %u: %u bytes do not fit in capture.bin", k, size);
    if (!ok) break;
    // Whole frames only: a frame record is read, then checked, then replayed.
    uint8_t* grown = static_cast<uint8_t*>(realloc(frame, size));
    if (grown == nullptr) {
      ok = bad("frame %u: out of memory", k);
      break;
    }
    frame = grown;
    if (fseek(data, long(at), SEEK_SET) != 0 || fread(frame, 1, size, data) != size) {
      ok = bad("frame %u: cannot read capture.bin", k);
      break;
    }
    ok = check_frame(frame, size, k);
    s.gpu.begin_frame(k);
    for (uint32_t p = 16, n = 0; ok && p < size; p += u32(frame + p + 4), ++n)
      ok = act(s, frame + p, k, n, stop);
    if (ok && s.expect_next < s.expect_end)
      ok = bad("frame %u: GX %s is not followed by the records it causes", k, kGxNames[s.gx]);
    at += size;
  }
  free(frame);
  *frames = k;
  return ok;
}

}  // namespace

int replay(const char* dir) {
  char path[4096];
  snprintf(path, sizeof path, "%s/capture.bin", dir);
  FILE* data = fopen(path, "rb");
  snprintf(path, sizeof path, "%s/index.bin", dir);
  FILE* index = fopen(path, "rb");
  State s;
  s.vram = static_cast<uint8_t*>(calloc(kVramSize, 1));
  s.linear = static_cast<uint8_t*>(calloc(kLinearSize, 1));
  targets::Targets targets(s.vram);
  s.gpu.set_renderer(&targets);
  uint32_t frames = 0;
  bool stop = false, ok = false;
  if (data == nullptr || index == nullptr)
    bad("%s: cannot open capture.bin and index.bin", dir);
  else if (s.vram == nullptr || s.linear == nullptr)
    bad("out of memory");
  else
    ok = run(s, data, index, &frames, &stop);
  if (data != nullptr) fclose(data);
  if (index != nullptr) fclose(index);
  int code = 2;
  if (ok || stop) {
    printf("pica-replay: memory VRAM crc32 %08X linear heap crc32 %08X\n",
           png::crc32(s.vram, kVramSize), png::crc32(s.linear, kLinearSize));
    if (ok) printf("pica: END after %u frames\n", frames);
    else printf("%s\n", g_line);
    code = ok ? 0 : 3;
  } else {
    printf("pica-replay: FAIL %s\n", g_line);
  }
  free(s.vram);
  free(s.linear);
  return code;
}
