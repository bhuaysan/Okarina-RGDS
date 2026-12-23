#pragma once
#include "scene.h"
#include <time.h>
static Scene scene;
static uint8_t *data;
enum { Warm = 20, Samples = 100 };
static double now(void) {
  struct timespec t;
  TEST(!clock_gettime(CLOCK_MONOTONIC, &t));
  return t.tv_sec * 1000. + t.tv_nsec * 1e-6;
}
static void check_textures(void) {
  for (int i = 0; i < scene.textures; i++) {
    Texture *t = &scene.t[i];
    TEST(t->w > 0 && t->w <= 2048 && t->h > 0 && t->h <= 2048 && t->lo == 0 &&
         t->hi <= 11 && t->hi >= 0 && t->offset >= 0);
    int left = scene.bytes - t->offset;
    for (int k = 0; k <= t->hi; k++) {
      TEST((t->w >> k) && (t->h >> k));
      left -= (t->w >> k) * (t->h >> k) * 4;
      TEST(left >= 0);
    }
  }
}
static void load_scene(int argc, char **argv) {
  TEST(argc == 2);
  char path[80];
  snprintf(path, sizeof path, "%d.bin", atoi(argv[1]));
  FILE *f = fopen(path, "rb");
  TEST(f && fread(&scene, sizeof scene, 1, f));
  TEST(scene.draws > 0 && scene.draws <= MaxDraws && scene.textures > 0 &&
       scene.textures <= MaxTextures && scene.bytes > 0 &&
       scene.bytes <= 32 * 1024 * 1024);
  data = malloc(scene.bytes);
  TEST(data && fread(data, scene.bytes, 1, f));
  fclose(f);
  for (int i = 0; i < scene.draws; i++) {
    Draw *d = &scene.d[i];
    TEST(d->state.program > 0 && d->state.program < MaxPrograms &&
         d->count > 0 && d->count <= 65536);
    TEST(d->uniform >= 0 && d->uniform <= scene.bytes - Block &&
         d->index >= 0 && d->index <= scene.bytes - d->count * 2 &&
         !(d->index & 1) && d->vertex >= 0);
    for (int j = 0; j < d->count; j++)
      TEST(d->vertex <=
           scene.bytes - Stride * (1 + ((uint16_t *)(data + d->index))[j]));
    for (int j = 0; j < 3; j++)
      TEST(d->tex[j] >= -1 && d->tex[j] < scene.textures);
  }
  check_textures();
}
static void *source(int id, const char *suffix, size_t *len) {
  char path[80];
#ifdef BOSS_REPLAY
  const char *variant = getenv("VS_BENCH");
  if (variant && id)
    snprintf(path, sizeof path, "vsbench/%d.%s.%s", id, variant, suffix);
  else
#endif
    snprintf(path, sizeof path, "%d.%s", id, suffix);
  FILE *f = fopen(path, "rb");
  TEST(f && !fseek(f, 0, SEEK_END));
  long n = ftell(f);
  TEST(n > 0 && n < 1024 * 1024);
  rewind(f);
  char *s = calloc(n + 1, 1);
  TEST(s && fread(s, n, 1, f));
  fclose(f);
  if (len)
    *len = n;
  return s;
}
static int order(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}
static void result(const char *api, double *t, const void *p) {
  char path[80];
  snprintf(path, sizeof path, "%d.%s.rgba", scene.frame, api);
  FILE *f = fopen(path, "wb");
  TEST(f && fwrite(p, Width * Height * 4, 1, f));
  fclose(f);
  qsort(t, Samples, sizeof(double), order);
  printf("%s %d draws %d textures %d median %.3f p95 %.3f ms\n", api,
         scene.frame, scene.draws, scene.textures, (t[49] + t[50]) / 2, t[94]);
}
