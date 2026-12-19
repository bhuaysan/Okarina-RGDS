// The input service "hid:USER" (docs/overnight/046-hid-shared-memory.md). Command headers:
// docs/reference/HID Services - 3dbrew.html; request and reply of each command: its own saved
// page, HID_<command> - 3dbrew.html; the shared memory: HID Shared Memory - 3dbrew.html. Real
// input comes from the app through the boundary (round 082, ledger A177). Without
// --input-script and without --boundary nothing writes the shared memory, so it reads as no
// button pressed, the circle pad centred and no touch (ledger A66); with the script, the PAD
// section is written at each frame (the owner's rule D12, ledger A81); with the boundary and no
// script, the PAD and touch sections from the app's latest sample. Only what the game's own run
// has asked for is answered.
// HLE-STATUS [hid:USER] partial: pad, touch from app or script; accel: the gravity from app or script every frame, else zeros once enabled (A66); gyroscope: the turn from app or script as ring entries, one axis each, the carry less the game's own per-entry turn (S26 atan model in double; the game's float within 0.01 degree over 530 degrees, gyro-aim), axis signs an assumption (pitch from the owner's device check); savestate: stored; the --record-input recorder not (a save goes on recording, a load is not recorded)
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../shared/boundary.h"
#include "handles.h"
#include "ipc.h"
#include "state.h"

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
// are chosen values (docs/overnight/048-hid-gyroscope-calibration.md). The game computes, per
// axis, (positive - negative unit point) * (1/936), its constant at 0x004367CC, and divides the
// coefficient by it (0x004366C8-0x004367A8): with the unit points +468 and -468 that factor is
// exactly 1.0. The step after divides the coefficient out again (0x00436774; spike S26 section
// 3, docs/spikes/S26-gyro-reader.md): an entry's value is round(raw * c) and its rate that value
// / (c * 360) turns a second, so one raw unit is one degree per second whatever c is, and c only
// sets the rounding step. c = 1.0 makes the step one raw unit: raw = v exactly (the
// integrator's decision after S26; ledger A67 invalidated).
constexpr int16_t kUnitPoint = 468;
constexpr float kRawToDps = 1.0f;
// GyroscopeLowCalibrateParam: nine s16 at offsets 0x0-0x10, in the page's order x, z, y, each
// as zero point, positive unit point, negative unit point; reply words 2-6 (20 bytes), so the
// last halfword is padding, zero.
constexpr int16_t kCalibrate[10] = {0, kUnitPoint, -kUnitPoint, 0, kUnitPoint, -kUnitPoint,
                                    0, kUnitPoint, -kUnitPoint, 0};

// --input-script: from frame g_script[i].frame on, the buttons g_script[i].pad are held and the
// circle pad stands at g_script[i].cpad, until the next line's frame (ledger A81, A198).
// g_script_count 0: no script, nothing is written. A line of anchor k (from 1, round 113) counts
// its frame from the frame at which anchor k was seen; a line of anchor 0 counts from frame 0.
// Round 123: touch_xy and touch_down are the touch screen's (" TOUCH <x> <y>"), 0 when the line
// has none. Round 132: event is the APT notification of a "HOME" or "SLEEP" line (script_line),
// 0 for a line of buttons; such a line leaves the buttons, circle pad and touch as they are.
// Round 210: gyro is the turn of " GYRO <yaw> <pitch> <roll>", per frame, 0 when the line has none.
// Round 214: grav is the gravity of " GRAV <x> <y> <z>", 0 (none) when the line has none.
struct ScriptLine {
  uint32_t frame, pad, cpad, anchor, touch_xy, touch_down, event;
  int32_t gyro[3];
  int32_t grav[3];
};
// An anchor (round 113, docs/guest-process.md section 11): "@ open /<name>", the next OpenFile of
// that name in the save archive, or "@ romfs /<path>", the next RomFS read that touches that
// file's data. It is watched once every line before it is held and the anchor before it was
// seen ("the next": an event before that does not count); the frame it is seen at is the
// VBlank pairs raised by then, the clock of every other line.
enum class AnchorKind : uint8_t { open, romfs };
struct Anchor {
  AnchorKind kind;
  char name[256];         // as the script writes it, with its leading '/'
  uint32_t first_line;    // the index of its first line: the lines before are held when it is watched
  uint32_t frame;         // the frame it was seen at, once seen
  uint64_t begin, end;    // romfs: the file's data in the level-3 image, [begin, end)
};
Anchor* g_anchors = nullptr;
uint32_t g_anchor_count = 0, g_anchor_next = 0;   // g_anchor_next: the one watched, or count
uint32_t g_frame_now = 0;   // the VBlank pairs raised so far, as hid_input_frame was last told
// The lines are as many as the file holds (round 113: the 256 of round 056 were only an array's
// size); the file itself is refused from kScriptMax bytes on. Round 150: 16 MiB, so that a
// recording of the owner's play (--record-input) replays: a stick in motion changes the circle
// pad at nearly every frame, a line of about 30 bytes each, 6.5 MB an hour (1 MiB before).
constexpr size_t kScriptMax = 16u << 20;
ScriptLine* g_script = nullptr;
uint32_t g_script_count = 0, g_script_next = 0;
// Round 123: a line of the script has " TOUCH": then the touch section is written every frame,
// as for the app (hid_input_frame); a script without one writes none, as before.
// Round 150: also " TOUCH up", a line untouched that still asks for the touch section, as a
// recording's first line does (the app's samples write it from the first frame on).
bool g_script_touch = false;
uint32_t g_script_touch_xy = 0, g_script_touch_down = 0;   // the touch of the line held now
uint32_t g_pad = 0;           // the buttons held now
uint32_t g_cpad = 0;          // the circle pad now: X in bits 0-15, Y in 16-31 (s16 each)
uint32_t g_entry_pad = 0;     // the PAD state of the entry written last, bits 28-31 included
uint32_t g_pad_updates = 0;   // PAD entries written so far
// --boundary (round 082): the touch of the app's last sample and whether one was taken, for the
// log line that names every change; the circle pad's for its own line (round 096).
uint32_t g_app_touch_xy = 0, g_app_touch_down = 0, g_app_cpad = 0;
bool g_app_seen = false;
uint32_t g_app_mark = 0;   // round 150: the mark count taken last (app_mark starts 0)
// Round 146: EnableAccelerometer was asked for and no DisableAccelerometer since, and the
// accelerometer updates written so far (accel_frame).
bool g_accel_on = false;
uint32_t g_accel_updates = 0;
// Round 214 (ROADMAP item 133): the gravity of the frame now (boundary.h, "Motion": the lower
// panel's frame, boundary::kGravityUnitsPerG units; all 0: none), the script line's held like its
// CPAD, or the app's sample's.
int32_t g_grav[3] = {};
// Round 210 (ROADMAP item 128, D42): EnableGyroscopeLow was asked for and no DisableGyroscopeLow
// since; the gyroscope entries written so far (gyro_frame); the turn of the frame now, yaw, pitch, roll in
// boundary::kGyroUnitsPerDegree units (the script line's, held like its CPAD, or the difference
// of the app's angles to those of its sample before); the app's angles read last, and whether
// they are there to take a difference to (the first read of a process only takes them: a new
// boundary file, the loaded run's too, starts the app's sum again, so a difference to angles of
// another file would be a turn nobody made); per ring word (0, 1, 2: the game's axes, gyro_frame)
// the part of the turns not yet given to the game, in degrees.
bool g_gyro_on = false;
uint32_t g_gyro_entries = 0;
int32_t g_gyro_turn[3] = {};
uint32_t g_gyro_angle[3] = {};
bool g_gyro_angle_taken = false;
double g_gyro_residual[3] = {};

// The gyroscope ring (gyro_frame). One entry is one fixed step of 0.01 s to the game and its
// value v one degree per second (kRawToDps above): about v hundredths of a degree, exactly
// gyro_turn_of(v) below.
// S26 section 3: the game's filter has a band w = max(1, round(0.01 / s)), s = 1 / (c * 360),
// so w = round(3.6) = 4 with c = 1, and a dead zone |v| / 360 <= 0.005 (1.8 degrees a second),
// so |v| <= 1. A value within w of the entry before it, or in the dead zone, is not taken as
// written; the writer emits only |v| >= w + 1 = 5, each followed by a 0 entry (S26 section 7,
// "v, 0"), and carries anything smaller until it has grown to 5 steps (0.05 degree): a slow
// turn arrives late, never lost.
constexpr int64_t kGyroMinValue = 5;
// S26 section 7: one entry at most about 20 degrees (2000 steps), so the game's first-order
// rotation stays near linear; the rest is carried to the next pair. Inside an s16.
constexpr int64_t kGyroMaxValue = 2000;
static_assert(kGyroMaxValue <= 32767 && kGyroMinValue <= kGyroMaxValue);
// A carry a load accepts, in degrees: 2^20 frames of the largest turn a frame (32768 degrees).
constexpr double kGyroResidualMax = 34359738368.0;   // 2^35

