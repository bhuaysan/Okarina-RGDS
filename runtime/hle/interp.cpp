// The picture in between. The game's world moves once per step, and a step lasts two VBlanks. With
// the lever each step is drawn twice: at the first VBlank half way between the last step and this
// one, at the second as the game draws it. No picture comes later than without the lever.
//
// What was found in code.elf (USA Rev 1, llvm-objdump) and in a savestate of the boss recording:
// - The main loop (0x00416344-0x004163C8) calls the frame's start 0x004198F0, the logic, then the
//   draw 0x00418B88(renderer, state). The start empties the model queues and sets the present's
//   earliest VBlank (+0x8C) to the VBlank count + 2; the present (0x003FD27C) adds the VBlanks it
//   took to +0x88.
// - The renderer (0x005BE5B8) holds the camera at +0xFC and the queues at +0x180: pairs of a model
//   and a kind byte, the arrays at queue +0x20, +0x24 and +0x28 with their counts at +0x08, +0x0C
//   and +0x10, and a fourth array at +0x2130 with its count at +0x212C (0x00422488, 0x004224E8).
// - The camera: eye, look-at and up at +48, +60, +72, three 4x4 projections at +84, +148, +212, the
//   3x4 view matrices at +276 and +324, the first view's rotation transposed at +372. In the
//   savestate the eye is -R^T t of the view at +276, to the digits printed.
// - A model of kind 0 has its pose at +4; the pose's +0x14 points to one 3x4 world matrix per bone
//   (accessor 0x003478BC). The draw multiplies them with the view only when it makes the command
//   list (0x00452914 -> 0x002DD5D4), so changing them before the draw is enough. The pose's +0x24
//   is the size of its arrays, 180 bytes a bone: 1, 17 and 25 bones in the savestate, where the
//   array before it (+0x10) is 48 bytes a bone long. A model of kind 1 has its matrix at +12
//   (0x00422940).
// - The draw also does work that belongs to the step: it sorts the queue (0x0041AC64) and runs
//   seven updates (0x004191E0-0x00419250). Run twice, the game crashed at a scene change (a queued
//   model was freed). So the picture in between does this work and the true one leaves it out; both
//   then draw what the one draw would. The picture in between leaves the bottom screen out.
//
// Rotations: with q1 and q2 on the same side, (q1 + q2) / |q1 + q2| is the rotation half way
// between two (the midpoint of the arc), so no axis shrinks and a fast turn is not flattened.
#include "interp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../shared/boundary.h"
#include "ipc.h"
#include "svc_handlers.h"
#ifdef BOSS_GAME
#include "state.h"
#include "game-steps.h"
#endif

