#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#define REQUIRE(cond)                                                          \
  do {                                                                         \
    if (!(cond)) {                                                             \
      fprintf(stderr, "panel: STOP %s\n", #cond);                              \
      exit(1);                                                                 \
    }                                                                          \
  } while (0)
enum {
  input = (800 + 640) * 480,
  output = 2 * 1024 * 768,
  bytes = 4 * (input + output),
  count = 100
};
static double now(void) {
  struct timespec t;
  REQUIRE(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
  return 1000. * t.tv_sec + 1e-6 * t.tv_nsec;
}
static int compare(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static void fill_input(uint32_t *pixels) {
  for (unsigned i = 0; i < input; i++)
    pixels[i] = (i + 1) * 2654435761u;
}
static void report(const uint32_t *pixels, double *times) {
  for (int z = 0; z < 2; z++)
    for (int y = 0; y < 768; y++)
      for (int x = 0; x < 1024; x++) {
        int row = (int)((x + .5) * (z ? 640 : 800) / 1024);
        int col = (int)((y + .5) * 480 / 768);
        int index = z * 800 * 480 + row * 480 + col;
        REQUIRE(pixels[input + (z * 768 + y) * 1024 + x] ==
                (((index + 1) * 2654435761u) | 0xff000000u));
      }
  qsort(times, count, sizeof(double), compare);
  printf("panel: %d pixels OK, %d pairs median %.3f ms p95 %.3f ms\n", output,
         count, (times[49] + times[50]) / 2, times[94]);
}