// atan(a) for |a| <= 0.5 by its series, summed from the smallest term (error below 1e-17 at
// a = 0.37, the largest a value entry makes): the same bits on every machine, unlike a libm's
// atan, so a recorded run replays on the host as on the device.
double gyro_atan(double a) {
  const double a2 = a * a;
  double sum = 0;
  for (int n = 30; n >= 0; --n) {
    double term = 1.0 / double(2 * n + 1);
    sum = term - a2 * sum;   // Horner in a^2: 1/1 - a^2 (1/3 - a^2 (1/5 - ...))
  }
  return a * sum;
}

// The game's own turn for one entry of value v on one axis, in degrees (spike S26 section 3 step
// 4 and section 7): its rate s = v * c / (c * 360) = v / 360 turns a second (c = kRawToDps; the
// filter leaves the value as written, kGyroMinValue), the direction matrix turned about that
// axis's row by a = 2 pi 0.01 s (1 + 10^-4 (3.6 s)^2) (0x00436354) and normalized again
// (0x002EA458), which turns the two other rows by exactly atan(a). Modelled in double; the game
// computes in float, which tests/rom/checks/gyro-aim.sh bounds (440 degrees within 0.01).
double gyro_turn_of(int32_t v) {
  constexpr double kPi = 3.14159265358979323846;
  const double s = double(v) / 360.0;
  const double k = 3.6 * s;
  const double a = 2.0 * kPi * 0.01 * s * (1.0 + 1e-4 * k * k);
  return gyro_atan(a) * 180.0 / kPi;
}

// The value whose turn comes closest to `pending` degrees: 0 while that is below kGyroMinValue,
// at most kGyroMaxValue in size (the rest stays pending). The search window is centred on
// pending x 100 clamped to the cap, so it always holds values in range: any pending of 0.05 degree
// or more gets a non-zero value and drains. +-8 covers the gap between v x 0.01 and the game's
// turn (at most 4.8 steps, at v = 2000: 19.95 degrees).
int32_t gyro_value_for(double pending) {
  double steps = pending * 100.0;
  if (steps > double(kGyroMaxValue)) steps = double(kGyroMaxValue);
  if (steps < -double(kGyroMaxValue)) steps = -double(kGyroMaxValue);
  const int32_t guess = int32_t(lround(steps));
  int32_t best = 0;
  double best_error = fabs(pending);
  for (int32_t v = guess - 8; v <= guess + 8; ++v) {
    if (v < -kGyroMaxValue || v > kGyroMaxValue) continue;
    const double error = fabs(pending - gyro_turn_of(v));
    if (error < best_error) best = v, best_error = error;
  }
  return best > -kGyroMinValue && best < kGyroMinValue ? 0 : best;
}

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

// One coordinate of " TOUCH <x> <y>" (round 123): 1 to 3 decimal digits, below `limit`. On
// success *p is past it.
bool script_pixel(const char** p, const char* end, uint32_t limit, uint32_t* v) {
  const char* q = *p;
  uint32_t n = 0, digits = 0;
  for (; q < end && *q >= '0' && *q <= '9' && digits < 4; ++q, ++digits) n = n * 10 + uint32_t(*q - '0');
  if (digits == 0 || digits > 3 || n >= limit) return false;
  *v = n;
  *p = q;
  return true;
}

// One axis of " GYRO <yaw> <pitch> <roll>" (round 210): an optional '-' and 1 to 10 decimal
// digits, a signed 32-bit value (the turn of one frame in boundary::kGyroUnitsPerDegree units,
// any a difference of two of the app's angles can be). On success *p is past it.
bool script_turn(const char** p, const char* end, int32_t* v) {
  const char* q = *p;
  const bool negative = q < end && *q == '-';
  if (negative) ++q;
  int64_t n = 0;
  uint32_t digits = 0;
  for (; q < end && *q >= '0' && *q <= '9' && digits < 11; ++q, ++digits) n = n * 10 + (*q - '0');
  if (digits == 0 || digits > 10 || n > (negative ? int64_t(1) << 31 : (int64_t(1) << 31) - 1))
    return false;
  *v = int32_t(negative ? -n : n);
  *p = q;
  return true;
}

// One axis of " GRAV <x> <y> <z>" (round 214): an optional '-' and 1 to 5 decimal digits, within
// +-boundary::kGravityMax. On success *p is past it.
bool script_gravity(const char** p, const char* end, int32_t* v) {
  const char* q = *p;
  const bool negative = q < end && *q == '-';
  if (negative) ++q;
  int32_t n = 0, digits = 0;
  for (; q < end && *q >= '0' && *q <= '9' && digits < 6; ++q, ++digits) n = n * 10 + (*q - '0');
  if (digits == 0 || digits > 5 || n > boundary::kGravityMax) return false;
  *v = negative ? -n : n;
  *p = q;
  return true;
}