namespace {

// Where the blend is left out: a jump, not a movement. Measured over the boss recording (6444 steps,
// the matrices' changes logged before the blend):
// - The camera's eye went up to 170 units a step while it moved, its direction turned by up to 50
//   degrees (cosine 0.65) and its look-at went up to 99; at the cuts the eye went 302 or more, or
//   the look-at 297 or more, or the direction turned by more than 90 degrees.
// - Of 327000 matrices 119 went 300 to 500 a step, four up to 587 (debris), and the others of more
//   than 500 all went more than 1000: models put somewhere else, or taken from their pool at a
//   height of 5000.
// ASSUMPTION: other scenes have the same gaps; flips if a picture in between shows something
// between two places, or a fast movement stutters.
constexpr float kCameraJump = 250.0f, kTargetJump = 200.0f, kModelJump = 500.0f;   // game units
constexpr float kCameraTurnCos = 0.5f;   // 60 degrees
// A model's turn has no such limit: debris turns 115 degrees a step, evenly, and the middle of the
// shorter way is right up to 180.
constexpr float kAnyTurn = -2.0f;

// The app's load. The guest's own lateness (the earliest VBlank above) does not see an app that
// falls behind: the guest then waits for a free frame slot, its VBlanks slow with it, and every step
// looks on time. On the RG DS Plus (2026-12-17, the boss recording replayed with --lever 1080) the
// guest ran at 57.1 VBlanks a second, 93.5 % of the top pictures were on time and 8.9 s of sound
// were lost, with "0 late". So the step also asks how many published frames the app has not read
// (capture_backlog): at kBehind or more the step has one picture, and the pictures in between come
// back after kCalmSteps steps in a row below it, so the rate does not flip at every step.
// Measured on the Plus (2026-12-17, hyrule and boss with --lever 1080, one replay each): with the
// pictures in between a backlog of 2 is the normal state (5651 of 6881 steps in hyrule), so 2 as
// kBehind left 38 % of hyrule's steps blended; 3 (the slots full, the next publish waits) left 92 %
// in hyrule and 74 % in boss. Boss then had 97.1 % of the top pictures on time and 14136 audio
// frames of silence, against 93.5 % and 426930 without this check.
// ASSUMPTION: a full queue is a soon enough sign; flips if a scene loses sound or speed with the
// lever and not without it.
constexpr uint32_t kBehind = 3, kCalmSteps = 8;
constexpr uint32_t kBacklogKinds = 4;   // interp_report's counts: backlog 0, 1, 2, 3 or more
// The sooner sign: the app's render thread's share of CPU time (boundary.h app_busy_us) over the
// last kBusySteps steps. At kBusyPercent or more the step counts as behind, as a full queue does.
// CPU time, not wall time: the Plus's render thread waits in its swap for a buffer the display
// holds, about 5 ms a picture with the pictures in between (2026-12-17, boss, --lever 1080), and
// a share of wall time put 1739 of hyrule's 6882 steps over 90 % in a replay that kept time.
// With it (two replays each, 2026-12-17, --lever 1080): boss 97.64 and 97.57 % of the top pictures
// on time, 7 late by 2 or more refreshes in each, no silence in the window, 69 and 70 % of the
// steps blended; hyrule 99.70 and 99.69 %, 69 and 74 % blended. kCalmSteps 4 in place of 8 gave
// hyrule 61 % and boss 76 % blended at 99.48 and 97.22 %: no gain, so 8 stays.
// ASSUMPTION: the CPU is the Plus's limit and 90 % of it leaves room for the picture in between;
// flips if the share's counts of interp_report show the boss replay's late pictures at a lower
// share, or a scene that keeps time with the lever losing most of its pictures in between.
constexpr uint32_t kBusyPercent = 90, kBusySteps = 4;
constexpr uint32_t kBusyKinds = 12;   // interp_report's counts: 0-9 %, ..., 100-109 %, 110 % or more

// Renderer and camera offsets (above).
constexpr uint32_t kCamera = 0xFC, kElapsed = 0x88, kEarliest = 0x8C, kSmoothed = 356, kQueue = 0x180;
constexpr uint32_t kCamEye = 48, kCamFloats = 9 + 48 + 12 + 12 + 12;   // +48 to +420: eye, look-at, up, then
constexpr uint32_t kFEye = 0, kFAt = 3, kFProj = 9, kFView = 57, kFView2 = 69, kFTurn = 81;
static_assert(kCamEye + kFProj * 4 == 84 && kCamEye + kFView * 4 == 276 && kCamEye + kFView2 * 4 == 324 &&
              kCamEye + kFTurn * 4 == 372);

enum class Step : uint8_t {
  idle,      // no draw, or one that runs as the game's
  between,   // the picture in between is being drawn
  again,     // the true picture follows it and has not passed the updates yet
};
Step g_step = Step::idle;
uint32_t g_vblank_count = 0;

struct Model {
  uint32_t matrices;   // guest address of the first one: the key
  uint32_t model, data, bones;
  uint32_t first;      // index of its first matrix
};
constexpr uint32_t kModels = 2048, kMatrices = 8192, kSlots = 4096;   // the rest is not blended
constexpr uint32_t kBonesMost = 256;
struct History {
  bool valid;
  uint32_t camera;
  float cam[kCamFloats];
  uint32_t models, matrices;
  Model model[kModels];
  float m[kMatrices][12];
  uint16_t slot[kSlots];   // open addressing by Model::matrices; index + 1, 0 free
};
History g_history[2];
History* g_now = &g_history[0];
History* g_before = &g_history[1];
bool g_camera_blended = false, g_scene_blended = false;
uint32_t g_elapsed = 0, g_earliest = 0, g_smoothed = 0;

struct {
  uint64_t steps, between, late, cut, behind, off, models, bones, moved, fresh, jumped;
  uint64_t backlog[kBacklogKinds];
} g_count;
uint32_t g_calm = kCalmSteps;   // consecutive steps without any overload signal
uint64_t g_busy_count[kBusyKinds];   // steps by the app's busy share
uint64_t g_busy_steps = 0;           // steps left out for the busy share alone
#ifdef BOSS_GAME
uint64_t g_audio_steps = 0;          // low audio with neither a full queue nor a busy app
#endif
struct BusySample {
  uint64_t ns;    // a step's begin, CLOCK_MONOTONIC
  uint32_t busy;  // app_busy_us then
};
BusySample g_busy_ring[kBusySteps];
uint32_t g_busy_next = 0, g_busy_have = 0;

// The app's CPU share over the last kBusySteps steps, in percent; -1 while there are fewer, or
// when they span a second or more (a pause or a load), which starts the count again.
int busy_percent() {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  const BusySample now = {uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec), capture_app_busy_us()};
  BusySample& oldest = g_busy_ring[g_busy_next];
  int share = -1;
  if (g_busy_have == kBusySteps) {
    const uint64_t wall_us = (now.ns - oldest.ns) / 1000;
    if (wall_us > 0 && wall_us < 1000000) share = int(uint64_t(uint32_t(now.busy - oldest.busy)) * 100 / wall_us);
    else g_busy_have = 0;
  }
#ifdef BOSS_GAME
  // Before the first completed record the app has not published a CPU
  // clock reading. Subtracting zero would include player initialization.
  if (boss_steps::initialized_only && oldest.busy == 0) share = -1;
#endif
  oldest = now;
  g_busy_next = (g_busy_next + 1) % kBusySteps;
  if (g_busy_have < kBusySteps) ++g_busy_have;
  return share;
}

