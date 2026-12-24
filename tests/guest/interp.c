// A synthetic image for --lever 1024 (kLeverInterp, runtime/guest/main.cpp interp_patch and
// runtime/hle/interp.cpp), nothing ROM-derived: a small program shaped like the game's draw. It has
// the words interp_patch checks at the shared addresses, a renderer with a camera and two models,
// and steps them by hand. It knows what each picture must show, so it checks:
//   - a step that moves is drawn twice: half way first (positions, a turn of 90 degrees at 45,
//     a mirrored and a hidden matrix), then as it is, to the bit
//   - the sort, the updates and the bottom screen happen once a step, whichever picture does them
//   - the locals the updates leave for the rest of the draw are the same when they are left out
//   - the picture in between is presented at the VBlank before the true one, the top screen alone
//   - a cut, no camera, or a step that is late already: one picture; a model put somewhere else
//     stays where it is now
// tests/guest/run.sh runs it with the lever for all three titles and without it for USA; it reports
// "interp: one picture a step" or "interp: two pictures a step", then PASS.
#include "guest_test.h"

typedef uint32_t u32;

// The game's addresses (runtime/guest/title.cpp) as sections; build.sh places them.
volatile u32 vblanks __attribute__((section(".vblanks"), used));
u32 draw_step(void* renderer, void* state);
__asm__(
    ".section .pollsite, \"awx\"\n"   // poll_patch's word, or the title is refused
    "  .word 0x8AFFFEBB\n"
    ".section .drawcall, \"awx\"\n"   // the main loop's call: the site at +8
    "  .globl draw_step\n"
    "draw_step:\n"
    "  push {r4, lr}\n"
    "  nop\n"
    "  bl draw\n"
    "  mov r0, lr\n"                  // no meaning: lr is dead
    "  pop {r4, pc}\n"
    ".section .draw, \"awx\"\n"
    "draw:\n"
    "  push {r0, r1, r4, r5, r6, r7, r8, r9, r10, r11, r12, lr}\n"
    "  sub sp, sp, #0x9c0\n"
    "  mov r4, r0\n"
    "  str r0, [sp, #0x9ac]\n"
    "  b 1f\n"
    "  .org 0x28\n"
    "1: bl fake_sort\n"
    "  b 2f\n"
    "  .org 0x658\n"
    "2: ldr r0, [sp, #0x9ac]\n"
    "  bl fake_updates\n"
    "  add r5, r4, #0x7000\n"
    "  add r0, r4, #0x59a0 & 0xff00\n"
    "  add r0, r0, #0xa0\n"
    "  str r0, [sp, #0x97c]\n"
    "  add r0, r5, #0x2fc\n"
    "  str r0, [sp, #0x974]\n"
    "  add r0, r4, #0x25f0 & 0xff00\n"
    "  add r0, r0, #0xf0\n"
    "  str r0, [sp, #0x978]\n"
    "  b 3f\n"
    "  .org 0x6cc\n"
    "3: ldr r0, [r4, #0xfc]\n"
    "  mov r1, sp\n"
    "  mov r2, r5\n"
    "  bl fake_scene\n"
    "  b 4f\n"
    "  .org 0xc58\n"
    "4: ldr r7, 6f\n"
    "  mov r0, r7\n"
    "  bl fake_bottom\n"
    "  ldr r0, [r4]\n"
    "  mov r1, #0x400\n"
    "  orr r1, r1, #2\n"
    "  mov r2, #1\n"
    "  ldr r3, [r0, #0x14]\n"
    "  mov r0, r4\n"
    "  b 5f\n"
    "  .org 0xd40\n"
    "5: blx r3\n"
    "  add sp, sp, #0x9c0\n"
    "  pop {r0, r1, r4, r5, r6, r7, r8, r9, r10, r11, r12, pc}\n"
    "  .org 0xd5c\n"
    "6: .word 0x401\n"
    ".text\n");

union word { float f; u32 u; };
static union word renderer[0x3000 / 4];
static u32 vtable[6];
static float camera[105];            // to +420
static u32 pose[12], model0[4];      // kind 0: the pose at +4
static float arrays[2 * 45];         // two bones, 180 bytes each: three 48-byte arrays, then 36
static union word model1[16];        // kind 1: the matrix at +12
static u32 queue0[2], queue1[2];
#define EYE (camera + 12)
#define AT (camera + 15)
#define VIEW (camera + 69)
#define TURN (camera + 93)
static float* const bone = arrays + 12 * 2;   // after the first array (pose +0x10)

enum { SORT = 1, UPDATES, SCENE, BOTTOM, PRESENT_TOP, PRESENT_BOTH };
static u32 event[16], events, scenes, presented[4], presents;
static struct { float eye, at, proj, view[12], turn[12], bone[24], flat[12]; } seen[4];