// One line of the script, [p, end): "<frame> <buttons>", the frame a decimal from 1 to
// 999999999, the buttons "none" or names of kButtons joined by '+', each at most once; then,
// optionally, " CPAD <x> <y>" (round 085): the circle pad's X and Y in the units of the PAD
// entry's +0xC field, each from -kCpadMax to kCpadMax. A line without it centres the pad (0, 0).
// Then, optionally, " GYRO <yaw> <pitch> <roll>" (round 210): the device's turn in each frame
// from the line's on, three script_turn values in boundary::kGyroUnitsPerDegree units, in the
// player's axes (boundary.h, "Motion"); a line without it turns nothing. A rate held like the
// circle pad, not a turn at one frame, so that a steady turn is one line and a recording
// (record_sample) writes a line only where the turn per frame changes. Then, optionally,
// " GRAV <x> <y> <z>" (round 214): the device's gravity from the line's frame on, three
// script_gravity values in the boundary's units and frame (boundary.h, "Motion"), held like the
// circle pad; a line without it gives none (HID writes what it wrote before round 214).
// Then, optionally, " TOUCH <x> <y>" (round 123): the bottom screen touched at pixel (x, y), x
// 0-319 and y 0-239 with (0, 0) at its top left, as the app writes a touch (A180); a line without
// it leaves the screen untouched. Round 150: or " TOUCH up": untouched, as a line without it, but
// the script then writes the touch section (*touch_part), as a recording made from the app's
// samples needs (record_sample).
// Round 132: or "<frame> HOME" or "<frame> SLEEP", nothing after it: the system's notification
// for the application in *event (docs/reference/NS and APT Services - 3dbrew.html,
// "Notification"), queued with APT at that frame (apt_notify). HOME is NOTIFICATION_HOME_BUTTON_1
// (1): the game's APT thread turns 1 into 6 and 2 into 7 (0x0041C16C-0x0041C17C), the values of
// COMMAND_HOME_BUTTON_SINGLE and _DOUBLE on the same page. ASSUMPTION: a single press of HOME is
// notified as HOME_BUTTON_1; flips if the system is seen to send 2 for it. SLEEP, the shell
// closed, is NOTIFICATION_SLEEP_QUERY (3): the system asks first, the application answers with
// ReplySleepQuery. ASSUMPTION: closing the shell starts with SLEEP_QUERY; flips if the system
// is seen to send another notification first.
bool script_line(const char* p, const char* end, uint32_t* frame, uint32_t* pad, uint32_t* cpad,
                 int32_t* gyro, int32_t* grav, uint32_t* touch_xy, uint32_t* touch_down,
                 uint32_t* event, bool* touch_part) {
  uint32_t n = 0, digits = 0;
  for (; p < end && *p >= '0' && *p <= '9' && digits < 10; ++p, ++digits)
    n = n * 10 + uint32_t(*p - '0');
  if (digits == 0 || digits > 9 || n == 0 || p == end || *p != ' ') return false;
  *frame = n;
  *pad = 0;
  *cpad = 0;
  gyro[0] = gyro[1] = gyro[2] = 0;
  grav[0] = grav[1] = grav[2] = 0;
  *touch_xy = *touch_down = 0;
  *event = 0;
  *touch_part = false;
  ++p;
  if (end - p == 4 && memcmp(p, "HOME", 4) == 0) return *event = 1, true;
  if (end - p == 5 && memcmp(p, "SLEEP", 5) == 0) return *event = 3, true;
  // The buttons end at the line's end or at the space before "CPAD", "GYRO", "GRAV" or "TOUCH".
  const char* buttons_end = static_cast<const char*>(memchr(p, ' ', size_t(end - p)));
  if (buttons_end == nullptr) buttons_end = end;
  const char* c = buttons_end;
  if (end - c >= 6 && memcmp(c, " CPAD ", 6) == 0) {
    int32_t x = 0, y = 0;
    c += 6;
    if (!script_coordinate(&c, end, &x) || c == end || *c++ != ' ' ||
        !script_coordinate(&c, end, &y))
      return false;
    *cpad = (uint32_t(x) & 0xFFFF) | uint32_t(y) << 16;
  }
  if (end - c >= 6 && memcmp(c, " GYRO ", 6) == 0) {
    c += 6;
    for (int i = 0; i < 3; ++i)
      if ((i != 0 && (c == end || *c++ != ' ')) || !script_turn(&c, end, &gyro[i])) return false;
  }
  if (end - c >= 6 && memcmp(c, " GRAV ", 6) == 0) {
    c += 6;
    for (int i = 0; i < 3; ++i)
      if ((i != 0 && (c == end || *c++ != ' ')) || !script_gravity(&c, end, &grav[i])) return false;
  }
  if (end - c == 9 && memcmp(c, " TOUCH up", 9) == 0) {
    c = end;
    *touch_part = true;
  } else if (end - c >= 7 && memcmp(c, " TOUCH ", 7) == 0) {
    uint32_t x = 0, y = 0;
    c += 7;
    *touch_part = true;
    if (!script_pixel(&c, end, 320, &x) || c == end || *c++ != ' ' || !script_pixel(&c, end, 240, &y))
      return false;
    *touch_xy = x | y << 16;
    *touch_down = 1;
  }
  if (c != end) return false;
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

// "@ open /<name>" or "@ romfs /<path>", [p, end): the name 1 to 255 characters of letters,
// digits, '_', '-', '.' and (romfs) '/', starting with '/'. The open name is one name in the
// archive's root, as OpenFile takes it (ipc_fs.cpp); the RomFS path is looked up later
// (hid_input_script_resolve), once --romfs is known.
bool script_anchor(const char* p, const char* end, Anchor* a) {
  const size_t n = size_t(end - p);
  size_t at = 0;
  if (n > 7 && memcmp(p, "@ open ", 7) == 0) {
    a->kind = AnchorKind::open, at = 7;
  } else if (n > 8 && memcmp(p, "@ romfs ", 8) == 0) {
    a->kind = AnchorKind::romfs, at = 8;
  } else {
    return false;
  }
  const size_t length = n - at;
  if (length < 2 || length >= sizeof a->name || p[at] != '/') return false;
  for (size_t i = 1; i < length; ++i) {
    const char c = p[at + i];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                    c == '_' || c == '-' || c == '.' || (c == '/' && a->kind == AnchorKind::romfs);
    if (!ok || (c == '/' && p[at + i - 1] == '/')) return false;
  }
  if (p[n - 1] == '/') return false;
  memcpy(a->name, p + at, length);
  a->name[length] = 0;
  a->frame = 0;
  a->begin = a->end = 0;
  return true;
}

void anchor_seen(const char* what) {
  Anchor& a = g_anchors[g_anchor_next];
  a.frame = g_frame_now;
  fprintf(stderr, "guest: input anchor %u %s %s at frame %u\n", unsigned(g_anchor_next + 1), what,
          a.name, unsigned(a.frame));
  ++g_anchor_next;
}

// The anchor watched now, of this kind; null when there is none: every anchor seen, or the
// lines before the next one are not all held yet.
const Anchor* anchor_watched(AnchorKind kind) {
  if (g_anchor_next == g_anchor_count) return nullptr;
  const Anchor& a = g_anchors[g_anchor_next];
  return a.kind == kind && g_script_next >= a.first_line ? &a : nullptr;
}

// --- Round 150 (ROADMAP item 104): --record-input <file> --------------------------------------
// The input as HID took it at each frame from the app's samples (hid_input_frame, --boundary
// without --input-script), written as an --input-script that replays it: a line at the first
// frame and at every frame whose buttons (the latch applied), circle pad or touch differ from the
// line before, in the form script_line reads, its first line with " TOUCH" (" TOUCH up" when
// untouched: the app's samples write the touch section from the first frame on); the app's HOME
// or SLEEP at the frame APT took it, after that frame's line; each OpenFile of the save archive
// as an anchor "@ open /<name>" (round 113), the lines after it counted from its frame, so that
// a replay on a build whose loads take another number of frames still presses at the same place.
// An anchor is written only when a line follows it (a script does not end with one); the end of
// the run is the comment "# end at frame <n>" (the VBlank pairs raised, the replay's --frames).
// The file is line-buffered: a run killed (SIGKILL: the app's kill of a guest gone quiet, or
// Android ending the app's process group) keeps every line but the end comment, and the comment
// "# frame <n> gx <lists> <hash>" every kRecordEvery frames says how far it got at least.
// That comment also carries the GX fingerprint (gx_list): the command lists the game had handed
// to the GPU by then, counted and hashed, which a replay with --gx-hash prints at the same frames
// (tools/recording.sh compares them): the guest's log alone shows little of what the game did
// (the real program's, svc and input lines aside, is 3 lines at the title).
constexpr uint32_t kRecordEvery = 600;   // 10 s of the game's 60 VBlank pairs a second
// Round 150: the GX fingerprint, kept with --record-input or --gx-hash: every ProcessCommandList's
// bytes (ipc_gsp.cpp) hashed in order, FNV-1a over 64 bits, one 32-bit word at a time (a list's
// size is a multiple of 8), and the lists counted.
bool g_gx_on = false;
uint32_t g_gx_every = 0;   // --gx-hash <n>: print the fingerprint every n frames; 0: never
uint64_t g_gx_hash = 14695981039346656037ull;
uint32_t g_gx_lists = 0;
FILE* g_rec = nullptr;
bool g_rec_any = false;          // the first line is written
uint32_t g_rec_pad = 0, g_rec_cpad = 0, g_rec_xy = 0, g_rec_down = 0;   // the last line's
int32_t g_rec_gyro[3] = {};
int32_t g_rec_grav[3] = {};
bool g_rec_anchored = false;     // an anchor was written: lines are "+<frames>" from g_rec_base
uint32_t g_rec_base = 0;
struct RecAnchor {
  char name[256];
  uint32_t frame;
};
RecAnchor* g_rec_pending = nullptr;   // seen, not yet written (no line after them yet)
uint32_t g_rec_pending_n = 0, g_rec_pending_cap = 0;

void record_close() {
  if (g_rec == nullptr) return;
  fprintf(g_rec, "# end at frame %u\n", unsigned(g_frame_now));
  fclose(g_rec);
  g_rec = nullptr;
}

// One line at `frame`: the anchors seen since the line before, then the frame (absolute before
// the first anchor, else counted from the last one: at least 1, since an anchor seen at frame F
// is seen while the guest runs after hid_input_frame(F), and the next line comes at F + 1 or
// later) and the body.
void record_put(uint32_t frame, const char* body) {
  for (uint32_t i = 0; i < g_rec_pending_n; ++i) {
    fprintf(g_rec, "@ open %s\n", g_rec_pending[i].name);
    g_rec_anchored = true;
    g_rec_base = g_rec_pending[i].frame;
  }
  g_rec_pending_n = 0;
  if (g_rec_anchored && frame <= g_rec_base)
    hle_stop("record-input: a line at frame %u is not after its anchor's frame %u",
             unsigned(frame), unsigned(g_rec_base));
  if (g_rec_anchored) fprintf(g_rec, "+%u %s\n", unsigned(frame - g_rec_base), body);
  else fprintf(g_rec, "%u %s\n", unsigned(frame), body);
}

// The sample HID writes at `frame` (hid_input_frame's app source): a line when it differs from
// the last one written, and at the first frame. Round 210: `gyro` is the turn HID took at that
// frame (the difference of the app's angles), " GYRO" when it is not 0 on every axis.
// Round 214: `grav` is the gravity HID took, " GRAV" when it is not 0 on every axis.
void record_sample(uint32_t frame, uint32_t pad, uint32_t cpad, const int32_t* gyro,
                   const int32_t* grav, uint32_t touch_xy, uint32_t touch_down) {
  if (g_rec == nullptr) return;
  if (g_rec_any && pad == g_rec_pad && cpad == g_rec_cpad && touch_xy == g_rec_xy &&
      touch_down == g_rec_down && memcmp(gyro, g_rec_gyro, sizeof g_rec_gyro) == 0 &&
      memcmp(grav, g_rec_grav, sizeof g_rec_grav) == 0)
    return;
  char body[224];   // the longest: 12 buttons (42), CPAD (15), GYRO (39), GRAV (24), TOUCH (14)
  size_t n = 0;
  for (uint32_t bit = 0; bit < 12; ++bit)
    if (pad >> bit & 1)
      n += size_t(snprintf(body + n, sizeof body - n, "%s%s", n != 0 ? "+" : "", kButtons[bit]));
  if (n == 0) n = size_t(snprintf(body, sizeof body, "none"));
  if (cpad != 0)
    n += size_t(snprintf(body + n, sizeof body - n, " CPAD %d %d", int(int16_t(cpad & 0xFFFF)),
                         int(int16_t(cpad >> 16))));
  if (gyro[0] != 0 || gyro[1] != 0 || gyro[2] != 0)
    n += size_t(snprintf(body + n, sizeof body - n, " GYRO %d %d %d", int(gyro[0]), int(gyro[1]),
                         int(gyro[2])));
  if (grav[0] != 0 || grav[1] != 0 || grav[2] != 0)
    n += size_t(snprintf(body + n, sizeof body - n, " GRAV %d %d %d", int(grav[0]), int(grav[1]),
                         int(grav[2])));
  if (touch_down != 0)
    snprintf(body + n, sizeof body - n, " TOUCH %u %u", unsigned(touch_xy & 0xFFFF),
             unsigned(touch_xy >> 16));
  else if (!g_rec_any)
    snprintf(body + n, sizeof body - n, " TOUCH up");
  record_put(frame, body);
  g_rec_any = true;
  g_rec_pad = pad, g_rec_cpad = cpad, g_rec_xy = touch_xy, g_rec_down = touch_down;
  memcpy(g_rec_gyro, gyro, sizeof g_rec_gyro);
  memcpy(g_rec_grav, grav, sizeof g_rec_grav);
}

// At the idle of VBlank pair `frame`: every kRecordEvery frames "# frame <n> gx <lists> <hash>"
// into the record (a comment: a replay skips it), and every --gx-hash frames "guest: gx frame
// <n> lists <lists> hash <hash>" into the log.
void gx_checkpoint(uint32_t frame) {
  if (g_rec != nullptr && frame % kRecordEvery == 0)
    fprintf(g_rec, "# frame %u gx %u %016llx\n", unsigned(frame), unsigned(g_gx_lists),
            (unsigned long long)g_gx_hash);
  if (g_gx_every != 0 && frame % g_gx_every == 0)
    fprintf(stderr, "guest: gx frame %u lists %u hash %016llx\n", unsigned(frame),
            unsigned(g_gx_lists), (unsigned long long)g_gx_hash);
}

// The app's HOME (notification 1) or SLEEP (3) that APT took at `frame`, after that frame's line.
void record_event(uint32_t frame, uint32_t notification) {
  if (g_rec == nullptr) return;
  record_put(frame, notification == 1 ? "HOME" : "SLEEP");
}

// A mark of the player (the app's L3), the count `mark`, at `frame`: a comment, which a replay
// skips, so the record's frames stay as they are.
void record_mark(uint32_t frame, uint32_t mark) {
  if (g_rec == nullptr) return;
  fprintf(g_rec, "# mark %u at frame %u\n", unsigned(mark), unsigned(frame));
}

// An OpenFile of `name` ("/" and its name) at the frame now: an anchor, written before the next
// line. A name the script could not take (script_anchor) is left out.
void record_open(const char* name) {
  if (g_rec == nullptr) return;
  char text[300];
  snprintf(text, sizeof text, "@ open %s", name);
  Anchor check;
  if (!script_anchor(text, text + strlen(text), &check)) return;
  if (g_rec_pending_n == g_rec_pending_cap) {
    const uint32_t cap = g_rec_pending_cap == 0 ? 8 : g_rec_pending_cap * 2;
    void* p = realloc(g_rec_pending, cap * sizeof(RecAnchor));
    if (p == nullptr) hle_stop("record-input: out of memory for %u anchors", unsigned(cap));
    g_rec_pending = static_cast<RecAnchor*>(p), g_rec_pending_cap = cap;
  }
  RecAnchor& a = g_rec_pending[g_rec_pending_n++];
  snprintf(a.name, sizeof a.name, "%s", name);
  a.frame = g_frame_now;
}

// Round 146 (ROADMAP item 102): once the game has asked for EnableAccelerometer, HID updates
// the accelerometer section at every frame's HID update and signals its event, the third of
// GetIPCHandles' events, "signaled by HID-module, when the sharedmem accelerometer state was
// updated" (docs/reference/HID_GetIPCHandles - 3dbrew.html, word 6). The game needs it: when the
// ocarina is taken out, 0x004972A0 builds the accelerometer reader (0x002FE05C, which sends
// EnableAccelerometer from 0x002FE094) and then waits, without a timeout, on that event
// (WaitSynchronizationN at 0x00497308 on the word at 0x005AEC68: HID's object 0x005AEC58 +0x10,
// filled from GetIPCHandles' word 6 at 0x0041B66C). HID Shared Memory, offset 0x108: +0 the tick
// of this update, +8 the one before, +0x10 the index of the entry written last, +0x18 the raw
// entry (6 bytes, left 0), the entries of 6 bytes at +0x20, index 0 to 7: s16 X, Y, Z.
// ASSUMPTION: one accelerometer update per HID update, at the VBlank pair's idle (the PAD's
// moment, ledger A81; D9: no host timer); the page gives no rate. Flips if the game's motion code
// counts accelerometer samples against time.
// Without a gravity (no input source, a script line without GRAV, an app without an
// accelerometer): every entry is 0 on each axis, as the unwritten block reads (ledger A66), and
// only while enabled - every run as before round 214.
// Round 214 (ROADMAP item 133): with a gravity (`grav` not 0 on every axis, boundary.h "Motion"),
// one entry holding it at every frame's update, enabled or not; the event only while enabled, as
// above. Who reads the section (code.elf):
//  - the gyroscope reader's own accelerometer reader (gyro reader +0x788, built by 0x0041B868 at
//    0x0041B8A8 through 0x002FE05C, whose EnableAccelerometer at 0x002FE094 is the start-up's;
//    0x002FE05C also reads the section once, through 0x00436D18 from 0x002FE0D0, when it builds
//    a reader; the ocarina's DisableAccelerometer later does not stop it): once per gyroscope read
//    (0x002FE754-0x002FE7B8), 0x00301498 reads the section straight through the HID object's
//    pointer to +0x108 (0x005AEC68 +4, set at 0x0041B648) with a fresh "last read" of -1 each
//    time (0x003014A4-0x003014B0), so 0x002FA45C takes the entry at the index whenever the index
//    is >= 0 - every read; its filter (0x002FA414: play 0, sensitivity 128, set at
//    0x002FE070-0x002FE078) passes the value unchanged, offsets and axis rotation are off
//    (+0x48, +0x49 cleared at 0x002FE0B8, 0x002FE0CC); 0x00301418 scales each s16 by 1/512 (the
//    float at 0x00301494): one g is 512 units. 0x004367DC then turns the direction matrix so the
//    vector, read in the gyroscope's body axes (words 0, 1, 2 as in gyro_frame) and normalized,
//    moves toward world (0, -1, 0) (the -1.0 at 0x00436BD8), weight 0.03 (1 - | |g| - 1 | / 0.4)^2,
//    nothing outside 0.6-1.4 g (spike S26 section 5). So the game takes the vector as the
//    direction of gravity, down, in the gyroscope's body frame; today's zeros (|g| = 0) do nothing.
//  - the ocarina's reader (manager 0x005C594C, built at 0x00351F88 by 0x004972A0, freed by
//    0x00306F68): each frame 0x00417648 takes |g| (+0x94) and the change of the vector against
//    the mean of its last 10 (+0x9C); 0x0041AA38 makes a change of 0.07 g or more (the float at
//    0x0041AC18) a stick-X value of up to 64 in the pad state it builds while the mode
//    0x0043C1EC returns is 2, the stick within 7 of centre. With zeros never; with gravity, a
//    device held still (the app's low-pass, tau 50 ms) stays far below 0.07 g, and moving it
//    while playing gives that value, as a moved 3DS would.
// Axes: boundary.h's gravity g (x right, y up the lower screen, z out of it; +1 g up at rest) to
// the game's: the direction of gravity is -g; the body axes (gyro_frame's ASSUMPTION, owner-
// checked 2026-12-04) are word 0 = -x, word 1 = +z, word 2 = +y of the lower panel, so word 0 =
// +g.x, word 1 = -g.z, word 2 = -g.y, in the same units (boundary::kGravityUnitsPerG = 512, the
// game's). Lying flat: (0, -512, 0), the game's "down" at its identity matrix: no turn.
// ASSUMPTION: the 3DS accelerometer's axes are the gyroscope's body axes, as the game's code
// uses them (no remapping on this path); flips if the owner's device check shows the view tilting
// away from level after the settle (then a sign or an axis of the accelerometer differs).
// Returns n + 1 with the event at events[n] when an update was written and enabled, else n.
uint32_t put_event(KObject** events, uint32_t n, KObject* event);
uint32_t accel_frame(uint64_t ticks, KObject** events, uint32_t n, const int32_t* grav) {
  const bool given = grav[0] != 0 || grav[1] != 0 || grav[2] != 0;
  if (!g_accel_on && !given) return n;
  // As for the PAD (hid_input_frame): the game maps the block read-only; it is writable only
  // here, while no guest thread runs. The caller checked that it is mapped.
  uint8_t* block = reinterpret_cast<uint8_t*>(g_shared->b);
  uint8_t* accel = block + 0x108;
  if (mprotect(block, kSharedSize, PROT_READ | PROT_WRITE) != 0)
    hle_stop("HID accelerometer: mprotect");
  const uint32_t index = g_accel_updates++ % 8;
  memcpy(accel + 0x8, accel, 8);
  memcpy(accel, &ticks, 8);
  // Within +-kGravityMax (32767): each negation fits an s16.
  const int16_t entry[3] = {int16_t(grav[0]), int16_t(-grav[2]), int16_t(-grav[1])};
  memcpy(accel + 0x20 + 6 * index, entry, 6);
  memcpy(accel + 0x10, &index, 4);
  if (mprotect(block, kSharedSize, PROT_READ) != 0) hle_stop("HID accelerometer: mprotect");
  return g_accel_on ? put_event(events, n, g_events[2]) : n;
}

// events[n] = event, within the caller's kHidFrameEvents (threads.cpp idle_vblank_rest): n + 1.
uint32_t put_event(KObject** events, uint32_t n, KObject* event) {
  if (n >= kHidFrameEvents)
    hle_stop("HID: more than %u events to signal at one VBlank pair", unsigned(kHidFrameEvents));
  events[n] = event;
  return n + 1;
}

// Round 210 (ROADMAP item 128): once the game has asked for EnableGyroscopeLow, one gyroscope
// update at every frame's HID update, its event signalled: the fourth of GetIPCHandles' events,
// "signaled by HID-module, when the sharedmem gyroscope state was updated"
// (docs/reference/HID_GetIPCHandles - 3dbrew.html, word 7; the game keeps it at its HID object
// +0x1C, 0x0041B674). The game sends EnableGyroscopeLow once at start-up (0x004232B4, from
// 0x0041B8D4) and DisableGyroscopeLow from 0x00400EC8 (0x00400E7C, from 0x003FB380).
// HID Shared Memory, offset 0x158: +0 the tick of the write of entry 0, +8 the one before it,
// +0x10 the index of the entry written last, +0x18 the raw entry (left 0: the game never reads
// it, S26 section 2), the entries of 6 bytes at +0x20, index 0 to 31: three s16. The game's
// reader (0x002FE0F0; S26 section 2) takes, once a game frame, the entries after the index it
// read last (counted by the index and, across a lap, by the two ticks; at most 31), each a fixed
// 0.01 s; the ticks never enter the angle.
// One update, at the VBlank pair's idle (D9: no host timer), writes for each ring word with a
// value a value entry holding that word alone, then a 0 entry (S26 section 7, "v, 0"; separate
// entries, because the game turns about the three rows of one entry one after the other, which
// for two large values at once errs by about their product), or two 0 entries when no word has
// one: 2 to 6 entries. An entry on index 0 first moves +0 to +8 and stamps +0 with the virtual
// clock (strictly increasing: a lap is at least 6 pairs); +0x10 is written last.
// Values, per ring word: the turn (in degrees) is added to the carry, v = gyro_value_for(carry),
// and the game's own turn for v, gyro_turn_of(v), leaves the carry. So the sum of the game's
// turns plus the carry is the sum of all turns taken while the gyroscope was enabled, up to
// double rounding; after a value is written the carry is within half a step (0.005 degree).
// The carry is dropped and the app's angles re-taken at EnableGyroscopeLow (a turn made while
// disabled never lands after it).
// Axes (S26 section 4): word 0 turns the game's pitch, word 1 its yaw, word 2 is the roll about
// the axis out of the screen; a positive word is a right-handed turn about the device's axis.
// ASSUMPTION: the 3DS gyroscope's body frame is Android's device frame turned 180 degrees about
// Y: X left, Y up the screen, Z into the screen, right-handed. So a turn to the left (player yaw
// +, boundary.h "Motion") is +Y, the far edge up (pitch +) -X, and a clockwise roll as the player
// sees it +Z: word 0 = -pitch, word 1 = yaw, word 2 = +roll. Evidence: the owner's RG DS check of
// 2026-12-04 (the app's frame confirmed by its pose check): looking up moved the game's view
// down, so word 0's sign flips; word 2 flips with it, since flipping one axis alone would mirror
// the frame (an improper rotation). Word 2's sign changes the game's yaw for a single-axis turn
// not at all (yaw = atan(a tan t) about an axis with yaw part a), only the pitch it couples in
// (tests/rom/checks/gyro-aim.sh). Flips if a device check made with the device held in the play
// pose from the game's start shows the view's pitch or yaw going the other way. The game's "up"
// is its body axis 1 (the lower panel's normal) when its reader is built at start-up (0x0041B868
// -> 0x004230A4 copy the identity, nothing resets it later; 0x002C0804 re-zeroes only the
// manager's reference); only its accelerometer correction (0x004367DC) turns it toward true
// vertical, at every gyroscope read, from the gravity accel_frame writes (none without one: then
// a start in any pose but flat takes a turn about true vertical partly as a roll).
// Turns made while the gyroscope is disabled are dropped (gyro_take still takes them), and the
// game reads the turn as its true rotation: its first-person look scales it by 2.1 (yaw) and
// 1.46 (pitch) itself (S26 section 4).
// ASSUMPTION: the game reads the ring at least once every 5 VBlank pairs (31 entries at 6 a
// pair; 2 pairs at its 30 frames a second); flips if a stall of the game's frame longer than that
// comes while the device turns on all three axes (the oldest entries, and their turn, are then
// skipped by the game).
uint32_t gyro_frame(uint64_t ticks, KObject** events, uint32_t n) {
  if (!g_gyro_on) return n;
  const double by_word[3] = {-double(g_gyro_turn[1]), double(g_gyro_turn[0]), double(g_gyro_turn[2])};
  int16_t value[3];
  bool any = false;
  for (int k = 0; k < 3; ++k) {
    double& r = g_gyro_residual[k];
    r += by_word[k] / double(boundary::kGyroUnitsPerDegree);   // exact: a 2^-16 multiple
    const int32_t v = gyro_value_for(r);
    r -= gyro_turn_of(v);
    if (!(r <= kGyroResidualMax && r >= -kGyroResidualMax))
      hle_stop("HID gyroscope: a carry of %g degrees", r);
    value[k] = int16_t(v);
    any = any || v != 0;
  }
  // As for the PAD (hid_input_frame): the game maps the block read-only; it is writable only
  // here, while no guest thread runs. The caller checked that it is mapped.
  uint8_t* block = reinterpret_cast<uint8_t*>(g_shared->b);
  uint8_t* gyro = block + 0x158;
  if (mprotect(block, kSharedSize, PROT_READ | PROT_WRITE) != 0) hle_stop("HID gyroscope: mprotect");
  uint32_t index = 0;
  auto put = [&](const int16_t* entry) {
    index = g_gyro_entries++ % 32;
    if (index == 0) {
      memcpy(gyro + 0x8, gyro, 8);
      memcpy(gyro, &ticks, 8);
    }
    memcpy(gyro + 0x20 + 6 * index, entry, 6);
  };
  const int16_t zero[3] = {};
  for (int k = 0; k < 3; ++k) {
    if (value[k] == 0) continue;
    int16_t one[3] = {};
    one[k] = value[k];
    put(one);
    put(zero);
  }
  if (!any) {
    put(zero);
    put(zero);
  }
  memcpy(gyro + 0x10, &index, 4);
  if (mprotect(block, kSharedSize, PROT_READ) != 0) hle_stop("HID gyroscope: mprotect");
  return put_event(events, n, g_events[3]);
}

// The turn of the frame now, `turn`, into g_gyro_turn, and a log line where the device starts or
// stops turning (the turn becomes non-zero, or zero) - both input sources, so that a replay of a
// --record-input record logs the same. Not every change: a held device's sensor changes the turn
// at nearly every frame, which would be a line a frame (the record keeps every change: it must
// replay them).
void gyro_take(uint32_t frame, const int32_t* turn) {
  const bool was = g_gyro_turn[0] != 0 || g_gyro_turn[1] != 0 || g_gyro_turn[2] != 0;
  const bool is = turn[0] != 0 || turn[1] != 0 || turn[2] != 0;
  memcpy(g_gyro_turn, turn, sizeof g_gyro_turn);
  if (was != is)
    fprintf(stderr, "guest: input frame %u gyro %d %d %d\n", unsigned(frame), int(turn[0]),
            int(turn[1]), int(turn[2]));
}

// The gravity of the frame now, `grav`, into g_grav, and a log line where it starts or stops
// being given (both input sources, so that a replay of a --record-input record logs the same);
// not every change (a held device's changes nearly every frame, which the record keeps).
void grav_take(uint32_t frame, const int32_t* grav) {
  const bool was = g_grav[0] != 0 || g_grav[1] != 0 || g_grav[2] != 0;
  const bool is = grav[0] != 0 || grav[1] != 0 || grav[2] != 0;
  memcpy(g_grav, grav, sizeof g_grav);
  if (was != is)
    fprintf(stderr, "guest: input frame %u gravity %d %d %d\n", unsigned(frame), int(grav[0]),
            int(grav[1]), int(grav[2]));
}

// The gravity held after the script's lines before g_script_next: the last line of buttons'
// (a HOME or SLEEP line changes nothing), none before the first.
void script_held_gravity(int32_t* grav) {
  grav[0] = grav[1] = grav[2] = 0;
  for (uint32_t i = g_script_next; i-- > 0;)
    if (g_script[i].event == 0) {
      memcpy(grav, g_script[i].grav, 3 * sizeof(int32_t));
      return;
    }
}

}  // namespace

