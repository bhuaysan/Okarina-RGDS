// Host storage for GL object owners. A draw can still refer to any earlier name.
#pragma once

#include <stdint.h>
#include <stdlib.h>

namespace cache_storage {

// Internal result of bind/get. Pipeline translates it to a named renderer stop.
constexpr uint32_t kNoRoom = UINT32_MAX;

template <typename T>
bool reserve_one(T*& entries, uint32_t n, uint32_t& capacity, uint32_t initial = 8) {
  if (n < capacity) return true;
  if (capacity > UINT32_MAX / 2) return false;
  const uint32_t next = capacity ? capacity * 2 : initial;
  if (next > SIZE_MAX / sizeof(T)) return false;
  auto* grown = static_cast<T*>(realloc(entries, next * sizeof(T)));
  if (!grown) return false;
  entries = grown;
  capacity = next;
  return true;
}

}  // namespace cache_storage
