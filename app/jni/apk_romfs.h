// The RomFS inside the app's own APK (ROADMAP item 138, docs/builder.md): the guest reads it in
// place from the installed base APK, as "<sourceDir>:<offset>:<size>" (`--romfs`, the format
// `romtool romfs-range` prints). Invariant: the path in that spec is exactly the app's own
// applicationInfo.sourceDir, which Main.java takes from the system, never from an intent extra;
// the offset and the size are plain decimal numbers (AssetManager.openFd's range). plain_name()
// in app.cpp stays the rule for every name an extra gives; the APK path is this separate case.
#pragma once

#include <string.h>

// Whether `spec` is "<source_dir>:<offset>:<size>" with source_dir an absolute path and both
// numbers decimal, the size above 0. The match is exact: no prefix, no other path, no extra
// text after the size.
inline bool apk_romfs_ok(const char* spec, const char* source_dir) {
  if (spec == nullptr || source_dir == nullptr || source_dir[0] != '/') return false;
  const size_t n = strlen(source_dir);
  if (strncmp(spec, source_dir, n) != 0 || spec[n] != ':') return false;
  const char* p = spec + n + 1;
  int numbers = 0;
  bool size_nonzero = false;
  for (; numbers < 2; ++numbers) {
    const char* start = p;
    bool nonzero = false;
    while (*p >= '0' && *p <= '9') nonzero = nonzero || *p != '0', ++p;
    if (p == start || p - start > 18) return false;  // fits in 63 bits
    if (numbers == 0) {
      if (*p != ':') return false;
      ++p;
    } else {
      size_nonzero = nonzero;
    }
  }
  return *p == '\0' && size_nonzero;
}
