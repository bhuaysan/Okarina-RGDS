#pragma once
#include "sequence.h"

// One bounded generation. Keep the original bytes for exact comparisons and
// the expanded vertices in the mapped device buffer. The queue is idle at
// each frame boundary. No entry stores a pointer into the changing input.
#ifdef PLUS_VULKAN
enum { Arena = 24 * 1024 * 1024, Entries = 2048 };
#else
enum { Arena = 8 * 1024 * 1024, Entries = 2048 };
#endif
typedef struct {
  int next, count, span, source, output, frame, bucket;
} Geometry;
static struct {
  Geometry entries[Entries];
  int head[Entries], used, source, output;
  uint8_t bytes[Arena];
} cache;

typedef struct {
  int previous, same, rebuilt, vertices, resets;
} Stats;

static void gather(uint8_t *dest, const Draw *d) {
  const uint16_t *idx = (const uint16_t *)(data + d->index);
  for (int j = 0; j < d->count; j++)
    memcpy(dest + j * Stride, data + d->vertex + idx[j] * Stride, Stride);
}

// Samples only select a chain. A match needs every input and index byte.
static int find_geometry(int i, uint8_t *mapped, Stats *stats) {
  Draw *d = &scene.d[i];
  int span = seq.span[i], length = d->count * 2;
  const uint8_t *v = data + d->vertex, *idx = data + d->index;
  uint32_t first, middle;
  memcpy(&first, v, 4);
  memcpy(&middle, v + span / 2, 4);
  unsigned bucket =
      ((first ^ (middle >> 5) ^ span ^ d->count) * 2654435761u) >> 21;
  for (int j = cache.head[bucket]; j; j = cache.entries[j - 1].next) {
    Geometry *g = &cache.entries[j - 1];
    const uint8_t *saved = cache.bytes + g->source;
    if (g->count != d->count || g->span != span ||
        memcmp(idx, saved + span, length) || memcmp(v, saved, span))
      continue;
    if (g->frame == scene.frame)
      stats->same++;
    else
      stats->previous++;
    g->frame = scene.frame;
    return g->output;
  }
  // Recycle a matching allocation only after a full intervening frame.
  // Never evict a slot referenced by this frame or the immediately preceding
  // one.
  int slot = 0;
  for (int j = 0; j < cache.used; j++) {
    Geometry *old = &cache.entries[j];
    if (old->count != d->count || old->span != span ||
        old->frame >= scene.frame - 1)
      continue;
    slot = j + 1;
    int *link = &cache.head[old->bucket];
    while (*link != slot)
      link = &cache.entries[*link - 1].next;
    *link = old->next;
    break;
  }
  if (!slot) {
    if (cache.used == Entries || cache.source + span + length > Arena ||
        cache.output + d->count * Stride > Arena)
      return -1;
    slot = ++cache.used;
    cache.entries[slot - 1].source = cache.source;
    cache.entries[slot - 1].output = cache.output;
    cache.source += span + length;
    cache.output += d->count * Stride;
  }
  Geometry *g = &cache.entries[slot - 1];
  *g = (Geometry){cache.head[bucket], d->count,    span,  g->source,
                  g->output,          scene.frame, bucket};
  cache.head[bucket] = slot;
  memcpy(cache.bytes + g->source, v, span);
  memcpy(cache.bytes + g->source + span, idx, length);
  gather(mapped + g->output, d);
  stats->rebuilt += d->count;
  return g->output;
}

static Stats prepare_geometry(uint8_t *mapped, uint64_t *offsets,
                              int reuse) {
  Stats stats = {0};
  int pos = 0;
  for (int i = 0; i < scene.draws; ++i) {
    Draw *d = &scene.d[i];
    int at = pos;
    if (reuse) {
      at = find_geometry(i, mapped, &stats);
      if (at < 0) {
        // Rebuild this entire frame before recording any commands. No stale
        // offsets may survive a reset, even if the old entry was a hit.
        TEST(!stats.resets);
        memset(cache.head, 0, sizeof cache.head);
        cache.used = cache.source = cache.output = 0;
        stats = (Stats){.resets = 1};
        i = -1;
        continue;
      }
    } else {
      TEST(d->count <= (Arena - pos) / Stride);
      gather(mapped + pos, d);
      pos += d->count * Stride;
      stats.rebuilt += d->count;
    }
    offsets[i] = (uint64_t)MaxDraws * Block + at;
    stats.vertices += d->count;
  }
  return stats;
}
