// The input service "hid:USER" (docs/overnight/046-hid-shared-memory.md). Command headers:
// docs/reference/HID Services - 3dbrew.html; request and reply of each command: its own saved
// page, HID_<command> - 3dbrew.html; the shared memory: HID Shared Memory - 3dbrew.html. Real
// input comes from the app through the boundary (round 082, ledger A177). Without
// --input-script and without --boundary nothing writes the shared memory, so it reads as no
// button pressed, the circle pad centred and no touch (ledger A66); with the script, the PAD
// section is written at each frame (the owner's rule D12, ledger A81); with the boundary and no
// script, the PAD and touch sections from the app's latest sample. Only what the game's own run
// has asked for is answered.
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../shared/boundary.h"
#include "handles.h"
#include "ipc.h"

#include "svc_handlers.h"
#include "threads.h"

namespace {

// GetIPCHandles: the shared memory block and the five events, made by the first request. HID
// keeps one reference to each, as GSP does to its block: the input side will write the block
// and signal the events.
KObject* g_shared = nullptr;
KObject* g_events[5] = {};

// HID Shared Memory gives the layout's size as 0x2B0; a block is whole pages, and the game
// reserves one page for it (0x0030DCE8-0x0030DD00, the size 0x2B0 from 0x0041B628).
constexpr uint32_t kSharedSize = 0x1000;

// The gyroscope's calibration is the console's own; none is read from a console here, so these
// are chosen "ideal" values (ledger A67; docs/overnight/048-hid-gyroscope-calibration.md). The
// game computes, per axis, (positive - negative unit point) * (1/936), its constant at
// 0x004367CC, and divides the coefficient by it (0x004366C8-0x004367A8): with the unit points
// +468 and -468 that factor is exactly 1.0, so the game's per-axis rate is the coefficient
// itself. The coefficient 1/16 (exact in binary) makes 16 raw units one degree per second.
constexpr int16_t kUnitPoint = 468;
constexpr float kRawToDps = 0.0625f;
// GyroscopeLowCalibrateParam: nine s16 at offsets 0x0-0x10, in the page's order x, z, y, each
// as zero point, positive unit point, negative unit point; reply words 2-6 (20 bytes), so the
// last halfword is padding, zero.
constexpr int16_t kCalibrate[10] = {0, kUnitPoint, -kUnitPoint, 0, kUnitPoint, -kUnitPoint,
                                    0, kUnitPoint, -kUnitPoint, 0};

// --input-script: from frame g_script[i].frame on, the buttons g_script[i].pad are held and the
// circle pad stands at g_script[i].cpad, until the next line's frame (ledger A81, A198).
// g_script_count 0: no script, nothing is written.
struct ScriptLine {
  uint32_t frame, pad, cpad;
};
// The lines are as many as the file holds (round 113: the 256 of round 056 were only an array's
// size); the file itself is refused from kScriptMax bytes on.
constexpr size_t kScriptMax = 1 << 20;
ScriptLine* g_script = nullptr;
uint32_t g_script_count = 0, g_script_next = 0;
uint32_t g_pad = 0;           // the buttons held now
uint32_t g_cpad = 0;          // the circle pad now: X in bits 0-15, Y in 16-31 (s16 each)
uint32_t g_entry_pad = 0;     // the PAD state of the entry written last, bits 28-31 included
uint32_t g_pad_updates = 0;   // PAD entries written so far
// --boundary (round 082): the touch of the app's last sample and whether one was taken, for the
// log line that names every change; the circle pad's for its own line (round 096).
uint32_t g_app_touch_xy = 0, g_app_touch_down = 0, g_app_cpad = 0;
bool g_app_seen = false;

// HID Shared Memory, "PAD State": bits 0-11 are these buttons, in this order.
constexpr const char* kButtons[12] = {"A",  "B",    "SELECT", "START", "RIGHT", "LEFT",
                                      "UP", "DOWN", "R",      "L",     "X",     "Y"};

// HID Shared Memory, entry +0xC: "The range for these fields is approximately: -0x9C
// (bottom/left) - 0x9C(top/right)"; a script value outside it is refused, and so is an app's
// (boundary::kCpadMax, the same value: round 096).
constexpr int32_t kCpadMax = 0x9C;
static_assert(kCpadMax == boundary::kCpadMax);

// One coordinate of " CPAD <x> <y>": an optional '-' and 1 to 3 decimal digits, at most kCpadMax
// in size. On success *p is past it.
bool script_coordinate(const char** p, const char* end, int32_t* v) {
  const char* q = *p;
  const bool negative = q < end && *q == '-';
  if (negative) ++q;
  int32_t n = 0, digits = 0;
  for (; q < end && *q >= '0' && *q <= '9' && digits < 4; ++q, ++digits) n = n * 10 + (*q - '0');
  if (digits == 0 || digits > 3 || n > kCpadMax) return false;
  *v = negative ? -n : n;
  *p = q;
  return true;
}

// One line of the script, [p, end): "<frame> <buttons>", the frame a decimal from 1 to
// 999999999, the buttons "none" or names of kButtons joined by '+', each at most once; then,
// optionally, " CPAD <x> <y>" (round 085): the circle pad's X and Y in the units of the PAD
// entry's +0xC field, each from -kCpadMax to kCpadMax. A line without it centres the pad (0, 0).
bool script_line(const char* p, const char* end, uint32_t* frame, uint32_t* pad, uint32_t* cpad) {
  uint32_t n = 0, digits = 0;
  for (; p < end && *p >= '0' && *p <= '9' && digits < 10; ++p, ++digits)
    n = n * 10 + uint32_t(*p - '0');
  if (digits == 0 || digits > 9 || n == 0 || p == end || *p != ' ') return false;
  *frame = n;
  *pad = 0;
  *cpad = 0;
  ++p;
  // The buttons end at the line's end or at the space before "CPAD".
  const char* buttons_end = static_cast<const char*>(memchr(p, ' ', size_t(end - p)));
  if (buttons_end == nullptr) buttons_end = end;
  if (buttons_end != end) {
    const char* c = buttons_end;
    int32_t x = 0, y = 0;
    if (end - c < 6 || memcmp(c, " CPAD ", 6) != 0) return false;
    c += 6;
    if (!script_coordinate(&c, end, &x) || c == end || *c++ != ' ' ||
        !script_coordinate(&c, end, &y) || c != end)
      return false;
    *cpad = (uint32_t(x) & 0xFFFF) | uint32_t(y) << 16;
  }
  end = buttons_end;
  if (end - p == 4 && memcmp(p, "none", 4) == 0) return true;
  for (;;) {
    const char* q = p;
    while (q < end && *q != '+') ++q;
    const size_t length = size_t(q - p);
    uint32_t bit = 0;
    while (bit < 12 && (strlen(kButtons[bit]) != length || memcmp(p, kButtons[bit], length) != 0))
      ++bit;
    if (bit == 12 || (*pad >> bit & 1) != 0) return false;
    *pad |= 1u << bit;
    if (q == end) return true;
    p = q + 1;
  }
}

// HID Shared Memory, "PAD State": bit 28 "Circle pad right (X >= 41)", 29 "left (X <= -41)", 30
// "up (Y >= 41)", 31 "down (Y <= -41)"; "Bit28-31 only apply to the PAD fields in the array
// entries" (ledger A199).
uint32_t cpad_bits(uint32_t cpad) {
  const int32_t x = int16_t(cpad & 0xFFFF), y = int16_t(cpad >> 16);
  return (x >= 41 ? 1u << 28 : 0) | (x <= -41 ? 1u << 29 : 0) | (y >= 41 ? 1u << 30 : 0) |
         (y <= -41 ? 1u << 31 : 0);
}

}  // namespace