void hid_input_open_seen(const char* name) {
  record_open(name);
  const Anchor* a = anchor_watched(AnchorKind::open);
  if (a != nullptr && strcmp(a->name, name) == 0) anchor_seen("open");
}

void hid_input_romfs_read_seen(uint64_t offset, uint64_t size) {
  const Anchor* a = anchor_watched(AnchorKind::romfs);
  if (a != nullptr && size != 0 && offset < a->end && a->begin < offset + size)
    anchor_seen("romfs");
}

void hid_input_report_unseen() {
  if (g_anchor_next == g_anchor_count) return;
  const Anchor& a = g_anchors[g_anchor_next];
  fprintf(stderr, "guest: input anchor %u %s %s never seen; %u script lines not held\n",
          unsigned(g_anchor_next + 1), a.kind == AnchorKind::open ? "open" : "romfs", a.name,
          unsigned(g_script_count - g_script_next));
}

bool hid_input_script_resolve(const char** why) {
  // Without --romfs the game cannot read the RomFS (OpenFileDirectly stops), so such an anchor
  // can never be seen: nothing to look up. tests/run.sh runs every docs/input script that way.
  if (!fs_romfs_given()) return true;
  for (uint32_t k = 0; k < g_anchor_count; ++k) {
    Anchor& a = g_anchors[k];
    if (a.kind != AnchorKind::romfs) continue;
    uint64_t size = 0;
    if (!fs_romfs_file(a.name, &a.begin, &size, why)) return false;
    a.end = a.begin + size;
  }
  return true;
}