static int near(float a, float b) { return a - b < 1e-3f && b - a < 1e-3f; }
static void copy(float* to, const float* from, u32 n) { while (n--) *to++ = *from++; }

void fake_sort(void) { event[events++] = SORT; }
void fake_updates(void) {
  event[events++] = UPDATES;
  seen[3].eye = EYE[0];   // the updates are the step's: they see the true camera
}
void fake_scene(void* cam, u32* sp, u32 r5) {
  const u32 r = (u32)renderer;
  CHECK(cam == (void*)renderer[0xFC / 4].u);
  CHECK(r5 == r + 0x7000 && sp[0x97C / 4] == r + 0x59A0 && sp[0x974 / 4] == r + 0x72FC && sp[0x978 / 4] == r + 0x25F0);
  event[events++] = SCENE;
  CHECK(scenes < 2);
  seen[scenes].eye = EYE[0];
  seen[scenes].at = AT[2];
  seen[scenes].proj = camera[21];
  copy(seen[scenes].view, VIEW, 12);
  copy(seen[scenes].turn, TURN, 12);
  copy(seen[scenes].bone, bone, 24);
  copy(seen[scenes].flat, &model1[3].f, 12);
  ++scenes;
}
void fake_bottom(u32 which) { CHECK(which == 0x401); event[events++] = BOTTOM; }
// The game's present: it waits for the earliest VBlank and counts the ones it took.
static void present(union word* r, u32 which, u32 wait) {
  CHECK(r == renderer && wait == 1 && (which == 0x400 || which == 0x402));
  event[events++] = which == 0x400 ? PRESENT_TOP : PRESENT_BOTH;
  if (vblanks < r[0x8C / 4].u) vblanks = r[0x8C / 4].u;
  presented[presents++] = vblanks;
  r[0x88 / 4].u += vblanks - r[0x8C / 4].u + 2;
  r[356 / 4].u += 1;
}

// A 3x4 matrix turned about y by the angle with this cosine and sine, scaled, at (x, y, z).
static void matrix(float* m, float c, float s, float scale, float x, float y, float z) {
  const float v[12] = {c * scale, 0, s * scale, x, 0, scale, 0, y, -s * scale, 0, c * scale, z};
  copy(m, v, 12);
}
static void look(float c, float s, float x) {   // the camera at (x, 0, 0)
  matrix(VIEW, c, s, 1, -c * x, 0, s * x);
  const float t[12] = {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0};
  copy(TURN, t, 12);
  EYE[0] = x;
}
static u32 elapsed, smoothed;
// One step: 1 if it was drawn twice.
static u32 step(u32 late) {
  const u32 start = vblanks;
  renderer[0x8C / 4].u = start + 2;
  vblanks += late;
  events = scenes = presents = 0;
  elapsed = renderer[0x88 / 4].u;
  smoothed = renderer[356 / 4].u;
  draw_step(renderer, 0);
  CHECK(renderer[0x88 / 4].u == elapsed + 2 && renderer[356 / 4].u == smoothed + 1);
  CHECK(renderer[0x8C / 4].u == start + 2 && presented[presents - 1] == start + 2);
  CHECK(event[0] == SORT && event[1] == UPDATES && event[2] == SCENE && event[events - 1] == PRESENT_BOTH);
  CHECK(event[events - 2] == BOTTOM && event[events - 3] == SCENE);
  if (scenes == 2) CHECK(events == 7 && event[3] == PRESENT_TOP && presents == 2 && presented[0] == start + 1);
  else CHECK(events == 5 && presents == 1);
  CHECK(seen[3].eye == EYE[0]);
  // The last picture is the step's own, and memory holds it again.
  const u32 last = scenes - 1;
  CHECK(seen[last].eye == EYE[0] && seen[last].at == AT[2] && seen[last].proj == camera[21]);
  for (u32 i = 0; i < 12; ++i)
    CHECK(seen[last].view[i] == VIEW[i] && seen[last].turn[i] == TURN[i] && seen[last].flat[i] == model1[3 + i].f);
  for (u32 i = 0; i < 24; ++i) CHECK(seen[last].bone[i] == bone[i]);
  return scenes == 2;
}

