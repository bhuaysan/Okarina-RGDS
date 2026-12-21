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
  MaxDraws = 640,
  MaxTextures = 256,
  MaxPrograms = 256,
  Stride = 128,
  Block = 3072,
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
  Draw d[MaxDraws];
  Texture t[MaxTextures];
} Scene;
