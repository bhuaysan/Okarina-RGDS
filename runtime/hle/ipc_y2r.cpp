// The YUV-to-RGB converter "y2r:u" (round 135). Command headers: docs/reference/Camera Services
// - 3dbrew.html, section y2r:u; request and reply of each command: its own saved page,
// Y2R_<command> - 3dbrew.html. The game opens it on its wake-up from the Home Menu (the
// main loop's HOME handler sub_0031BEBC, through 0x002DB3B8, unless it is open already) and
// closes it at the next HOME (0x002DB500). Its movie player (a Sheikah stone's vision) opens it
// too and sets up the transfer-end event (sub_004934D0). Only what the game's own run has asked
// for is answered.
// HLE-STATUS [y2r:u] partial: PingProcess, DriverInitialize, DriverFinalize, SetTransferEndInterrupt, GetTransferEndEvent, StopConversion, IsBusyConversion (never busy), the settings SetInputFormat, SetOutputFormat, SetRotation, SetBlockAlignment, SetInputLineWidth, SetInputLines, SetStandardCoefficient, SetAlpha, SetSendingY/U/V, SetReceiving (stored, values checked, buffers checked as guest memory); no conversion; savestate: stored
#include "ipc.h"
#include "state.h"

#include <string.h>

#include "handles.h"
#include "svc_handlers.h"
#include "threads.h"

namespace {
bool g_driver = false;   // DriverInitialize was answered and DriverFinalize has not come yet
bool g_end_interrupt = false;   // SetTransferEndInterrupt: signal the event when a transfer ends
// GetTransferEndEvent: the event y2r signals at a transfer's end, made by the first request. y2r
// keeps one reference to it, as DSP does to its semaphore event.
KObject* g_end_event = nullptr;
// The settings the Set* commands leave for StartConversion; kStateNone in a field none has set.
StateY2rSettings g_set = [] {
  StateY2rSettings s;
  memset(&s, 0xFF, sizeof s);
  return s;
}();

// The enums' last values (docs/reference/Camera Services - 3dbrew.html, section y2r:u: InputFormat
// 0-4, OutputFormat 0-3, Rotation 0-3, BlockAlignment 0-1, StandardCoefficient 0-3).
constexpr uint32_t kInputFormatMax = 4, kOutputFormatMax = 3, kRotationMax = 3,
                   kBlockAlignmentMax = 1, kCoefficientMax = 3;

// The guest bytes a transfer of `t.size` bytes covers: `unit` bytes, then `gap` bytes skipped,
// and so on; the last unit has no gap after it. 0 when the transfer is not one (size or unit 0,
// a negative gap, or more than 4 GiB).
// ASSUMPTION: Transfer Unit and Transfer Stride (docs/reference/Y2R_SetSendingY - 3dbrew.html)
// are the bytes moved in one go and the bytes skipped after them: the game sends the Y plane of
// a w-wide picture in a buffer of rows `stride` apart with unit w and "stride" stride - w, and
// receives 8 rows of a 512-wide texture of 8x8 tiles at a time with unit w x bpp x 8 and "stride"
// (512 - w) x bpp x 8 (sub_0049FD00); flips if a Y2R is seen to read rows that far apart instead.
uint64_t transfer_span(const StateY2rTransfer& t) {
  const int32_t unit = int16_t(t.unit), gap = int16_t(t.gap);
  if (t.size == 0 || unit <= 0 || gap < 0) return 0;
  const uint64_t full = t.size / uint32_t(unit), rest = t.size % uint32_t(unit);
  const uint64_t span = full * uint64_t(unit + gap) + rest - (rest == 0 ? uint32_t(gap) : 0);
  return span <= 0xFFFFFFFFull ? span : 0;
}
// Whether `t` is a transfer into guest memory (writable for the output), or not set at all; with
// `ranges`, a load's check, into a state's ranges instead.
bool transfer_ok(const StateY2rTransfer& t, bool out, const StateRange* ranges = nullptr,
                 uint32_t ranges_n = 0) {
  if (t.addr == kStateNone && t.size == kStateNone && t.unit == kStateNone && t.gap == kStateNone)
    return true;
  const uint64_t span = transfer_span(t);
  if (span == 0) return false;
  if (ranges != nullptr) return state_range_ok(ranges, ranges_n, t.addr, uint32_t(span), out);
  return guest_range_ok(t.addr, uint32_t(span)) &&
         (!out || guest_range_writable(t.addr, uint32_t(span)));
}
// SetSendingY/U/V and SetReceiving: words 1-4 address, size, s16 unit, s16 stride; word 5 the
// handle descriptor (0: one handle, copied) and word 6 the process, the game's own (0xFFFF8001).
void set_transfer(const uint32_t* cmd, const char* name, StateY2rTransfer* to, bool out) {
  if (cmd[5] != 0 || cmd[6] != kHandleCurrentProcess)
    hle_stop("y2r:u %s for process handle 0x%08x (descriptor 0x%08x)", name, unsigned(cmd[6]),
             unsigned(cmd[5]));
  const StateY2rTransfer t = {cmd[1], cmd[2], cmd[3] & 0xFFFF, cmd[4] & 0xFFFF};
  if (transfer_span(t) == 0)
    hle_stop("y2r:u %s 0x%x bytes, unit %d, stride %d", name, unsigned(t.size),
             int(int16_t(t.unit)), int(int16_t(t.gap)));
  if (!transfer_ok(t, out))
    hle_stop("y2r:u %s at 0x%08x, 0x%llx bytes: not %sguest memory", name, unsigned(t.addr),
             (unsigned long long)transfer_span(t), out ? "writable " : "");
  *to = t;
}
// A Set* command of one word: a value up to `max` (an s16 when `s16`), stored in *to; the reply
// is the result.
void set_word(uint32_t* cmd, const char* name, uint32_t min, uint32_t max, bool s16, uint32_t* to) {
  const int32_t v = s16 ? int32_t(int16_t(cmd[1] & 0xFFFF)) : int32_t(cmd[1]);
  if (v < int32_t(min) || v > int32_t(max)) hle_stop("y2r:u %s %d", name, int(v));
  *to = uint32_t(v);
  cmd[0] = ipc_header(cmd[0] >> 16, 1, 0);
  cmd[1] = 0;   // result
}
}

