// Linker wrappers in the host tests only. Match cache list sizes so shader source
// construction in the same call can allocate normally.
#pragma once

#include <stdlib.h>

namespace fault {
inline size_t bytes;
inline int remaining;

// Zero matches any realloc. Count only matching requests.
inline void growth(size_t size = 0, int occurrence = 1) {
  bytes = size;
  remaining = occurrence;
}
}  // namespace fault

extern "C" void* __real_realloc(void*, size_t);
extern "C" void* __wrap_realloc(void* p, size_t n) {
  if (fault::remaining && (!fault::bytes || fault::bytes == n) && !--fault::remaining)
    return nullptr;
  return __real_realloc(p, n);
}