bool hid_input_script_set(const char* path, const char** why) {
  *why = "cannot read the file, or it is not smaller than 1048576 bytes";
  char* text = static_cast<char*>(malloc(kScriptMax));
  if (text == nullptr) return false;
  const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) return false;
  size_t size = 0;
  for (;;) {
    const ssize_t n = read(fd, text + size, kScriptMax - size);
    if (n < 0) size = kScriptMax;   // a read error refuses the file, as one too large
    if (n <= 0 || (size += size_t(n)) == kScriptMax) break;
  }
  close(fd);
  if (size >= kScriptMax) return false;
  // At most one line per line break, and one after the last.
  size_t lines = 1;
  for (size_t i = 0; i < size; ++i) lines += text[i] == '\n';
  g_script = static_cast<ScriptLine*>(malloc(lines * sizeof(ScriptLine)));
  if (g_script == nullptr) return false;
  // Lines end with '\n'; empty lines and lines that start with '#' are skipped.
  *why = "a line is not \"<frame> <buttons>\" with rising frames";
  for (const char* p = text; p < text + size;) {
    const char* end = static_cast<const char*>(memchr(p, '\n', size_t(text + size - p)));
    if (end == nullptr) end = text + size;
    if (end != p && *p != '#') {
      uint32_t frame = 0, pad = 0, cpad = 0;
      if (!script_line(p, end, &frame, &pad, &cpad) ||
          (g_script_count != 0 && frame <= g_script[g_script_count - 1].frame))
        return false;
      g_script[g_script_count++] = {frame, pad, cpad};
    }
    p = end + 1;
  }
  free(text);
  *why = "the script has no line";
  return g_script_count != 0;
}

