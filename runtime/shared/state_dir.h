// The two-rename fallback on Android shared storage (docs/savestate.md).
#ifndef RUNTIME_SHARED_STATE_DIR_H
#define RUNTIME_SHARED_STATE_DIR_H

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

namespace state_dir {

constexpr char kMarker[] = "OOT3DSST";

inline bool has_marker(const char* dir) {
  char path[4200];
  const int n = snprintf(path, sizeof path, "%s/%s", dir, kMarker);
  struct stat st;
  return n > 0 && size_t(n) < sizeof path && lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

// Only a missing name permits fallback. Even an unusable primary owns its name.
enum Source { kMissing, kPrimary, kBackup };

inline Source find(const char* dir, struct stat* st) {
  if (lstat(dir, st) == 0) return S_ISDIR(st->st_mode) ? kPrimary : kMissing;
  if (errno != ENOENT) return kMissing;
  char old[4200];
  const int n = snprintf(old, sizeof old, "%s.old", dir);
  if (n <= 0 || size_t(n) >= sizeof old || lstat(old, st) != 0 || !S_ISDIR(st->st_mode) ||
      !has_marker(old)) return kMissing;
  return kBackup;
}

// Only the guest or, after it has exited, the app may put the state back.
inline bool recover_old(const char* dir) {
  struct stat st;
  if (find(dir, &st) != kBackup) return false;
  char old[4200];
  snprintf(old, sizeof old, "%s.old", dir);
  return rename(old, dir) == 0;
}

}  // namespace state_dir
#endif
