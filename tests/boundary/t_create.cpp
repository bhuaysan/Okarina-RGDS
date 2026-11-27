// Host test of boundary::create() on a path that is already in use (round 107, ROADMAP item 85):
// an app that creates the file while an earlier run still has it mapped - the RG DS's BACK and
// an immediate am start, where the new activity's run starts before the old one is released
// (review 197 N4). The second create must fail by the lock and leave the first mapping whole: the
// old create opened with O_TRUNC before it took the lock, so the file shrank to 0 bytes under
// the first mapping, and touching it then raised SIGBUS (this process dies, the test fails).
// After the first run has let go, a create on the same path starts from a zeroed control page.
// t_create <scratch dir>. Prints "PASS create" last, or "FAIL create: ..." and exits 1.
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "boundary.h"

namespace {

int failures = 0;

void check(bool ok, const char* what) {
  if (ok) return;
  printf("FAIL create: %s\n", what);
  ++failures;
}

void release(boundary::Map& m) {
  if (m.base != nullptr) munmap(m.base, boundary::kFileBytes);
  if (m.fd >= 0) close(m.fd);
  m = boundary::Map();
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    printf("usage: t_create <scratch dir>\n");
    return 2;
  }
  char path[1024];
  snprintf(path, sizeof path, "%s/t_create.bin", argv[1]);
  unlink(path);
  const char* why = "";
  boundary::Map first;
  check(boundary::create(path, 100, &first, &why), "the first create failed");
  if (failures != 0) return 1;
  // The first run's state: frames published, the last page of the file written.
  boundary::store(first.control->frame_seq, 7u);
  first.base[boundary::kFileBytes - 1] = 0x5a;

  // A second create while the first holds the file (one process: flock(2) locks belong to the
  // open file description, so a second open conflicts here as in a second process).
  boundary::Map second;
  why = "";
  check(!boundary::create(path, 100, &second, &why), "a second create on a held file succeeded");
  check(strcmp(why, "cannot lock the boundary file") == 0, "the second create did not fail by the lock");
  release(second);
  struct stat st;
  check(stat(path, &st) == 0 && uint64_t(st.st_size) == boundary::kFileBytes,
        "the second create changed the file's size");
  // Every page of the first mapping is still backed by the file (a shrunk file: SIGBUS here).
  uint32_t sum = 0;
  for (uint32_t at = 0; at < boundary::kFileBytes; at += boundary::kPage) sum += first.base[at];
  check(first.base[boundary::kFileBytes - 1] == 0x5a, "the first mapping's last byte changed");
  check(boundary::load(first.control->magic) == boundary::kMagic &&
            boundary::load(first.control->frame_seq) == 7u,
        "the first mapping's control page changed");
  (void)sum;

  // Once the first run has let go, the path is created afresh: a zeroed control page.
  release(first);
  boundary::Map third;
  check(boundary::create(path, 100, &third, &why), "a create after the first was released failed");
  check(third.control != nullptr && boundary::load(third.control->frame_seq) == 0u &&
            third.base[boundary::kFileBytes - 1] == 0,
        "the new file kept the last run's contents");
  release(third);
  unlink(path);
  if (failures != 0) return 1;
  printf("PASS create\n");
  return 0;
}