bool hid_input_record_set(const char* path, const char** why) {
  *why = "cannot create the file";
  // "fd:3": the descriptor the app gave the guest, a pipe whose other end it writes to the file
  // (app/jni/guest_file.h). The app's other names are absolute.
  const int fd = strcmp(path, "fd:3") == 0
                     ? fcntl(3, F_DUPFD_CLOEXEC, 4)
                     : open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
  if (fd < 0) return false;
  g_rec = fdopen(fd, "w");
  if (g_rec == nullptr) {
    close(fd);
    return false;
  }
  setvbuf(g_rec, nullptr, _IOLBF, 0);
  g_gx_on = true;
  fprintf(g_rec, "# --record-input (round 150): the input HID took from the app, per VBlank pair "
                 "(docs/guest-process.md section 11)\n");
  atexit(record_close);
  return true;
}

bool hid_input_script_set(const char* path, const char** why) {
  *why = "cannot read the file, or it is not smaller than 16777216 bytes";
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
  // One Anchor (288 bytes) per "@" line, not per line (review 201, non-blocker 8).
  size_t lines = 1, anchors = 0;
  for (size_t i = 0; i < size; ++i) {
    lines += text[i] == '\n';
    anchors += text[i] == '@' && (i == 0 || text[i - 1] == '\n');
  }
  g_script = static_cast<ScriptLine*>(malloc(lines * sizeof(ScriptLine)));
  g_anchors = static_cast<Anchor*>(malloc((anchors + 1) * sizeof(Anchor)));
  if (g_script == nullptr || g_anchors == nullptr) return false;
  // Lines end with '\n'; empty lines and lines that start with '#' are skipped. Up to the first
  // anchor a line's frame is absolute ("<frame>"), after one it counts from it ("+<frames>").
  for (const char* p = text; p < text + size;) {
    const char* end = static_cast<const char*>(memchr(p, '\n', size_t(text + size - p)));
    if (end == nullptr) end = text + size;
    if (end != p && *p == '@') {
      *why = "an anchor is not \"@ open /<name>\" or \"@ romfs /<path>\"";
      Anchor& a = g_anchors[g_anchor_count];
      if (!script_anchor(p, end, &a)) return false;
      a.first_line = g_script_count;
      ++g_anchor_count;
    } else if (end != p && *p != '#') {
      *why = "a line is not \"<frame> <buttons>\" with rising frames, or \"+<frames> <buttons>\" "
             "after an anchor";
      const bool relative = *p == '+';
      uint32_t frame = 0, pad = 0, cpad = 0, touch_xy = 0, touch_down = 0, event = 0;
      int32_t gyro[3] = {}, grav[3] = {};
      bool touch_part = false;
      if (relative != (g_anchor_count != 0) ||
          !script_line(p + relative, end, &frame, &pad, &cpad, gyro, grav, &touch_xy, &touch_down,
                       &event, &touch_part))
        return false;
      g_script_touch = g_script_touch || touch_part;
      // Rising within the anchor: the first line of an anchor may have any frame. Round 150: a
      // HOME or SLEEP line may share the frame of the line of buttons before it (the app's sample
      // and its event taken at one frame, record_event); it is then held after that line.
      const bool first = g_script_count == 0 ||
                         (g_anchor_count != 0 && g_anchors[g_anchor_count - 1].first_line == g_script_count);
      if (!first) {
        const ScriptLine& before = g_script[g_script_count - 1];
        if (frame < before.frame || (frame == before.frame && (event == 0 || before.event != 0)))
          return false;
      }
      g_script[g_script_count++] = {frame, pad, cpad, g_anchor_count, touch_xy, touch_down, event,
                                    {gyro[0], gyro[1], gyro[2]}, {grav[0], grav[1], grav[2]}};
    }
    p = end + 1;
  }
  free(text);
  *why = "the script has no line, or ends with an anchor";
  return g_script_count != 0 &&
         (g_anchor_count == 0 || g_anchors[g_anchor_count - 1].first_line != g_script_count);
}