#define H 0.70710678f
void test_main(void) {
  const u32 r = (u32)renderer;
  vtable[5] = (u32)present;
  renderer[0].u = (u32)vtable;
  renderer[0xFC / 4].u = (u32)camera;
  pose[0] = 1;
  pose[0x10 / 4] = (u32)arrays;
  pose[0x14 / 4] = (u32)bone;
  pose[0x24 / 4] = 2 * 180;
  model0[1] = (u32)pose;
  queue0[0] = (u32)model0, queue0[1] = 0;
  queue1[0] = (u32)model1, queue1[1] = 1;
  renderer[(0x180 + 0x08) / 4].u = 1, renderer[(0x180 + 0x20) / 4].u = (u32)queue0;
  renderer[(0x180 + 0x0C) / 4].u = 1, renderer[(0x180 + 0x24) / 4].u = (u32)queue1;
  matrix(camera + 81, 1, 0, 1, 0, 0, 0);   // the second view stays
  vblanks = 100;
  CHECK(r == (u32)renderer);

  // 1: nothing before it, so one picture.
  look(1, 0, 10);
  AT[2] = 40, camera[21] = 1.5f;
  matrix(bone, 1, 0, 2, 0, 0, 0);
  matrix(bone + 12, H, H, 1, 5, 0, 0);
  matrix(&model1[3].f, 1, 0, 0, 1, 2, 3);          // hidden: no length
  CHECK(step(0) == 0);

  // 2: everything moves. The camera turns 53 degrees, the first bone 90, the second goes from 45
  // to 126.87, the flat model grows from nothing.
  look(0.6f, 0.8f, 30);
  AT[2] = 60, camera[21] = 2.5f;
  matrix(bone, 0, 1, 4, 10, 20, -30);
  matrix(bone + 12, -0.6f, 0.8f, 1, 7, 0, 0);
  matrix(&model1[3].f, 1, 0, 2, 3, 4, 5);
  const u32 twice = step(0);
  if (twice) {
    CHECK(near(seen[0].eye, 20) && near(seen[0].at, 50) && near(seen[0].proj, 2));
    const float* v = seen[0].view;
    const float c = 0.894427f, s = 0.447214f;   // half of 53.13 degrees
    CHECK(near(v[0], c) && near(v[2], s) && near(v[5], 1) && near(v[8], -s) && near(v[10], c));
    CHECK(near(v[3], -20 * c) && near(v[7], 0) && near(v[11], 20 * s));
    CHECK(near(seen[0].turn[0], c) && near(seen[0].turn[2], -s) && near(seen[0].turn[8], s));
    const float* b = seen[0].bone;
    CHECK(near(b[0], 3 * H) && near(b[2], 3 * H) && near(b[5], 3) && near(b[8], -3 * H) && near(b[10], 3 * H));
    CHECK(near(b[3], 5) && near(b[7], 10) && near(b[11], -15));
    // 45 and 126.87 degrees: 85.93 half way
    CHECK(near(b[12], 0.0708f) && near(b[14], 0.9975f) && near(b[17], 1) && near(b[15], 6));
    CHECK(near(seen[0].flat[0], 1) && near(seen[0].flat[5], 1) && near(seen[0].flat[3], 2));
  }
  t_print(twice ? "interp: two pictures a step" : "interp: one picture a step");

  // 3: the first bone is put somewhere else: the model stays whole, where it is now; the flat one
  // is mirrored on both sides and turns.
  matrix(bone, 1, 0, 1, 2000, 0, 0);
  matrix(bone + 12, 1, 0, 1, 7, 0, 0);
  matrix(&model1[3].f, 1, 0, 2, 3, 4, 9);
  CHECK(step(0) == twice);
  if (twice) CHECK(seen[0].bone[3] == 2000 && seen[0].bone[12] == 1 && near(seen[0].flat[11], 7));
  matrix(&model1[3].f, 1, 0, 2, 0, 0, 0);
  model1[8].f = -2;                                // row 1, column 1: y turned round
  CHECK(step(0) == twice);
  if (twice) CHECK(seen[0].flat[5] == -2);         // a mirror image on one side only: as it is now
  matrix(&model1[3].f, 0, 1, 2, 0, 0, 0);
  model1[8].f = -2;
  CHECK(step(0) == twice);
  if (twice) CHECK(near(seen[0].flat[0], 2 * H) && near(seen[0].flat[2], 2 * H) && near(seen[0].flat[5], -2));

  // 6: late already: one picture, and the step after it has two again.
  look(0.6f, 0.8f, 31);
  CHECK(step(1) == 0);
  look(0.6f, 0.8f, 32);
  CHECK(step(0) == twice);
  // 8: a cut, then no camera, then nothing to go back to.
  look(0.6f, 0.8f, 900);
  CHECK(step(0) == 0);
  renderer[0xFC / 4].u = 0;
  CHECK(step(0) == 0);
  renderer[0xFC / 4].u = (u32)camera;
  CHECK(step(0) == 0);
  CHECK(step(0) == twice);
  PASS("interp");
}