uint32_t& word(uint32_t at) { return *reinterpret_cast<uint32_t*>(uintptr_t(at)); }
void* guest(uint32_t at) { return reinterpret_cast<void*>(uintptr_t(at)); }

uint32_t slot_of(uint32_t key) { return (key * 2654435761u) >> 20; }
static_assert(kSlots == 1u << 12);

// The model with these matrices, or nullptr; *at is where it is or would go.
const Model* find(const History& h, uint32_t key, uint32_t* at) {
  uint32_t i = slot_of(key);
  for (; h.slot[i] != 0; i = (i + 1) % kSlots)
    if (h.model[h.slot[i] - 1].matrices == key) {
      *at = i;
      return &h.model[h.slot[i] - 1];
    }
  *at = i;
  return nullptr;
}

float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

struct Turn {
  float axis[3][3];   // the columns of a 3x4 matrix, made unit length
  float length[3];
  bool mirrored;      // axis[2] is turned round, so that the three are a rotation
};
// False when a column has no length; *rigid says whether the columns stand at right angles.
bool split(const float* m, Turn* t, bool* rigid) {
  for (int c = 0; c < 3; ++c) {
    const float v[3] = {m[c], m[4 + c], m[8 + c]};
    t->length[c] = sqrtf(dot(v, v));
    if (!(t->length[c] > 1e-6f)) return false;
    for (int r = 0; r < 3; ++r) t->axis[c][r] = v[r] / t->length[c];
  }
  const float(*a)[3] = t->axis;
  *rigid = fabsf(dot(a[0], a[1])) < 1e-3f && fabsf(dot(a[0], a[2])) < 1e-3f && fabsf(dot(a[1], a[2])) < 1e-3f;
  const float cross[3] = {a[0][1] * a[1][2] - a[0][2] * a[1][1], a[0][2] * a[1][0] - a[0][0] * a[1][2],
                          a[0][0] * a[1][1] - a[0][1] * a[1][0]};
  t->mirrored = dot(cross, a[2]) < 0;
  if (t->mirrored)
    for (float& v : t->axis[2]) v = -v;
  return true;
}

// The unit quaternion (w, x, y, z) of a rotation with columns a, by its largest component.
void quaternion(const float a[3][3], float* q) {
  const float xx = a[0][0], yy = a[1][1], zz = a[2][2];
  const float s[4] = {1 + xx + yy + zz, 1 + xx - yy - zz, 1 - xx + yy - zz, 1 - xx - yy + zz};
  int k = 0;
  for (int i = 1; i < 4; ++i)
    if (s[i] > s[k]) k = i;
  const float wx = a[1][2] - a[2][1], wy = a[2][0] - a[0][2], wz = a[0][1] - a[1][0];
  const float xy = a[1][0] + a[0][1], xz = a[2][0] + a[0][2], yz = a[2][1] + a[1][2];
  const float row[4][4] = {{s[0], wx, wy, wz}, {wx, s[1], xy, xz}, {wy, xy, s[2], yz}, {wz, xz, yz, s[3]}};
  const float n = 1 / (2 * sqrtf(s[k]));
  for (int i = 0; i < 4; ++i) q[i] = row[k][i] * n;
}

