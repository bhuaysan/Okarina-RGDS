// The renderer's part of a savestate in shared memory (boundary.h StatePart; docs/savestate.md,
// "Behind the game"): what the app and pica-live give the guest as --state-part-fd, so that the
// guest's thread writes the whole state to the disk while the game goes on.
#ifndef RUNTIME_PICA_REPLAY_STATE_PART_H
#define RUNTIME_PICA_REPLAY_STATE_PART_H

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "../../shared/boundary.h"
#include "replay.h"

namespace state_part {

// Anonymous shared memory, closed on exec and never one of the low descriptors a guest gets by
// number; -1 where the kernel has none.
inline int make() {
  const int fd = int(syscall(SYS_memfd_create, "okarina-state", 1u /* MFD_CLOEXEC */));
  if (fd < 0) return -1;
  const int high = fcntl(fd, F_DUPFD_CLOEXEC, 10);
  close(fd);
  return high;
}

// The session's part, then what `more` writes (the slot's picture; it returns false when it
// cannot). False: the reason in session_line() or, when that has none, "".
template <class More>
bool write(int fd, Session* session, const char** why, More more) {
  *why = "";
  const int own = ftruncate(fd, 0) == 0 ? fcntl(fd, F_DUPFD_CLOEXEC, 10) : -1;
  FILE* f = own >= 0 ? fdopen(own, "wb") : nullptr;
  if (f == nullptr) {
    if (own >= 0) close(own);
    *why = "its shared memory cannot be written";
    return false;
  }
  boundary::StatePart head;
  memcpy(head.magic, boundary::kStatePartMagic, sizeof head.magic);
  bool ok = fseek(f, long(sizeof head), SEEK_SET) == 0;
  const bool saved = ok && session_save(session, f);
  const long a = saved ? ftell(f) : -1;
  const bool rest = a > 0 && more(f);
  const long b = rest ? ftell(f) : -1;
  ok = (fclose(f) == 0) && b >= a && a > 0;
  if (!saved) {
    *why = session_line(session);
    return false;
  }
  head.renderer_bytes = uint32_t(a - long(sizeof head)), head.picture_bytes = uint32_t(b - a);
  ok = ok && pwrite(fd, &head, sizeof head, 0) == ssize_t(sizeof head);
  if (!ok) *why = "its shared memory cannot be written";
  return ok;
}

}  // namespace state_part

#endif  // RUNTIME_PICA_REPLAY_STATE_PART_H
