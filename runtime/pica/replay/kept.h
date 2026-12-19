// The indices and vertex arrays the streams still hold (pipeline.h, "Kept arrays").
//
// Most of the game's meshes stay as they are from picture to picture, yet each draw copied its
// indices and arrays into the streams anew. Counted on the host over three played recordings
// (2026-12-19, guest frame 5000 to the end): in 96.1 % of the draws of `hyrule`, 98.3 % of `boss`
// and 94.8 % of `kokiri` no page that the draw's arrays lie on had changed since the same arrays
// were copied last. A stream writes no range twice before it is given a new store, so what one draw
// put there is there for a later one: this table says where.
//
// An entry is good while the streams have the stores it was copied to (new_store()) and nothing was
// written since to a page of 4 KiB that it was copied from (written()). Every writer of the
// renderer's memory tells that, as it tells the texture cache (textures.h). No GL here, and no
// memory of the game's is read.
#pragma once

#include <stdint.h>

#include "pica.h"

namespace kept {

// A draw's indices and vertex arrays: what names them, and where the streams hold them.
struct Arrays {
  uint32_t index_addr, count, used;  // the index list; bit b: vertex array b is used
  uint32_t addr[12];                 // the arrays in memory (physical)
  uint8_t stride[12];                // pica::draw_config(): below 256
  uint32_t lo, hi;                   // the smallest and the largest index: the vertices copied
  uint32_t index_at, vertex_at[12];  // their offsets in the streams
  uint64_t made, store, last;        // when they were copied, into which stores, the last find()

  // The bytes of vertex array b that were copied: [first(b), first(b) + bytes(b)).
  uint32_t first(uint32_t b) const { return addr[b] + lo * stride[b]; }
  uint32_t bytes(uint32_t b) const { return (hi - lo + 1) * stride[b]; }
};

class Cache {
 public:
  Cache() = default;
  Cache(const Cache&) = delete;
  Cache& operator=(const Cache&) = delete;
  ~Cache();

  // The entry of draw `d`'s index list and arrays, good or not; nullptr when there is none.
  const Arrays* find(const pica::Draw& d);
  // Whether the streams still hold the bytes of `a` as memory has them.
  bool good(const Arrays& a) const;
  // Draw `d`'s indices and arrays were copied just now, vertices `lo` to `hi`, to these offsets.
  // In place of the entry they had, else of one in a store given up, else of the one that no draw
  // asked for the longest. (Not of the one copied the longest ago: that is the mesh that never
  // changes.)
  void put(const pica::Draw& d, uint32_t lo, uint32_t hi, uint32_t index_at,
           const uint32_t vertex_at[12]);
  // Physical [addr, addr + size) of VRAM or the linear heap was written.
  void written(uint32_t addr, uint32_t size);
  // One of the streams was given a new store: no entry is good any more.
  void new_store() { ++store_; }

  // 4096 entries of 160 bytes, 0.66 MB; pages_ is 0.5 MB more, of which the system gives only the
  // parts that are written. The recordings above name 1126, 1616 and 2449 different entries.
  static constexpr uint32_t kSets = 1024, kWays = 4;

 private:
  bool unwritten(uint32_t addr, uint32_t size, uint64_t made) const;
  // Of each page of physical memory the clock's value that follows its last write, by the page
  // number's low 16 bits: VRAM and the linear heap do not meet there (textures.h, Cache::kPages).
  static constexpr uint32_t kPageBits = 12, kPages = 1u << 16;
  uint64_t* pages_ = nullptr;  // made with the first entry: a write before it concerns none
  Arrays* entries_ = nullptr;  // kSets * kWays, a set's ways side by side; made 0: empty
  // Counts the copies. An entry made at `clock_` has every write told before it (stamped at most
  // `clock_`) and none after it (stamped `clock_ + 1` or more).
  uint64_t clock_ = 0, store_ = 0, finds_ = 0;
};

}  // namespace kept