// The 3x3 part of `out` half way between those of a and b. False, and nothing written, when there
// is no such thing: a column without length, a mirror image on one side only, or a turn whose
// cosine is below turn_cos.
bool blend_turn(const float* a, const float* b, float turn_cos, float* out) {
  Turn ta, tb;
  bool ra, rb;
  if (!split(a, &ta, &ra) || !split(b, &tb, &rb) || ta.mirrored != tb.mirrored) return false;
  float axis[3][3];
  if (ra && rb) {
    float p[4], q[4];
    quaternion(ta.axis, p);
    quaternion(tb.axis, q);
    float d = p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3];
    const float side = d < 0 ? -1.0f : 1.0f;
    d *= side;
    if (2 * d * d - 1 < turn_cos) return false;   // the cosine of the whole turn
    float n = 0;
    for (int i = 0; i < 4; ++i) p[i] += side * q[i], n += p[i] * p[i];
    n = 1 / sqrtf(n);
    const float w = p[0] * n, x = p[1] * n, y = p[2] * n, z = p[3] * n;
    const float c[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)},
                           {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)},
                           {2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)}};
    memcpy(axis, c, sizeof axis);
  } else {
    // Sheared (a bone under an unevenly scaled one): each axis on its own, at its mean length.
    for (int c = 0; c < 3; ++c) {
      const float turn = dot(ta.axis[c], tb.axis[c]);
      if (turn < turn_cos || turn < -0.99f) return false;   // opposite axes have no middle
      float v[3];
      for (int r = 0; r < 3; ++r) v[r] = ta.axis[c][r] + tb.axis[c][r];
      const float n = 1 / sqrtf(dot(v, v));
      for (int r = 0; r < 3; ++r) axis[c][r] = v[r] * n;
    }
  }
  for (int c = 0; c < 3; ++c) {
    const float length = (ta.length[c] + tb.length[c]) * (c == 2 && ta.mirrored ? -0.5f : 0.5f);
    for (int r = 0; r < 3; ++r) out[4 * r + c] = axis[c][r] * length;
  }
  return true;
}

bool far(const float* a, const float* b, uint32_t stride, float limit) {
  float d = 0;
  for (uint32_t i = 0; i < 3; ++i) {
    const float x = a[i * stride] - b[i * stride];
    d += x * x;
  }
  return !(d <= limit * limit);   // a NaN is far
}

// The place a view matrix looks from: -A^-1 t. False when it has no inverse.
bool eye_of(const float* v, float* eye) {
  const float c[3][3] = {
      {v[5] * v[10] - v[6] * v[9], v[2] * v[9] - v[1] * v[10], v[1] * v[6] - v[2] * v[5]},
      {v[6] * v[8] - v[4] * v[10], v[0] * v[10] - v[2] * v[8], v[2] * v[4] - v[0] * v[6]},
      {v[4] * v[9] - v[5] * v[8], v[1] * v[8] - v[0] * v[9], v[0] * v[5] - v[1] * v[4]}};
  const float det = v[0] * c[0][0] + v[1] * c[1][0] + v[2] * c[2][0];
  if (!(fabsf(det) > 1e-9f)) return false;
  for (int r = 0; r < 3; ++r) eye[r] = -(c[r][0] * v[3] + c[r][1] * v[7] + c[r][2] * v[11]) / det;
  return true;
}

bool blend_view(const float* a, const float* b, float* out) {
  if (memcmp(a, b, 48) == 0) return memcpy(out, b, 48), true;
  float ea[3], eb[3], e[3], v[12];
  if (!eye_of(a, ea) || !eye_of(b, eb) || far(ea, eb, 1, kCameraJump) || !blend_turn(a, b, kCameraTurnCos, v))
    return false;
  for (int i = 0; i < 3; ++i) e[i] = (ea[i] + eb[i]) * 0.5f;
  for (int r = 0; r < 3; ++r) v[4 * r + 3] = -(v[4 * r] * e[0] + v[4 * r + 1] * e[1] + v[4 * r + 2] * e[2]);
  memcpy(out, v, sizeof v);
  return true;
}