void hid_input_gx_list(const void* list, uint32_t size) {
  if (!g_gx_on) return;
  const uint8_t* p = static_cast<const uint8_t*>(list);
  uint64_t h = g_gx_hash;
  for (uint32_t i = 0; i + 4 <= size; i += 4) {
    uint32_t w;
    memcpy(&w, p + i, 4);
    h = (h ^ w) * 1099511628211ull;
  }
  g_gx_hash = h;
  ++g_gx_lists;
}

// --- savestates (state.h, docs/savestate.md) -------------------------------------------------
// Not stored but derived (round 214): the gravity held, the script's line before the next
// (script_held_gravity; the app's next sample gives its own).
// Stored: the GX fingerprint; the block and the five events (HID's own references) as indices;
// the pad, circle pad and entry state, the update counters, the accelerometer; the gyroscope's
// flag, update count, the frame's turn (the script line's held turn) and the carry; the script's
// cursors (the next line, the next anchor, each anchor's frame, the touch held) with the
// script's hash, since the script itself is the loading run's own --input-script. Not stored:
// the app's angles read last (g_gyro_angle): the loaded run reads another boundary file, whose
// angles start again, so its first sample only gives the angles for the next difference;
// the recorder (--record-input), a file of the app's play the game never reads - a save goes on
// recording it, and a loaded run is not recorded, since its recording would not replay from the
// start (main.cpp) - and the app's last sample (g_app_*), which only --boundary writes.

