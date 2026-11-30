// The touch mapping (round 149, ROADMAP item 103; app/jni/input.h touch_pixel): a point on the
// lower panel's surface -> the 3DS bottom-screen pixel under present()'s placement. On the RG DS
// the bottom screen fills its 640x480 surface at 2.0x (blit.h, place), so every surface pixel
// (sx, sy) - at its corner, its centre and just before its far edge - is bottom-screen pixel
// (sx / 2, sy / 2), the last row and column included; a point off the image (x or y below 0, at
// or beyond 640 or 480), not a number or infinite is no touch. Then, for other placements (a
// non-integer scale, 1:1 centred with a border, an offset one) random points and every pixel
// edge against an exact oracle (long double, where (x - left) * width and n * w are exact):
// pixel n iff n * w <= (x - left) * width < (n + 1) * w, and the same for y. Prints "PASS touch".
#include <math.h>
#include <stdio.h>

#include <initializer_list>

#include "blit.h"
#include "input.h"

namespace {

int failures = 0;
void check(bool ok, const char* what) {
  if (ok) return;
  if (failures < 8) printf("FAIL %s\n", what);
  ++failures;
}

uint32_t g_seed = 0x14900002;
uint32_t rnd() {
  g_seed = g_seed * 1664525u + 1013904223u;
  return g_seed;
}

// The oracle along one axis: the pixel of `v` on an image of `n` pixels drawn `size` long from
// `start`, or -1 off the image.
long oracle(float v, int start, int size, int n) {
  if (!(v == v) || isinf(v)) return -1;
  const long double a = ((long double)v - start) * n;
  if (a < 0) return -1;
  const long double q = floorl(a / size);
  long k = long(q);
  while ((long double)k * size > a) --k;  // exact correction of the division's rounding
  while ((long double)(k + 1) * size <= a) ++k;
  return k < n ? k : -1;
}

void one(const int place[5], float x, float y) {
  uint32_t xy = 0xDEADBEEF;
  const bool got = touch_pixel(place, x, y, &xy);
  const long ox = oracle(x, place[0], place[2], place[4]);
  const long oy = oracle(y, place[1], place[3], 240);
  const bool want = ox >= 0 && oy >= 0 && ox < 320;
  if (got != want || (want && xy != (uint32_t(ox) | uint32_t(oy) << 16))) {
    if (failures < 8)
      printf("  place %d,%d %dx%d width %d point %.9g %.9g: got %s %u %u, want %s %ld %ld\n",
             place[0], place[1], place[2], place[3], place[4], double(x), double(y),
             got ? "touch" : "none", xy & 0xFFFF, xy >> 16, want ? "touch" : "none", ox, oy);
    check(false, "a point maps to the wrong pixel");
  }
}

}  // namespace

int main() {
  // The RG DS: present()'s placement of the bottom screen on its 640x480 surface.
  const blit::Place b = blit::place(640, 480, 320);
  const int rgds[5] = {b.x, 480 - b.y - b.h, b.w, b.h, 320};  // as present() hands input_place
  check(rgds[0] == 0 && rgds[1] == 0 && rgds[2] == 640 && rgds[3] == 480,
        "the bottom screen is not placed at 0,0 640x480");
  int n = 0;
  for (int sy = 0; sy < 480; ++sy) {
    for (int sx = 0; sx < 640; ++sx) {
      const float xs[3] = {float(sx), float(sx) + 0.5f, nextafterf(float(sx + 1), 0.0f)};
      const float ys[3] = {float(sy), float(sy) + 0.5f, nextafterf(float(sy + 1), 0.0f)};
      for (float x : xs) {
        for (float y : ys) {
          uint32_t xy = 0;
          const bool on = touch_pixel(rgds, x, y, &xy);
          ++n;
          if (!on || xy != (uint32_t(sx / 2) | uint32_t(sy / 2) << 16)) {
            if (failures < 8)
              printf("  surface %.9g %.9g: got %s %u %u, want %d %d\n", double(x), double(y),
                     on ? "touch" : "none", xy & 0xFFFF, xy >> 16, sx / 2, sy / 2);
            check(false, "2.0x: a surface point is not bottom-screen pixel (sx / 2, sy / 2)");
          }
        }
      }
    }
  }
  // The edges: the last column and row are on the screen, one step further is off it.
  uint32_t xy = 0;
  check(touch_pixel(rgds, 639.999f, 479.999f, &xy) && xy == (319u | 239u << 16),
        "2.0x: the bottom-right corner is not pixel 319, 239");
  check(touch_pixel(rgds, 0.0f, 0.0f, &xy) && xy == 0, "2.0x: the top-left corner is not pixel 0, 0");
  const float off[][2] = {{-0.001f, 10}, {nextafterf(0.0f, -1.0f), 10}, {640.0f, 10}, {640.5f, 10},
                          {10, -0.001f}, {10, 480.0f}, {10, 1e9f}, {-1e9f, 10}, {NAN, 10},
                          {10, NAN}, {INFINITY, 10}, {10, -INFINITY}};
  for (const auto& p : off)
    check(!touch_pixel(rgds, p[0], p[1], &xy), "2.0x: a point off the image is a touch");
  const int empty[5] = {0, 0, 0, 0, 320};
  check(!touch_pixel(empty, 1, 1, &xy), "an image of size 0 takes a touch");

  // Other placements against the exact oracle.
  const int places[][5] = {
      {0, 0, 640, 480, 320},      // the RG DS again
      {0, 48, 640, 384, 400},     // 1.6x (a top-screen-like image; width 400 is clipped at 320)
      {160, 120, 320, 240, 320},  // round 082's 1:1 on 640x480
      {13, 7, 1000, 750, 320},    // 3.125x, offset
      {40, 0, 1200, 720, 320},    // 3.75x x, 3x y (not the same factor: the oracle per axis)
  };
  for (const auto& p : places) {
    for (int i = 0; i < 200000; ++i) {
      const float x = float(int(rnd() % 1400000) - 100000) / 1000.0f;
      const float y = float(int(rnd() % 900000) - 100000) / 1000.0f;
      one(p, x, y);
    }
    // Every pixel edge, and the float on each side of it.
    for (int k = 0; k <= p[4]; ++k) {
      const float e = float(p[0] + double(k) * p[2] / p[4]);
      for (float x : {e, nextafterf(e, -1e9f), nextafterf(e, 1e9f)}) one(p, x, float(p[1] + 1));
    }
    for (int k = 0; k <= 240; ++k) {
      const float e = float(p[1] + double(k) * p[3] / 240);
      for (float y : {e, nextafterf(e, -1e9f), nextafterf(e, 1e9f)}) one(p, float(p[0] + 1), y);
    }
  }
  if (failures != 0) {
    printf("FAIL touch: %d wrong\n", failures);
    return 1;
  }
  printf("ok 2.0x: %d surface points, edges and %zu points off the image\n", n,
         sizeof off / sizeof off[0]);
  printf("PASS touch\n");
  return 0;
}