float g_cam_between[kCamFloats];

// The camera half way, into g_cam_between; false at a cut.
bool blend_camera(const float* a, const float* b) {
  float* out = g_cam_between;
  if (far(a + kFEye, b + kFEye, 1, kCameraJump) || far(a + kFAt, b + kFAt, 1, kTargetJump)) return false;
  if (!blend_view(a + kFView, b + kFView, out + kFView) || !blend_view(a + kFView2, b + kFView2, out + kFView2))
    return false;
  for (uint32_t i = 0; i < kFView; ++i) out[i] = (a[i] + b[i]) * 0.5f;   // eye, look-at, up, projections
  memcpy(out + kFTurn, b + kFTurn, 48);
  return memcmp(a + kFTurn, b + kFTurn, 48) == 0 ||
         blend_turn(a + kFTurn, b + kFTurn, kCameraTurnCos, out + kFTurn);
}

bool no_length(const float* m) {
  for (int c = 0; c < 3; ++c)
    if (!(m[c] * m[c] + m[4 + c] * m[4 + c] + m[8 + c] * m[8 + c] > 1e-12f)) return true;
  return false;
}

// One 3x4 world matrix half way; false: there is no such thing.
bool blend_matrix(const float* a, const float* b, float* out) {
  if (far(a + 3, b + 3, 4, kModelJump)) return false;
  if (no_length(a) || no_length(b)) {
    // Scaled to nothing on one side (it appears or goes) or on both (hidden): no turn to keep.
    for (int i = 0; i < 12; ++i) out[i] = (a[i] + b[i]) * 0.5f;
    return true;
  }
  if (!blend_turn(a, b, kAnyTurn, out)) return false;
  for (int r = 0; r < 3; ++r) out[4 * r + 3] = (a[4 * r + 3] + b[4 * r + 3]) * 0.5f;
  return true;
}

void remember(uint32_t model, uint32_t kind) {
  History& h = *g_now;
  Model m = {0, model, 0, 1, h.matrices};
  if (!guest_range_ok(model, 12 + 48)) return;
  if (kind == 0) {
    const uint32_t pose = word(model + 4);
    if (!guest_range_ok(pose, 0x28)) return;
    const uint32_t bytes = word(pose + 0x24);
    m.matrices = word(pose + 0x14);
    m.data = word(pose);
    m.bones = bytes / 180;
    if (bytes % 180 != 0 || m.bones == 0 || m.bones > kBonesMost || word(pose + 0x10) + m.bones * 48 != m.matrices)
      return;
  } else if (kind == 1) {
    m.matrices = model + 12;
    m.data = word(model + 4);
  } else {
    return;
  }
  uint32_t at;
  if (h.models == kModels || h.matrices + m.bones > kMatrices || (m.matrices & 3) != 0 ||
      !guest_range_writable(m.matrices, m.bones * 48) || find(h, m.matrices, &at) != nullptr)
    return;   // queued twice (two lists): once is enough
  memcpy(h.m[h.matrices], guest(m.matrices), m.bones * 48);
  h.matrices += m.bones;
  h.model[h.models++] = m;
  h.slot[at] = uint16_t(h.models);
}

void remember_models(uint32_t renderer) {
  const uint32_t q = renderer + kQueue;
  const uint32_t list[4][2] = {{word(q + 0x20), word(q + 0x08)}, {word(q + 0x24), word(q + 0x0C)},
                               {word(q + 0x28), word(q + 0x10)}, {q + 0x2130, word(q + 0x212C)}};
  for (const auto& l : list) {
    if (l[1] > kModels || !guest_range_ok(l[0], l[1] * 8)) continue;
    for (uint32_t i = 0; i < l[1]; ++i)
      if (const uint32_t model = word(l[0] + i * 8)) remember(model, word(l[0] + i * 8 + 4) & 0xFF);
  }
}

