// The shader cache a built APK may carry (assets/game/shader-cache.pack, docs/builder.md "The
// shader cache in the APK"): the program binaries that an RG DS made at an earlier first start,
// which the links before play (shader_link.cpp) take instead of linking. Only the device's own
// driver can make them, so they are pulled from a device (tools/shader-cache.sh) and packed by the
// builder (builder/oot3d_builder/shaderpack.py, the same layout).
//
// The layout, little-endian: "OKSHPAK1", u32 count, u32 0, then `count` records of 16 bytes sorted
// by key {u64 key, u32 offset, u32 size}, then the files' bytes. `offset` counts from the pack's
// start. Each file is one <key>.bin of the shader cache as fshader.cpp wrote it.
//
// Nothing here decides whether a binary fits: its key holds the GLSL and the driver's strings
// (fshader.h), so another driver or another translation asks for keys the pack does not have, and
// a file that is taken still has to load (fshader::prelink, prelink_pair) or is linked again.
#pragma once

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace shader_pack {

constexpr char kMagic[8] = {'O', 'K', 'S', 'H', 'P', 'A', 'K', '1'};
constexpr uint32_t kMaxFiles = 65536;
constexpr uint32_t kMaxFile = (16u << 20) + 16;  // fshader.cpp load_binary's limit and its header

struct Entry {
  uint64_t key;
  uint32_t offset, size;
};
static_assert(sizeof(Entry) == 16);

class Pack {
 public:
  Pack() = default;
  Pack(const Pack&) = delete;
  Pack& operator=(const Pack&) = delete;
  ~Pack() {
    if (fd_ >= 0) close(fd_);
    free(entries_);
  }

  // Opens the pack at `spec`, "<path>:<offset>:<size>" (a STORED asset of the APK, as the RomFS
  // is given), and reads its table. False with the reason in `why`; the pack then holds nothing.
  bool open(const char* spec, char* why, size_t size) {
    char path[1300];
    if (size_t(snprintf(path, sizeof path, "%s", spec)) >= sizeof path)
      return snprintf(why, size, "its spec is too long"), false;
    char* b = strrchr(path, ':');
    if (b != nullptr) *b = '\0';
    char* a = b != nullptr ? strrchr(path, ':') : nullptr;
    if (a == nullptr) return snprintf(why, size, "its spec is not <path>:<offset>:<size>"), false;
    *a = '\0';
    base_ = strtoull(a + 1, nullptr, 10);
    const uint64_t bytes = strtoull(b + 1, nullptr, 10);
    fd_ = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd_ < 0) return snprintf(why, size, "it cannot be opened: %s", strerror(errno)), false;
    struct {
      char magic[8];
      uint32_t count, zero;
    } head;
    if (bytes < sizeof head || !read_at(&head, sizeof head, 0) ||
        memcmp(head.magic, kMagic, sizeof kMagic) != 0 || head.zero != 0)
      return snprintf(why, size, "it is no shader pack of this version"), false;
    const uint64_t table = sizeof head + uint64_t(head.count) * sizeof(Entry);
    if (head.count == 0 || head.count > kMaxFiles || table > bytes)
      return snprintf(why, size, "its table of %u files does not fit", head.count), false;
    entries_ = static_cast<Entry*>(malloc(head.count * sizeof(Entry)));
    if (entries_ == nullptr || !read_at(entries_, head.count * sizeof(Entry), sizeof head))
      return snprintf(why, size, "its table cannot be read"), false;
    for (uint32_t i = 0; i < head.count; ++i) {
      const Entry& e = entries_[i];
      if (e.offset < table || e.size == 0 || e.size > kMaxFile ||
          uint64_t(e.offset) + e.size > bytes || (i > 0 && e.key <= entries_[i - 1].key))
        return snprintf(why, size, "its file %u of %u is out of place", i, head.count), false;
    }
    count_ = head.count;
    return true;
  }

  uint32_t count() const { return count_; }

  // Copies the file of `key` to <dir>/<key>.bin when the pack has it and the directory does not.
  // True when it was copied. Through <file>.part and a rename, as fshader.cpp saves one; callers
  // on several threads pass distinct keys.
  bool take(const char* dir, uint64_t key) const {
    const Entry* e = find(key);
    if (e == nullptr) return false;
    char path[1300], part[1310];
    if (size_t(snprintf(path, sizeof path, "%s/%016llx.bin", dir, (unsigned long long)key)) >=
        sizeof path)
      return false;
    if (access(path, F_OK) == 0) return false;
    snprintf(part, sizeof part, "%s.part", path);
    void* bytes = malloc(e->size);
    if (bytes == nullptr) return false;
    bool ok = read_at(bytes, e->size, e->offset);
    const int fd = ok ? ::open(part, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) : -1;
    if (fd >= 0) {
      ok = write(fd, bytes, e->size) == ssize_t(e->size);
      ok = close(fd) == 0 && ok && rename(part, path) == 0;
      if (!ok) unlink(part);
    }
    free(bytes);
    return fd >= 0 && ok;
  }

  // take() for every file of the pack: how many were copied.
  uint32_t take_all(const char* dir) const {
    uint32_t n = 0;
    for (uint32_t i = 0; i < count_; ++i) n += take(dir, entries_[i].key) ? 1 : 0;
    return n;
  }

 private:
  const Entry* find(uint64_t key) const {
    uint32_t lo = 0, hi = count_;
    while (lo < hi) {
      const uint32_t mid = lo + (hi - lo) / 2;
      if (entries_[mid].key < key) lo = mid + 1;
      else hi = mid;
    }
    return lo < count_ && entries_[lo].key == key ? &entries_[lo] : nullptr;
  }
  bool read_at(void* out, size_t n, uint64_t at) const {
    for (size_t got = 0; got < n;) {
      const ssize_t r = pread(fd_, static_cast<char*>(out) + got, n - got, off_t(base_ + at + got));
      if (r <= 0) return false;
      got += size_t(r);
    }
    return true;
  }

  int fd_ = -1;
  uint64_t base_ = 0;
  Entry* entries_ = nullptr;
  uint32_t count_ = 0;
};

}  // namespace shader_pack