void hid_gx_state_save(StateGx* s) {
  *s = StateGx{};
  s->hash = g_gx_hash;
  s->lists = g_gx_lists;
}

void hid_gx_state_load(const StateGx& s) {
  g_gx_hash = s.hash;
  g_gx_lists = s.lists;
}

namespace {
// FNV-1a 64 of the script as hid_input_script_set parsed it: every line's words, then every
// anchor's kind, name, first line and RomFS range. A load needs the same script.
uint64_t script_hash() {
  uint64_t h = 14695981039346656037ull;
  auto add = [&h](const void* p, size_t n) {
    for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 1099511628211ull;
  };
  add(&g_script_count, 4);
  add(&g_anchor_count, 4);
  for (uint32_t i = 0; i < g_script_count; ++i) {
    const ScriptLine& l = g_script[i];
    const uint32_t w[10] = {l.frame,    l.pad,        l.cpad,  l.anchor,
                            l.touch_xy, l.touch_down, l.event, uint32_t(l.gyro[0]),
                            uint32_t(l.gyro[1]), uint32_t(l.gyro[2])};
    add(w, sizeof w);
    // Round 214: a line's gravity only when it has one, so that a script without GRAV hashes
    // as before (its savestates still load).
    if (l.grav[0] != 0 || l.grav[1] != 0 || l.grav[2] != 0) add(l.grav, sizeof l.grav);
  }
  for (uint32_t i = 0; i < g_anchor_count; ++i) {
    const Anchor& a = g_anchors[i];
    const uint8_t kind = uint8_t(a.kind);
    add(&kind, 1);
    add(a.name, strlen(a.name) + 1);
    add(&a.first_line, 4);
    add(&a.begin, 8);
    add(&a.end, 8);
  }
  return h;
}
}  // namespace

void hid_state_account() {
  object_account(g_shared);
  for (KObject* e : g_events) object_account(e);
}

uint32_t hid_state_save(StateHid* s, uint32_t* anchor_frames) {
  *s = StateHid{};
  s->shared = state_index(g_shared);
  for (uint32_t i = 0; i < 5; ++i) s->events[i] = state_index(g_events[i]);
  s->pad = g_pad;
  s->cpad = g_cpad;
  s->entry_pad = g_entry_pad;
  s->pad_updates = g_pad_updates;
  s->accel_on = g_accel_on;
  s->accel_updates = g_accel_updates;
  s->script_lines = g_script_count;
  s->script_next = g_script_next;
  s->anchors = g_anchor_count;
  s->anchor_next = g_anchor_next;
  s->frame_now = g_frame_now;
  s->touch_xy = g_script_touch_xy;
  s->touch_down = g_script_touch_down;
  s->script_hash = script_hash();
  s->gyro_on = g_gyro_on;
  s->gyro_entries = g_gyro_entries;
  memcpy(s->gyro_turn, g_gyro_turn, sizeof s->gyro_turn);
  memcpy(s->gyro_residual, g_gyro_residual, sizeof s->gyro_residual);
  for (uint32_t i = 0; i < g_anchor_count; ++i) anchor_frames[i] = g_anchors[i].frame;
  return g_anchor_count;
}

uint32_t hid_state_anchors() { return g_anchor_count; }

const char* hid_state_check(const StateHid& s, const uint32_t* anchor_frames, const StateObject* objects,
                            uint32_t n, uint32_t frames) {
  // The block and its events are made together by GetIPCHandles: all or none, the block of
  // kSharedSize mapped read-only (c 1, MapMemoryBlock), the events ONESHOT.
  bool ok = state_index_ok(s.shared, objects, n, ObjKind::memory_block) &&
            (s.shared == kStateNone || (objects[s.shared].a == kSharedSize && objects[s.shared].c == 1));
  for (uint32_t e : s.events)
    ok = ok && state_index_ok(e, objects, n, ObjKind::event) && (e == kStateNone) == (s.shared == kStateNone) &&
         (e == kStateNone || objects[e].a == kResetOneshot);
  // What hid_input_frame writes: the twelve buttons, a circle pad in range, a touch on the
  // bottom screen; the counters and flags; the frames no later than the state's.
  const int32_t cx = int16_t(s.cpad & 0xFFFF), cy = int16_t(s.cpad >> 16);
  ok = ok && (s.pad & ~0xFFFu) == 0 && cx >= -kCpadMax && cx <= kCpadMax && cy >= -kCpadMax &&
       cy <= kCpadMax && s.accel_on <= 1 && s.gyro_on <= 1 && s.touch_down <= 1 &&
       (s.touch_down == 1 || s.touch_xy == 0) && (s.touch_xy & 0xFFFF) < 320 && (s.touch_xy >> 16) < 240 &&
       s.frame_now <= frames && s.script_next <= s.script_lines && s.anchor_next <= s.anchors;
  for (uint32_t i = 0; ok && i < s.anchors; ++i)
    ok = i < s.anchor_next ? anchor_frames[i] <= frames : anchor_frames[i] == 0;
  // A carry gyro_frame leaves: within kGyroResidualMax (it stops before a larger one), not a NaN.
  for (double r : s.gyro_residual) ok = ok && r <= kGyroResidualMax && r >= -kGyroResidualMax;
  if (!ok) return "the hid:USER record is malformed";
  if (s.script_lines != g_script_count || s.anchors != g_anchor_count || s.script_hash != script_hash())
    return "the hid:USER record was saved with another --input-script";
  return nullptr;
}

void hid_state_load(const StateHid& s, const uint32_t* anchor_frames, KObject* const* objects) {
  g_shared = state_object(s.shared, objects);
  for (uint32_t i = 0; i < 5; ++i) g_events[i] = state_object(s.events[i], objects);
  g_pad = s.pad;
  g_cpad = s.cpad;
  g_entry_pad = s.entry_pad;
  g_pad_updates = s.pad_updates;
  g_accel_on = s.accel_on != 0;
  g_accel_updates = s.accel_updates;
  g_gyro_on = s.gyro_on != 0;
  g_gyro_entries = s.gyro_entries;
  memcpy(g_gyro_turn, s.gyro_turn, sizeof g_gyro_turn);
  memcpy(g_gyro_residual, s.gyro_residual, sizeof g_gyro_residual);
  g_gyro_angle_taken = false;
  g_script_next = s.script_next;
  script_held_gravity(g_grav);
  g_anchor_next = s.anchor_next;
  g_frame_now = s.frame_now;
  g_script_touch_xy = s.touch_xy;
  g_script_touch_down = s.touch_down;
  for (uint32_t i = 0; i < g_anchor_count; ++i) g_anchors[i].frame = anchor_frames[i];
}

