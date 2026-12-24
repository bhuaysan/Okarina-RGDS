#pragma once
#include "trial.h"
#include "fight.h"

// The recording contains an immutable material table and a fresh copy of the
// source arrays for every draw. File reads and validation precede each sample.
enum { FrameLimit = 32 * 1024 * 1024 };
static struct {
  FILE *file;
  int first, frames, states, maximum, verify;
  Draw materials[MaxDraws];
  int slot[MaxDraws], span[MaxDraws];
} seq;

static void load_assets(void) {
  const char *path = "assets.dat";
#ifdef BOSS_REPLAY
  if (getenv("DUAL_SCREEN"))
    path = "dual.dat";
#endif
  FILE *f = fopen(path, "rb");
  int h[6];
  TEST(f && fread(h, sizeof h, 1, f));
  seq.first = h[0];
  seq.frames = h[1];
  seq.states = scene.draws = h[2];
  scene.textures = h[3];
  scene.bytes = h[4];
  seq.maximum = h[5];
#ifdef BOSS_GAME
  if (getenv("FULL_FIGHT"))
    TEST(seq.first == FightFirst && seq.frames == FightRecords);
  else
#endif
    TEST(seq.first == 9900 && seq.frames == 180);
  TEST(seq.states > 0 &&
       seq.states <= MaxDraws && scene.textures > 0 &&
       scene.textures <= MaxTextures && scene.bytes > 0 &&
       scene.bytes <= FrameLimit && seq.maximum > 0 &&
       seq.maximum <= FrameLimit);
  for (int i = 0; i < seq.states; i++) {
    Draw *d = &scene.d[i];
    TEST(fread(&d->state, sizeof(State), 1, f) &&
         fread(d->tex, sizeof d->tex, 1, f));
    TEST(d->state.program > 0 && d->state.program < MaxPrograms);
    for (int j = 0; j < 3; j++)
      TEST(d->tex[j] >= -1 && d->tex[j] < scene.textures);
    seq.materials[i] = *d;
  }
  TEST(fread(scene.t, sizeof(Texture), scene.textures, f) ==
       (size_t)scene.textures);
  check_textures();
  data = malloc(scene.bytes > seq.maximum ? scene.bytes : seq.maximum);
  TEST(data && fread(data, scene.bytes, 1, f));
  fclose(f);
}

static void load_sequence(void) {
  load_assets();
  seq.file = fopen("frames.dat", "rb");
  TEST(seq.file);
  seq.verify = getenv("VERIFY") != NULL;
}

static void next_frame(int k) {
  int h[3], records[MaxDraws][5];
  TEST(fread(h, sizeof h, 1, seq.file));
  scene.frame = h[0];
  scene.draws = h[1];
  scene.bytes = h[2];
  TEST(scene.frame == seq.first + k && scene.draws > 0 &&
       scene.draws <= MaxDraws && scene.bytes >= scene.draws * Block &&
       scene.bytes <= seq.maximum);
  TEST(fread(records, sizeof records[0], scene.draws, seq.file) ==
       (size_t)scene.draws);
  TEST(fread(data, scene.bytes, 1, seq.file));
  for (int i = 0; i < scene.draws; ++i) {
    const int *r = records[i];
    TEST(r[0] >= 0 && r[0] < seq.states);
    seq.slot[i] = r[0];
    Draw *d = &scene.d[i];
    *d = seq.materials[r[0]];
    d->uniform = i * Block;
    d->vertex = r[1];
    d->index = r[2];
    d->count = r[3];
    seq.span[i] = r[4];
    TEST(d->count > 0 && d->count <= 65536 && d->index >= 0 &&
         !(d->index & 1) && d->index <= scene.bytes - 2 * d->count &&
         d->vertex >= 0 && !(d->vertex & 15) && r[4] >= Stride &&
         d->vertex <= scene.bytes - r[4]);
    const uint16_t *idx = (const uint16_t *)(data + d->index);
    for (int j = 0; j < d->count; ++j)
      TEST(idx[j] < r[4] / Stride);
  }
}

// Keep primitive order, even for blended effects. Vulkan offsets identify
// exact cache entries in this frame. GLES has the original indexed arrays.
enum { Batch = 16 }; // Matches Draw draws[] in shaders.py.
static int instances(int first, const uint64_t *offsets) {
  Draw *a = &scene.d[first];
  int j = first + 1;
  for (; j < scene.draws && j - first < Batch; j++) {
    Draw *b = &scene.d[j];
    if (seq.slot[first] != seq.slot[j])
      break;
    if (offsets) {
      if (offsets[first] != offsets[j])
        break;
    } else if (a->count != b->count || seq.span[first] != seq.span[j] ||
               memcmp(data + a->index, data + b->index, a->count * 2) ||
               memcmp(data + a->vertex, data + b->vertex, seq.span[first]))
      break;
  }
  return j - first;
}

#ifndef BOSS_REPLAY
// Verify in a separate pass to keep framebuffer readback out of the timings.
static void verify_frame(const char *mode, const void *pixels) {
  static uint8_t reference[Width * Height * 4];
  char name[64];
  if (!strcmp(mode, "gl") && getenv("SAVE_GL")) {
    snprintf(name, sizeof name, "%d.indexed.rgba", scene.frame);
    FILE *gl = fopen(name, "wb");
    TEST(gl && fwrite(pixels, sizeof reference, 1, gl) && !fclose(gl));
  }
  snprintf(name, sizeof name, "%d.%s.rgba", scene.frame,
           !strcmp(mode, "gl-inst") ? "indexed" : "stream");
  int write_ref = !strcmp(mode, "stream");
  FILE *f = fopen(name, write_ref ? "wb" : "rb");
  TEST(f);
  if (write_ref) {
    TEST(fwrite(pixels, sizeof reference, 1, f));
  } else {
    TEST(fread(reference, sizeof reference, 1, f));
    if (strcmp(mode, "gl")) {
      TEST(!memcmp(pixels, reference, sizeof reference));
    } else {
      int max = 0, over = 0;
      for (size_t i = 0; i < sizeof reference; i += 4) {
        int delta = 0;
        for (int j = 0; j < 3; j++) {
          int d = abs(((const uint8_t *)pixels)[i + j] - reference[i + j]);
          if (d > delta)
            delta = d;
        }
        over += delta > 2;
        if (delta > max)
          max = delta;
      }
      printf("rgb %d over2 %d max %d\n", scene.frame, over, max);
    }
  }
  TEST(!fclose(f));
}
#endif
