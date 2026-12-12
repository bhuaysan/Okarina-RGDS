// The linked pairs to preload before play (fshader.h preload; ROADMAP item 147 slice 7): a list
// of binary keys kept beside the shader cache's binaries, <shader-cache>/preload.keys, one key a
// line as 16 hex digits, the most recently used first. Each run reads it before play and writes
// it at its end: the keys of the linked pairs its draws took (load log, fshader.h set_load_log),
// the newest first, then the list's earlier keys not among them, at most kPreloadKeys. A file
// that is missing, cut short or holds a line that is not a key gives the keys before that line
// only (a wrong key is harmless: preload skips a key with no file, and a draw of a pair whose key
// is missing loads it as before).
#pragma once

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// ASSUMPTION: 256 pairs cover what a player's recent scenes draw (p5-scene2 took 58 a run, round
// 301); flips if a run's load log still shows "linked" loads of keys an earlier run took. They do
// not all fit the RG DS Plus's 1 GB: with 256 listed, okarina-linux was OOM-killed in the preload
// (anon-rss 879 MB, docs/perf.md round 318), so how many are loaded is bounded by free memory
// (preload_room, core::Start::preload_reserve_mb), not by this list's length.
constexpr uint32_t kPreloadKeys = 256;

// MemAvailable of `meminfo` (the format of /proc/meminfo: "MemAvailable:" and a number of kB,
// proc(5)) into *kb; false when the file or the line is missing.
inline bool preload_mem_available_kb(const char* meminfo, uint64_t* kb) {
  FILE* f = fopen(meminfo, "re");
  if (f == nullptr) return false;
  char line[128];
  bool found = false;
  while (!found && fgets(line, sizeof line, f) != nullptr) {
    if (strncmp(line, "MemAvailable:", 13) != 0) continue;
    char* end = nullptr;
    const unsigned long long v = strtoull(line + 13, &end, 10);
    found = end != line + 13;
    if (found) *kb = v;
  }
  fclose(f);
  return found;
}

// True while another pair may be preloaded: `meminfo`'s MemAvailable (stored in *kb, 0 when
// unreadable) is at least `reserve_mb`. An unreadable file gives false: no pair is preloaded
// rather than one past what the device holds (a draw then loads its pair as without the preload).
inline bool preload_room(const char* meminfo, uint32_t reserve_mb, uint64_t* kb) {
  *kb = 0;
  return preload_mem_available_kb(meminfo, kb) && *kb >= uint64_t(reserve_mb) * 1024u;
}

// The keys of `path`, at most `cap`, a key given twice taken once; their count.
inline uint32_t preload_keys_read(const char* path, uint64_t* keys, uint32_t cap) {
  FILE* f = fopen(path, "re");
  if (f == nullptr) return 0;
  uint32_t n = 0;
  char line[64];
  while (n < cap && fgets(line, sizeof line, f) != nullptr) {
    char* end = nullptr;
    if (strlen(line) != 17 || line[16] != '\n') break;
    const uint64_t k = strtoull(line, &end, 16);
    if (end != line + 16) break;
    bool twice = false;
    for (uint32_t i = 0; i < n && !twice; ++i) twice = keys[i] == k;
    if (!twice) keys[n++] = k;
  }
  fclose(f);
  return n;
}

// Writes `path` (through <path>.part and a rename: a kill leaves the old list or the new one):
// `used` newest last (as a run took them) reversed, then `old` (newest first) not among them, at
// most kPreloadKeys, each once. True when the new list is in place.
inline bool preload_keys_write(const char* path, const uint64_t* used, uint32_t nused,
                               const uint64_t* old, uint32_t nold) {
  uint64_t out[kPreloadKeys];
  uint32_t n = 0;
  auto add = [&](uint64_t k) {
    for (uint32_t i = 0; i < n; ++i)
      if (out[i] == k) return;
    if (n < kPreloadKeys) out[n++] = k;
  };
  for (uint32_t i = nused; i-- > 0;) add(used[i]);
  for (uint32_t i = 0; i < nold; ++i) add(old[i]);
  char part[1300];
  if (snprintf(part, sizeof part, "%s.part", path) >= int(sizeof part)) return false;
  const int fd = open(part, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) return false;
  bool ok = true;
  for (uint32_t i = 0; i < n && ok; ++i) {
    char line[20];
    snprintf(line, sizeof line, "%016llx\n", (unsigned long long)out[i]);
    ok = write(fd, line, 17) == 17;
  }
  if (close(fd) != 0 || !ok || rename(part, path) != 0) {
    unlink(part);
    return false;
  }
  return true;
}