uint32_t hid_input_frame(uint32_t frame, uint64_t ticks, KObject** events) {
  if (g_shared == nullptr || g_shared->b == 0) return 0;
  // The source of this frame's input: the script when there is one (D12: it stays the test
  // tool, and a run with both reads nothing from the app), else the app's latest sample through
  // the boundary (round 082, ledger A177), else none: nothing is written (A66).
  uint32_t touch_xy = 0, touch_down = 0;
  bool app = false;
  if (g_script_count != 0) {
    while (g_script_next < g_script_count && g_script[g_script_next].frame <= frame) {
      g_pad = g_script[g_script_next].pad;
      g_cpad = g_script[g_script_next++].cpad;
    }
  } else {
    // pad: this frame's buttons, the latch applied (boundary::take_input, round 096): a
    // button pressed and released since the last frame is pressed in this one.
    uint32_t pad = 0, latched = 0, cpad = 0;
    if (!capture_boundary_input(&pad, &latched, &touch_xy, &touch_down, &cpad)) return 0;
    // The app writes only the twelve buttons and a pixel of the 320x240 bottom screen
    // (boundary.h, "Input"); anything else is a broken app, stopped by name, never passed on.
    const uint32_t x = touch_xy & 0xFFFF, y = touch_xy >> 16;
    if (((pad | latched) & ~0xFFFu) != 0 || touch_down > 1 || (touch_down == 0 && touch_xy != 0) ||
        x >= 320 || y >= 240)
      hle_stop("boundary input: pad 0x%08x touch %u at (%u, %u) is not a sample the app writes",
               unsigned(pad | latched), unsigned(touch_down), unsigned(x), unsigned(y));
    // The circle pad: within the range the script's CPAD has (round 096), else stopped by name.
    const int32_t cx = int16_t(cpad & 0xFFFF), cy = int16_t(cpad >> 16);
    if (cx < -kCpadMax || cx > kCpadMax || cy < -kCpadMax || cy > kCpadMax)
      hle_stop("boundary input: circle pad (%d, %d) is not a sample the app writes", int(cx),
               int(cy));
    if (!g_app_seen || pad != g_pad || touch_xy != g_app_touch_xy ||
        touch_down != g_app_touch_down)
      fprintf(stderr, "guest: input frame %u pad 0x%03x touch %s %u %u\n", unsigned(frame),
              unsigned(pad), touch_down != 0 ? "down" : "up", unsigned(x), unsigned(y));
    if (cpad != g_app_cpad)   // centred from the start: a line only once the stick moves
      fprintf(stderr, "guest: input frame %u cpad %d %d\n", unsigned(frame), int(cx), int(cy));
    g_pad = pad, g_app_touch_xy = touch_xy, g_app_touch_down = touch_down, g_app_seen = true;
    g_app_cpad = cpad;
    // The app's circle pad goes where the script's CPAD goes (round 096): one path below.
    g_cpad = cpad;
    app = true;
  }
  // HID Shared Memory, offset 0: +0 the tick of this update, +8 the one before, +0x10 the index
  // of the entry written last, +0x1C the current PAD state (the buttons only: bits 28-31 "only
  // apply to the PAD fields in the array entries"), +0x20 the raw circle pad (left 0: the page
  // gives no format and the game does not read it, A198); the entries of 0x10 bytes at +0x28,
  // index 0 first, then 1, ..., 7, then 0 again: the PAD state with the circle pad's direction
  // bits (A199), the bits that went 0 to 1 and those that went 1 to 0 since the last update, and
  // the circle pad, "the low s16 is the X coordinate, the high s16 is the Y coordinate", centred
  // 0 (the script's CPAD, round 085, or the app's stick, round 096). The game maps the block read-only
  // (A66): it is made writable here, while no guest thread runs, and read-only again before any
  // does (A81).
  uint8_t* block = reinterpret_cast<uint8_t*>(g_shared->b);
  if (mprotect(block, kSharedSize, PROT_READ | PROT_WRITE) != 0) hle_stop("HID input: mprotect");
  const uint32_t index = g_pad_updates++ % 8;
  const uint32_t pad = g_pad | cpad_bits(g_cpad), last = g_entry_pad;
  const uint32_t entry[4] = {pad, pad & ~last, last & ~pad, g_cpad};
  g_entry_pad = pad;
  memcpy(block + 0x8, block, 8);
  memcpy(block, &ticks, 8);
  memcpy(block + 0x28 + 0x10 * index, entry, sizeof entry);
  memcpy(block + 0x10, &index, 4);
  memcpy(block + 0x1C, &g_pad, 4);
  if (app) {
    // HID Shared Memory, offset 0xA8, the touch screen: +0 the tick of this update, +8 the one
    // before, +0x10 the index of the entry written last, +0x18 the raw entry (left 0: the page
    // does not give its format and the game's reader does not read it, A179), the entries of 8
    // bytes at +0x20, index 0 to 7 as for the PAD: X (u16), Y (u16), at +4 the u8 "0x1 indicates
    // that this entry contains actual data"; "all-zero when the touch-screen is not being
    // touched". The game's touch reader (0x0044B248, called with a count of 1 from 0x00436CD4)
    // reads the ticks, the index and the entry at the index (A179); X and Y are pixels of the
    // 320x240 bottom screen with (0, 0) at its top left as the app maps them (A180).
    uint8_t* touch = block + 0xA8;
    uint8_t item[8] = {};
    if (touch_down != 0) {
      memcpy(item, &touch_xy, 4);   // X in bits 0-15, Y in 16-31: the entry's +0 and +2
      item[4] = 1;
    }
    memcpy(touch + 0x8, touch, 8);
    memcpy(touch, &ticks, 8);
    memcpy(touch + 0x20 + 8 * index, item, 8);
    memcpy(touch + 0x10, &index, 4);
  }
  if (mprotect(block, kSharedSize, PROT_READ) != 0) hle_stop("HID input: mprotect");
  // HID_GetIPCHandles: the first two events are each "signaled by HID-module, when the
  // sharedmem +0(PAD/circle-pad)/+0xA8(touch-screen) region was updated".
  events[0] = g_events[0];
  events[1] = g_events[1];
  return 2;
}

