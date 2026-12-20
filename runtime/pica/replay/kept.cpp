// kept.h's table.
#include "kept.h"

#include <stdlib.h>
#include <string.h>

namespace kept {

namespace {

// The set of draw `d`'s entry: a multiplicative hash of everything same() compares but the
// strides, its top bits.
uint32_t set_of(const pica::Draw& d) {
  constexpr uint64_t kMix = 0x9E3779B97F4A7C15u;
  uint64_t h = (uint64_t(d.index_addr) << 32 | d.count) * kMix;
  for (uint32_t b = 0; b < 12; ++b)
    if (d.buffer[b].used) h = (h ^ d.buffer[b].addr ^ b) * kMix;
  static_assert(Cache::kSets == 1u << 10);
  return uint32_t(h >> 54);
}

bool same(const Arrays& a, const pica::Draw& d) {
  if (a.index_addr != d.index_addr || a.count != d.count) return false;
  for (uint32_t b = 0; b < 12; ++b) {
    const pica::VertexBuffer& v = d.buffer[b];
    if (v.used != ((a.used >> b & 1) != 0)) return false;
    if (v.used && (a.addr[b] != v.addr || a.stride[b] != v.stride)) return false;
  }
  return true;
}

}  // namespace

Cache::~Cache() {
  free(entries_);
  free(pages_);
}

const Arrays* Cache::find(const pica::Draw& d) {
  if (entries_ == nullptr) return nullptr;
  Arrays* const set = entries_ + set_of(d) * kWays;
  for (uint32_t w = 0; w < kWays; ++w)
    // same() first: the names lie on an entry's first cache line, `made` on its third.
    if (same(set[w], d) && set[w].made != 0) {
      set[w].last = ++finds_;
      return &set[w];
    }
  return nullptr;
}

bool Cache::unwritten(uint32_t addr, uint32_t size, uint64_t made) const {
  if (size == 0) return true;
  const uint32_t last = uint32_t((uint64_t(addr) + size - 1) >> kPageBits);
  for (uint32_t p = addr >> kPageBits; p <= last; ++p)
    if (pages_[p % kPages] > made) return false;
  return true;
}

bool Cache::good(const Arrays& a) const {
  if (a.store != store_ || !unwritten(a.index_addr, a.count * 2, a.made)) return false;
  for (uint32_t b = 0; b < 12; ++b)
    if ((a.used >> b & 1) != 0 && !unwritten(a.first(b), a.bytes(b), a.made)) return false;
  return true;
}

void Cache::put(const pica::Draw& d, uint32_t lo, uint32_t hi, uint32_t index_at,
                const uint32_t vertex_at[12]) {
  if (entries_ == nullptr) {
    // The draw already has its stream offsets. Publish only a complete table.
    auto* entries = static_cast<Arrays*>(calloc(kSets * kWays, sizeof *entries_));
    if (!entries) return;
    pages_ = static_cast<uint64_t*>(calloc(kPages, sizeof *pages_));
    if (!pages_) {
      free(entries);
      return;
    }
    entries_ = entries;
  }
  Arrays* const set = entries_ + set_of(d) * kWays;
  Arrays* to = nullptr;
  uint64_t oldest = 0;
  for (uint32_t w = 0; w < kWays; ++w) {
    if (set[w].made != 0 && same(set[w], d)) {
      to = &set[w];
      break;
    }
    const uint64_t last = set[w].store != store_ ? 0 : set[w].last;  // an empty one's is 0 too
    if (to == nullptr || last < oldest) to = &set[w], oldest = last;
  }
  memset(to, 0, sizeof *to);
  to->index_addr = d.index_addr, to->count = d.count;
  for (uint32_t b = 0; b < 12; ++b) {
    const pica::VertexBuffer& v = d.buffer[b];
    if (!v.used) continue;
    to->used |= 1u << b;
    to->addr[b] = v.addr, to->stride[b] = uint8_t(v.stride);
    to->vertex_at[b] = vertex_at[b];
  }
  to->lo = lo, to->hi = hi, to->index_at = index_at;
  to->made = ++clock_, to->store = store_, to->last = ++finds_;
}

void Cache::written(uint32_t addr, uint32_t size) {
  if (pages_ == nullptr || size == 0) return;
  const uint32_t last = uint32_t((uint64_t(addr) + size - 1) >> kPageBits);
  for (uint32_t p = addr >> kPageBits; p <= last; ++p) pages_[p % kPages] = clock_ + 1;
}

}  // namespace kept