void blend_models() {
  for (uint32_t i = 0; i < g_now->models; ++i) {
    const Model& m = g_now->model[i];
    ++g_count.models;
    uint32_t at;
    const Model* p = find(*g_before, m.matrices, &at);
    if (p == nullptr || p->model != m.model || p->data != m.data || p->bones != m.bones) {
      ++g_count.fresh;
      continue;
    }
    // All of a model or nothing of it: one bone left behind would tear it.
    float half[kBonesMost][12];
    uint32_t moved = 0, b = 0;
    for (; b < m.bones; ++b) {
      const float *then = g_before->m[p->first + b], *now = g_now->m[m.first + b];
      if (memcmp(then, now, 48) == 0)
        memcpy(half[b], now, 48);
      else if (blend_matrix(then, now, half[b]))
        ++moved;
      else
        break;
    }
    g_count.bones += m.bones;
    if (b < m.bones) {
      ++g_count.jumped;
    } else if (moved != 0) {
      memcpy(guest(m.matrices), half, m.bones * 48);
      g_count.moved += moved;
    }
  }
}

void restore_models() {
  for (uint32_t i = 0; i < g_now->models; ++i) {
    const Model& m = g_now->model[i];
    memcpy(guest(m.matrices), g_now->m[m.first], m.bones * 48);
  }
}

void put_camera(const float* from) { memcpy(guest(g_now->camera + kCamEye), from, sizeof g_now->cam); }

}  // namespace

void interp_set(uint32_t vblank_count) { g_vblank_count = vblank_count; }