bool hid_input_gx_hash_set(const char* every, const char** why) {
  *why = "not a number of frames from 1 to 1000000";
  char* end = nullptr;
  const unsigned long n = strtoul(every, &end, 10);
  if (end == every || *end != 0 || n == 0 || n > 1000000 || every[0] == '-' || every[0] == '+')
    return false;
  g_gx_every = uint32_t(n);
  g_gx_on = true;
  return true;
}

uint32_t hid_input_frame(uint32_t frame, uint64_t ticks, KObject** events) {
  g_frame_now = frame;
  gx_checkpoint(frame);
  if (g_shared == nullptr || g_shared->b == 0) return 0;
  // The source of this frame's input: the script when there is one (D12: it stays the test
  // tool, and a run with both reads nothing from the app), else the app's latest sample through
  // the boundary (round 082, ledger A177), else none: nothing is written (A66).
  uint32_t touch_xy = 0, touch_down = 0, n = 0;
  bool app = false;
  int32_t turn[3] = {};   // the gyroscope's turn of this frame (round 210)
  memcpy(turn, g_gyro_turn, sizeof turn);
  int32_t grav[3] = {};   // the gravity of this frame (round 214)
  memcpy(grav, g_grav, sizeof grav);
  if (g_script_count != 0) {
    // A line is due at its frame; an anchor's line at the anchor's frame plus its own, once the
    // anchor was seen (both at most 999999999: the sum fits).
    for (; g_script_next < g_script_count; ++g_script_next) {
      const ScriptLine& line = g_script[g_script_next];
      if (line.anchor != 0 && line.anchor > g_anchor_next) break;   // not seen yet
      const uint32_t due = line.frame + (line.anchor != 0 ? g_anchors[line.anchor - 1].frame : 0);
      if (due > frame) break;
      // Round 132: a HOME or SLEEP line queues its notification with APT, whose event comes
      // first in events[]; the buttons stay as they are. A second one in the same frame stops
      // in apt_notify (one notification at a time), so events[] holds at most three.
      if (line.event != 0) {
        n = put_event(events, n, apt_notify(line.event));
        continue;
      }
      g_pad = line.pad;
      g_cpad = line.cpad;
      memcpy(turn, line.gyro, sizeof turn);
      memcpy(grav, line.grav, sizeof grav);
      g_script_touch_xy = line.touch_xy;
      g_script_touch_down = line.touch_down;
    }
    // Round 123: a script with touches writes the touch section as the app's samples do (below).
    touch_xy = g_script_touch_xy, touch_down = g_script_touch_down;
  } else {
    // pad: this frame's buttons, the latch applied (boundary::take_input, round 096): a
    // button pressed and released since the last frame is pressed in this one.
    uint32_t pad = 0, latched = 0, cpad = 0, angle[3] = {};
    if (!capture_boundary_input(&pad, &latched, &touch_xy, &touch_down, &cpad, angle, grav))
    {
      const int32_t none[3] = {};
      gyro_take(frame, none);   // no input source: no turn, no gravity
      grav_take(frame, none);
      return gyro_frame(ticks, events, accel_frame(ticks, events, 0, none));
    }
    // Round 214: a gravity word beyond +-kGravityMax is no sample the app writes (boundary.h).
    for (int i = 0; i < 3; ++i)
      if (grav[i] < -boundary::kGravityMax || grav[i] > boundary::kGravityMax)
        hle_stop("boundary input: gravity %d %d %d is not a sample the app writes", int(grav[0]),
                 int(grav[1]), int(grav[2]));
    // Round 210: the turn since the sample before, modulo 2^32 (boundary.h, "Motion"); the
    // process's first sample only gives the angles to take the next difference to.
    for (int i = 0; i < 3; ++i)
      turn[i] = g_gyro_angle_taken ? boundary::gyro_delta(angle[i], g_gyro_angle[i]) : 0;
    memcpy(g_gyro_angle, angle, sizeof g_gyro_angle);
    g_gyro_angle_taken = true;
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
    // Round 138: the app's HOME or SLEEP goes where a script's HOME or SLEEP line goes (round
    // 132, above): queued with APT, its event first in events[]; held while APT cannot take it.
    // Round 150: the record holds the sample as taken here, then the event taken with it. A new
    // mark count (the app's L3, boundary.h "Marks") goes into the log and the record.
    record_sample(frame, pad, cpad, turn, grav, touch_xy, touch_down);
    if (const uint32_t mark = capture_boundary_mark(); mark != g_app_mark) {
      g_app_mark = mark;
      fprintf(stderr, "guest: input mark %u at frame %u\n", unsigned(mark), unsigned(frame));
      record_mark(frame, mark);
    }
    if (const uint32_t event = capture_boundary_event(frame, apt_can_notify()); event != 0) {
      record_event(frame, event);
      n = put_event(events, n, apt_notify(event));
    }
    // The app's circle pad goes where the script's CPAD goes (round 096): one path below.
    g_cpad = cpad;
    app = true;
  }
  gyro_take(frame, turn);
  grav_take(frame, grav);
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
  if (app || g_script_touch) {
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
  n = put_event(events, n, g_events[0]);
  n = put_event(events, n, g_events[1]);
  return gyro_frame(ticks, events, accel_frame(ticks, events, n, g_grav));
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
      // No request words. Reply: header, result. The game sends it at start-up and again when
      // the ocarina is taken out (site 0x004370CC, from 0x002FE094) and ignores the result. No
      // sensor exists here; from the next frame on HID updates the section (accel_frame).
      g_accel_on = true;
      cmd[0] = ipc_header(0x11, 1, 0);
      cmd[1] = 0;                  // result
      return;
    }
    case 0x00120000: {  // DisableAccelerometer (docs/reference/HID_DisableAccelerometer - 3dbrew.html)
      // No request words. Reply: header, result. The game sends it when the ocarina is put away
      // (site 0x0044A514, from 0x0030E318) and ignores the result. From the next frame on HID
      // no longer updates the accelerometer section nor signals its event (accel_frame), until
      // the next EnableAccelerometer; what was written stays.
      g_accel_on = false;
      cmd[0] = ipc_header(0x12, 1, 0);
      cmd[1] = 0;                  // result
      return;
    }
    case 0x00130000: {  // EnableGyroscopeLow (docs/reference/HID_EnableGyroscopeLow - 3dbrew.html)
      // No request words. Reply: header, result. The game sends it once (site 0x004232B4, from
      // 0x0041B8D4) and ignores the result. From the next frame on HID writes the gyroscope
      // section and signals its event at every update (gyro_frame). What was carried before a
      // Disable is dropped; the turn of the frames while disabled never reached the carry (the
      // app's angles are differenced at every frame, gyro_frame drops the turn while off), so
      // nothing made while disabled lands after the Enable.
      g_gyro_on = true;
      for (double& r : g_gyro_residual) r = 0;
      cmd[0] = ipc_header(0x13, 1, 0);
      cmd[1] = 0;                  // result
      return;
    }
    case 0x00140000: {  // DisableGyroscopeLow (docs/reference/HID_DisableGyroscopeLow - 3dbrew.html)
      // No request words. Reply: header, result. The game sends it from 0x00400EC8 (0x00400E7C,
      // called from 0x003FB380) and does not read the result. From the next frame on HID no
      // longer updates the gyroscope nor signals its event (gyro_frame), until the next
      // EnableGyroscopeLow; what was written stays, and the app's turns go on being taken (and
      // dropped), so that an Enable later does not give the game the turn made while disabled.
      g_gyro_on = false;
      cmd[0] = ipc_header(0x14, 1, 0);
      cmd[1] = 0;                  // result
      return;
    }
    case 0x00150000: {  // GetGyroscopeLowRawToDpsCoefficient
      // docs/reference/HID_GetGyroscopeLowRawToDpsCoefficient - 3dbrew.html: no request
      // words; reply header, result, word 2 a 32-bit float (kRawToDps). The game asks once
      // (site 0x0044A590, from 0x00436724), a failure is fatal (0x00436730), and it divides by
      // the coefficient (0x00436774): it must not be zero.
      cmd[0] = ipc_header(0x15, 2, 0);
      cmd[1] = 0;                  // result
      memcpy(&cmd[2], &kRawToDps, 4);
      return;
    }
    case 0x00160000: {  // GetGyroscopeLowCalibrateParam
      // docs/reference/HID_GetGyroscopeLowCalibrateParam - 3dbrew.html: no request words;
      // reply header, result, words 2-6 the parameters (kCalibrate). The game asks once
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