void hid_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x000A0000: {  // GetIPCHandles (docs/reference/HID_GetIPCHandles - 3dbrew.html)
      // No request words. Reply: header, result, the descriptor 0x14000000 (six handles,
      // copied: IPC), the shared memory block, then the events of the PAD/touch sections (two),
      // the accelerometer, the gyroscope and the DebugPad. The game asks once (0x0041B5F0, site
      // 0x00423250), keeps words 3-8 (0x0042325C-0x00423288) and maps the block read-only.
      if (g_shared != nullptr) hle_stop("GetIPCHandles twice");
      g_shared = object_new(ObjKind::memory_block);
      g_shared->a = kSharedSize;   // a memory block's KObject::a is its size
      g_shared->c = 1;             // read-only, as the game maps it (0x0030DD28)
      object_retain(g_shared);
      cmd[0] = ipc_header(0xA, 1, 7);
      cmd[1] = 0;                  // result
      cmd[2] = 0x14000000;         // translate descriptor: six handles, copied
      cmd[3] = handle_open(g_shared);
      for (int i = 0; i < 5; ++i) {
        g_events[i] = object_new(ObjKind::event);
        g_events[i]->a = kResetOneshot;   // clear, ONESHOT: a choice, ledger A66
        object_retain(g_events[i]);
        cmd[4 + i] = handle_open(g_events[i]);
      }
      return;
    }
    case 0x00110000: {  // EnableAccelerometer (docs/reference/HID_EnableAccelerometer - 3dbrew.html)
      // No request words. Reply: header, result. The game sends it once (site 0x004370CC, from
      // 0x002FE094) and ignores the result. No sensor exists here: nothing is written (A66).
      cmd[0] = ipc_header(0x11, 1, 0);
      cmd[1] = 0;                  // result
      return;
    }
    case 0x00130000: {  // EnableGyroscopeLow (docs/reference/HID_EnableGyroscopeLow - 3dbrew.html)
      // No request words. Reply: header, result. The game sends it once (site 0x004232B4, from
      // 0x0041B8D4) and ignores the result. No sensor exists here: nothing is written (A66).
      cmd[0] = ipc_header(0x13, 1, 0);
      cmd[1] = 0;                  // result
      return;
    }
    case 0x00150000: {  // GetGyroscopeLowRawToDpsCoefficient
      // docs/reference/HID_GetGyroscopeLowRawToDpsCoefficient - 3dbrew.html: no request
      // words; reply header, result, word 2 a 32-bit float (ledger A67). The game asks once
      // (site 0x0044A590, from 0x00436724), a failure is fatal (0x00436730), and it divides by
      // the coefficient (0x00436774): it must not be zero.
      cmd[0] = ipc_header(0x15, 2, 0);
      cmd[1] = 0;                  // result
      memcpy(&cmd[2], &kRawToDps, 4);
      return;
    }
    case 0x00160000: {  // GetGyroscopeLowCalibrateParam
      // docs/reference/HID_GetGyroscopeLowCalibrateParam - 3dbrew.html: no request words;
      // reply header, result, words 2-6 the parameters (ledger A67). The game asks once
      // (site 0x0044A548, from 0x004366A4), a failure is fatal (0x004366AC), it copies 18 bytes
      // (0x0044A554-0x0044A560) and divides by each axis's positive - negative unit point.
      cmd[0] = ipc_header(0x16, 6, 0);
      cmd[1] = 0;                  // result
      memcpy(&cmd[2], kCalibrate, sizeof kCalibrate);
      return;
    }
    default:
      hle_stop("service hid:USER command 0x%08x", unsigned(cmd[0]));
  }
}