void y2r_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x002A0000:  // PingProcess (docs/reference/Y2R_PingProcess - 3dbrew.html)
      // No words; reply word 2 "u8, Connected Number". The game asks right after opening the
      // service (0x0047DE3C from 0x002DB454), reads the byte, and goes on to DriverInitialize
      // only when it is 0 or 1 (0x002DB4A0-0x002DB4A8); otherwise it closes the session again.
      // ASSUMPTION: the Connected Number counts the processes connected to y2r, here only the
      // game: 1; flips if a 3DS is seen to answer an application's ping otherwise.
      cmd[0] = ipc_header(0x2A, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = 1;               // Connected Number
      return;
    case 0x002B0000:  // DriverInitialize (docs/reference/Y2R_DriverInitialize - 3dbrew.html)
      // No words; the reply is the result. The game sends it after the ping (0x0047DEAC from
      // 0x002DB4C8) and marks the service open on success. Nothing is converted here: no state
      // but the flag.
      if (g_driver) hle_stop("y2r:u DriverInitialize twice");
      g_driver = true;
      cmd[0] = ipc_header(0x2B, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x002C0000:  // DriverFinalize (docs/reference/Y2R_DriverFinalize - 3dbrew.html)
      // No words; the reply is the result. The game sends it before it closes the session at
      // HOME (0x0047DE7C from 0x002DB518).
      if (!g_driver) hle_stop("y2r:u DriverFinalize before DriverInitialize");
      g_driver = false;
      cmd[0] = ipc_header(0x2C, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x000D0040:  // SetTransferEndInterrupt (docs/reference/Y2R_SetTransferEndInterrupt - 3dbrew.html)
      // Word 1 "u8, 0 = Disable, 1 = Enable". The game enables it right after DriverInitialize
      // (0x004A40E8 from 0x002C1AB4, sub_004934D0) and again before every conversion
      // (sub_0049FD00); it then waits on the transfer-end event.
      if ((cmd[1] & 0xFF) > 1) hle_stop("y2r:u SetTransferEndInterrupt %u", unsigned(cmd[1] & 0xFF));
      g_end_interrupt = (cmd[1] & 0xFF) == 1;
      cmd[0] = ipc_header(0x0D, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x000F0000:  // GetTransferEndEvent (docs/reference/Y2R_GetTransferEndEvent - 3dbrew.html)
      // No words; reply word 3 "Event Handle" (word 2 the handle descriptor, a copy: 0, as the
      // other services' event replies). The game asks once after DriverInitialize
      // (sub_00497DC8 from sub_004934D0), closes a handle it had, keeps the new one and clears the
      // event (svc ClearEvent); it clears it again before each conversion (sub_0049FD00) and
      // waits on it after StartConversion (sub_004983EC).
      // ASSUMPTION: the event is STICKY; flips if the game is seen to wait on it twice for one
      // conversion without a ClearEvent between (its explicit clears suggest STICKY).
      if (g_end_event == nullptr) {
        g_end_event = object_new(ObjKind::event);
        g_end_event->a = kResetSticky;
        object_retain(g_end_event);
      }
      cmd[0] = ipc_header(0x0F, 1, 2);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // handle descriptor: one handle, copied
      cmd[3] = handle_open(g_end_event);
      return;
    case 0x00270000:  // StopConversion (docs/reference/Y2R_StopConversion - 3dbrew.html)
      // No words; the reply is the result. The game stops before setting up each conversion
      // (0x004A3F68 from sub_0049FD00) and then asks IsBusyConversion until it is 0. A
      // conversion here runs whole inside StartConversion, so none is ever under way.
      cmd[0] = ipc_header(0x27, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00280000:  // IsBusyConversion (docs/reference/Y2R_IsBusyConversion - 3dbrew.html)
      // No words; reply word 2 "u8, 0 = Not Busy, 1 = Busy". The game loops on it after
      // StopConversion (0x004A4014 from sub_0049FD00) until it reads 0. Never busy here: a
      // conversion is done when StartConversion's reply is written.
      cmd[0] = ipc_header(0x28, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // not busy
      return;
    // The settings, in the order the game sends them before each conversion (sub_0049FD00,
    // through the wrappers at 0x004A3D7C-0x004A4124). Each request is the header and one word
    // (the command's page); the reply is the result. A value outside its enum or range stops.
    case 0x00010040:  // SetInputFormat (docs/reference/Y2R_SetInputFormat - 3dbrew.html); game: 1
      set_word(cmd, "SetInputFormat", 0, kInputFormatMax, false, &g_set.input_format);
      return;
    case 0x00030040:  // SetOutputFormat (docs/reference/Y2R_SetOutputFormat - 3dbrew.html); 1
      set_word(cmd, "SetOutputFormat", 0, kOutputFormatMax, false, &g_set.output_format);
      return;
    case 0x00050040:  // SetRotation (docs/reference/Y2R_SetRotation - 3dbrew.html); 0
      set_word(cmd, "SetRotation", 0, kRotationMax, false, &g_set.rotation);
      return;
    case 0x00070040:  // SetBlockAlignment (docs/reference/Y2R_SetBlockAlignment - 3dbrew.html); 1
      set_word(cmd, "SetBlockAlignment", 0, kBlockAlignmentMax, false, &g_set.block_alignment);
      return;
    case 0x001A0040:  // SetInputLineWidth (docs/reference/Y2R_SetInputLineWidth - 3dbrew.html)
      // "s16, Line Width"; the converter's width is in 8-pixel units, 8-1016 (docs/reference/3DS
      // Video Y2R - gbatek.html, Y2R_WIDTH): another width stops.
      set_word(cmd, "SetInputLineWidth", 8, 1016, true, &g_set.line_width);
      if (g_set.line_width % 8 != 0)
        hle_stop("y2r:u SetInputLineWidth %u", unsigned(g_set.line_width));
      return;
    case 0x001C0040:  // SetInputLines (docs/reference/Y2R_SetInputLines - 3dbrew.html)
      // "s16, Lines"; the converter's height is 1-1023 (gbatek, Y2R_HEIGHT).
      set_word(cmd, "SetInputLines", 1, 1023, true, &g_set.lines);
      return;
    case 0x00200040:  // SetStandardCoefficient (docs/reference/Y2R_SetStandardCoefficient -
                      // 3dbrew.html); the game: 2
      set_word(cmd, "SetStandardCoefficient", 0, kCoefficientMax, false, &g_set.coefficient);
      return;
    case 0x00220040:  // SetAlpha (docs/reference/Y2R_SetAlpha - 3dbrew.html); 0xFF
      // "s16, Alpha"; the register keeps 8 bits (gbatek, Y2R_ALPHA): a value above 0xFF stops.
      set_word(cmd, "SetAlpha", 0, 0xFF, true, &g_set.alpha);
      return;
    case 0x00100102:  // SetSendingY (docs/reference/Y2R_SetSendingY - 3dbrew.html)
      set_transfer(cmd, "SetSendingY", &g_set.y, false);
      cmd[0] = ipc_header(0x10, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00110102:  // SetSendingU (docs/reference/Y2R_SetSendingU - 3dbrew.html)
      set_transfer(cmd, "SetSendingU", &g_set.u, false);
      cmd[0] = ipc_header(0x11, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00120102:  // SetSendingV (docs/reference/Y2R_SetSendingV - 3dbrew.html)
      set_transfer(cmd, "SetSendingV", &g_set.v, false);
      cmd[0] = ipc_header(0x12, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00180102:  // SetReceiving (docs/reference/Y2R_SetReceiving - 3dbrew.html)
      set_transfer(cmd, "SetReceiving", &g_set.out, true);
      cmd[0] = ipc_header(0x18, 1, 0);
      cmd[1] = 0;               // result
      return;
    default:
      hle_stop("service y2r:u command 0x%08x", unsigned(cmd[0]));
  }
}

// --- savestates (state.h, docs/savestate.md): the driver's flag, the transfer-end flag, the
// transfer-end event (y2r's own reference, as an index) and the settings --------------------
void y2r_state_account() { object_account(g_end_event); }
void y2r_state_save(StateY2r* s, StateY2rConv* e) {
  s->driver = g_driver;
  e->end_interrupt = g_end_interrupt;
  e->end_event = state_index(g_end_event);
  e->settings = g_set;
}
const char* y2r_state_check(const StateY2r& s, const StateY2rConv& e, const StateObject* objects,
                            uint32_t n, const StateRange* ranges, uint32_t ranges_n) {
  // The flags are bools; the event, made STICKY by GetTransferEndEvent, if there is one; each
  // setting unset or a value its command takes, each transfer unset or in the state's memory.
  const StateY2rSettings& t = e.settings;
  auto in = [](uint32_t v, uint32_t lo, uint32_t hi) {
    return v == kStateNone || (v >= lo && v <= hi);
  };
  const bool set_ok = in(t.input_format, 0, kInputFormatMax) &&
                      in(t.output_format, 0, kOutputFormatMax) && in(t.rotation, 0, kRotationMax) &&
                      in(t.block_alignment, 0, kBlockAlignmentMax) &&
                      in(t.line_width, 8, 1016) &&
                      (t.line_width == kStateNone || t.line_width % 8 == 0) &&
                      in(t.lines, 1, 1023) && in(t.coefficient, 0, kCoefficientMax) &&
                      in(t.alpha, 0, 0xFF) && transfer_ok(t.y, false, ranges, ranges_n) &&
                      transfer_ok(t.u, false, ranges, ranges_n) &&
                      transfer_ok(t.v, false, ranges, ranges_n) &&
                      transfer_ok(t.out, true, ranges, ranges_n);
  const bool ok = set_ok && s.driver <= 1 && e.end_interrupt <= 1 &&
                  state_index_ok(e.end_event, objects, n, ObjKind::event) &&
                  (e.end_event == kStateNone || objects[e.end_event].a == kResetSticky);
  return ok ? nullptr : "the y2r:u record is malformed";
}
void y2r_state_load(const StateY2r& s, const StateY2rConv& e, KObject* const* objects) {
  g_driver = s.driver != 0;
  g_end_interrupt = e.end_interrupt != 0;
  g_end_event = state_object(e.end_event, objects);
  g_set = e.settings;
}