void interp_begin(GuestCpu* cpu) {
  const uint32_t r = cpu->r[0];
  cpu->r[2] = 0;
  // Switched off (the app's menu, boundary.h app_interp; without the boundary: unless --lever
  // asked for them): the step is drawn as the game draws it, and nothing is kept, so the first
  // step after switching on again is one picture, as after a cut.
  if (!capture_interp_wanted((lever_mask() & kLeverInterp) != 0)) {
    g_step = Step::idle;
    g_now->valid = g_before->valid = false;
    g_busy_have = 0;
    ++g_count.steps, ++g_count.off;
    return;
  }
  History* last = g_now;
  g_now = g_before;
  g_before = last;
  g_now->valid = false;
  g_now->models = g_now->matrices = 0;
  memset(g_now->slot, 0, sizeof g_now->slot);
  g_step = Step::idle;
  const uint32_t camera = word(r + kCamera);
  ++g_count.steps;
  const uint32_t backlog = capture_backlog();
  ++g_count.backlog[backlog < kBacklogKinds ? backlog : kBacklogKinds - 1];
  const int busy = busy_percent();
  if (busy >= 0) ++g_busy_count[uint32_t(busy) / 10 < kBusyKinds ? uint32_t(busy) / 10 : kBusyKinds - 1];
  const bool full = backlog >= kBehind, busy_behind = busy >= int(kBusyPercent);
#ifdef BOSS_GAME
  using boundary::InterpAudio;
  const uint32_t levers = lever_mask();
  const auto audio = (levers & kLeverNoInterpReserve) ? InterpAudio::kInactive : capture_interp_audio();
  const bool low = audio == InterpAudio::kLow;
  boss_steps::begin(capture_state_frame(), backlog, busy, audio);
  if (busy_behind && !full && !low) ++g_busy_steps;
  if (low && !full && !busy_behind) ++g_audio_steps;
  g_calm = full || busy_behind || low ? 0 : g_calm < kCalmSteps ? g_calm + 1 : kCalmSteps;
#else
  if (busy_behind && !full) ++g_busy_steps;
  g_calm = full || busy_behind ? 0 : g_calm < kCalmSteps ? g_calm + 1 : kCalmSteps;
#endif
  if (camera == 0 || !guest_range_writable(camera, kCamEye + sizeof g_now->cam)) return;
  g_now->camera = camera;
  memcpy(g_now->cam, guest(camera + kCamEye), sizeof g_now->cam);
  g_now->valid = true;   // its models follow in interp_scene
  if (!g_before->valid || g_before->camera != camera || !blend_camera(g_before->cam, g_now->cam)) {
    ++g_count.cut;
    return;
  }
  g_elapsed = word(r + kElapsed);
  g_earliest = word(r + kEarliest);
  if (g_earliest != word(g_vblank_count) + 2) {   // a VBlank has passed since the step began
    ++g_count.late;
    return;
  }
#ifdef BOSS_GAME
  const bool eligible = boss_steps::eligible((g_count.steps & 1) == 0, full, audio);
  const bool alternate = eligible && !boss_steps::busy_limit(busy_behind) &&
                         !(levers & kLeverNoInterpRecovery);
  if (boss_steps::skip(g_calm < kCalmSteps && !alternate)) {
#else
  if (g_calm < kCalmSteps) {
#endif
    ++g_count.behind;
    return;
  }
  g_smoothed = word(r + kSmoothed);
  word(r + kEarliest) = g_earliest - 1;   // one VBlank before the true picture
  g_step = Step::between;
  ++g_count.between;
#ifdef BOSS_GAME
  boss_steps::draw();
#endif
  cpu->r[2] = 1;
}

void interp_sort(GuestCpu* cpu) { cpu->r[2] = g_step == Step::again; }

void interp_camera(GuestCpu*) {
  if (g_step == Step::between) put_camera(g_cam_between), g_camera_blended = true;
}

void interp_updates(GuestCpu* cpu) {
  cpu->r[2] = g_step == Step::again;
  if (g_step == Step::between) put_camera(g_now->cam), g_camera_blended = false;
}

void interp_scene(GuestCpu* cpu) {
  if (g_step == Step::again) {
    g_step = Step::idle;
    return;
  }
  if (!g_now->valid) return;
  remember_models(cpu->r[4]);
  if (g_step != Step::between) return;
  put_camera(g_cam_between);
  blend_models();
  g_camera_blended = g_scene_blended = true;
}

void interp_bottom(GuestCpu* cpu) { cpu->r[2] = g_step == Step::between; }

void interp_end(GuestCpu* cpu) {
  const uint32_t r = cpu->r[0];
  if (g_camera_blended) put_camera(g_now->cam);
  if (g_scene_blended) restore_models();
  g_camera_blended = g_scene_blended = false;
  word(r + kElapsed) = g_elapsed;
  word(r + kEarliest) = g_earliest;
  word(r + kSmoothed) = g_smoothed;
  g_step = Step::again;
}

const char* interp_state_refusal() {
  return g_step == Step::idle ? nullptr : "the picture in between is being drawn (--lever 1024)";
}

void interp_report() {
  if (g_vblank_count == 0) return;
#ifdef BOSS_GAME
  boss_steps::report();
#endif
  char busy[160];
  int at = 0;
  for (uint32_t i = 0; i < kBusyKinds && at < int(sizeof busy); ++i)
    at += snprintf(busy + at, sizeof busy - at, "%s%llu", i == 0 ? "" : "/", (unsigned long long)g_busy_count[i]);
#ifdef BOSS_GAME
  fprintf(stderr, "guest: interp app CPU share over %u steps by tenths, 0-9 %% to 110 %%+: %s; "
          "%llu steps behind by the share alone, %llu low audio signals without CPU or queue pressure\n",
          kBusySteps, busy, (unsigned long long)g_busy_steps, (unsigned long long)g_audio_steps);
  fprintf(stderr,
          "guest: interp %llu steps, %llu switched off, %llu in between, %llu late, %llu without (cut or no camera), "
          "%llu behind (backlog 0/1/2/3: %llu/%llu/%llu/%llu); "
#else
  fprintf(stderr, "guest: interp app CPU share over %u steps by tenths, 0-9 %% to 110 %%+: %s; "
          "%llu steps behind by the share alone\n", kBusySteps, busy, (unsigned long long)g_busy_steps);
  fprintf(stderr,
          "guest: interp %llu steps, %llu switched off, %llu in between, %llu late, %llu without (cut or no camera), "
          "%llu with the app behind (backlog 0/1/2/3: %llu/%llu/%llu/%llu); "
#endif
          "models %llu (%llu new, %llu jumped), matrices %llu (%llu blended)\n",
          (unsigned long long)g_count.steps, (unsigned long long)g_count.off,
          (unsigned long long)g_count.between,
          (unsigned long long)g_count.late, (unsigned long long)g_count.cut,
          (unsigned long long)g_count.behind, (unsigned long long)g_count.backlog[0],
          (unsigned long long)g_count.backlog[1], (unsigned long long)g_count.backlog[2],
          (unsigned long long)g_count.backlog[3],
          (unsigned long long)g_count.models, (unsigned long long)g_count.fresh,
          (unsigned long long)g_count.jumped, (unsigned long long)g_count.bones,
          (unsigned long long)g_count.moved);
}
