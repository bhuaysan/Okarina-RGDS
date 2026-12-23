#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define TEST(x)                                                                \
  do {                                                                         \
    if (!(x)) {                                                                \
      fprintf(stderr, "boss: STOP %s:%d %s\n", __FILE__, __LINE__, #x);        \
      exit(1);                                                                 \
    }                                                                          \
  } while (0)
enum {
#ifdef PLUS_VULKAN
  ScreenSlots = 4,
  MaxDraws = 1536,
  MaxTextures = 1024,
#else
  ScreenSlots = 2,
  MaxDraws = 640,
  MaxTextures = 256,
#endif
  MaxPrograms = 256,
  Stride = 128,
#ifdef PLUS_VULKAN
  Block = 272 * 16, // DrawData through pica_lut_d0 in play-shader.cpp
#else
  Block = 3072,
#endif
  Width = 480,
  Height = 800
};
typedef struct {
  int w, h, min, mag, s, t, lo, hi, offset;
} Texture;
typedef struct {
  int program, mode, cull, depth, write, blend, sr, dr, sa, da, eq, ae, mask;
} State;
typedef struct {
  State state;
  int tex[3], vertex, index, count, uniform;
} Draw;
typedef struct {
  int frame, draws, textures, bytes;
#ifdef PLUS_VULKAN
  float blend[MaxDraws][4];
  int32_t viewport[MaxDraws][4];
#endif
  Draw d[MaxDraws];
  Texture t[MaxTextures];
} Scene;
