// svc 0x14 ReleaseMutex, 0x17 CreateEvent, 0x18 SignalEvent, 0x19 ClearEvent and 0x25
// WaitSynchronizationN (docs/overnight/021-threads.md, 025-apt-initialize.md,
// 026-mutex-recursion.md). Signatures:
// docs/reference/SVC - 3dbrew.html; what waiting on each object kind means:
// docs/reference/Multi-threading - 3dbrew.html, Synchronization.
#include <string.h>

#include "handles.h"
#include "svc_handlers.h"
#include "threads.h"

namespace {
constexpr uint32_t kMaxWait = 64;   // our limit, not the kernel's: more stops
// For STOP lines; in the order of enum class ObjKind (handles.h).
const char* const kKindName[] = {"arbiter", "event", "mutex", "thread",
                                 "session", "memory block", "resource limit", "semaphore"};
}

// svc 0x14 ReleaseMutex. In: r0 mutex handle. Out: r0 result. Undoes one lock of the caller's
// (ledger A45); the last one frees the mutex and wakes a waiter. Signature: Result
// ReleaseMutex(Handle mutex) (docs/reference/SVC - 3dbrew.html). What the kernel answers when
// the caller does not hold the mutex is not on a saved page: that stops.
void svc_release_mutex(GuestCpu* cpu) {
  KObject* m = handle_get(cpu->r[0], ObjKind::mutex);
  if (m == nullptr) {
    cpu->r[0] = kResultInvalidHandle;
    return;
  }
  if (!threads_release_mutex(m)) hle_stop("ReleaseMutex on a mutex this thread does not hold");
  cpu->r[0] = kResultSuccess;
}

// svc 0x17 CreateEvent. In: r1 reset type. Out: r0 result, r1 event handle.
void svc_create_event(GuestCpu* cpu) {
  const uint32_t type = cpu->r[1];
  if (type != kResetOneshot && type != kResetSticky) hle_stop("CreateEvent reset type %u", unsigned(type));
  KObject* e = object_new(ObjKind::event);
  e->a = type;
  e->b = 0;
  cpu->r[1] = handle_open(e);
  cpu->r[0] = kResultSuccess;
}

// svc 0x18 SignalEvent. In: r0 event handle. Out: r0 result.
void svc_signal_event(GuestCpu* cpu) {
  KObject* e = handle_get(cpu->r[0], ObjKind::event);
  if (e == nullptr) {
    cpu->r[0] = kResultInvalidHandle;
    return;
  }
  threads_signal(e);
  cpu->r[0] = kResultSuccess;
}

// svc 0x19 ClearEvent. In: r0 event handle. Out: r0 result. Resets the event, so a wait on it
// blocks until it is signalled again: "STICKY timers/events wake up threads until they are
// explicitly reset by some thread" (docs/reference/SVC - 3dbrew.html, enum ResetType).
void svc_clear_event(GuestCpu* cpu) {
  KObject* e = handle_get(cpu->r[0], ObjKind::event);
  if (e == nullptr) {
    cpu->r[0] = kResultInvalidHandle;
    return;
  }
  e->b = 0;
  cpu->r[0] = kResultSuccess;
}

// svc 0x25 WaitSynchronizationN. In: r0 timeout ns low, r1 pointer to the handles, r2 count,
// r3 wait-all flag, r4 timeout ns high. Out: r0 result, r1 index of the handle that woke it.
// Only "any of them" and "no timeout" (-1) are implemented; everything else stops.
// Waitable: events, threads, semaphores and mutexes (docs/overnight/022-semaphore-wait.md,
// 023-apt-lock.md). A thread that waits on a mutex it already holds locks it once more
// (026-mutex-recursion.md, ledger A45).
void svc_wait_synchronization_n(GuestCpu* cpu) {
  const uint64_t timeout = (uint64_t(cpu->r[4]) << 32) | cpu->r[0];
  const uint32_t list = cpu->r[1], count = cpu->r[2], wait_all = cpu->r[3];
  if (timeout != ~uint64_t(0)) hle_stop("WaitSynchronizationN with a timeout of %lld ns", (long long)timeout);
  if (wait_all != 0) hle_stop("WaitSynchronizationN for all of %u handles", unsigned(count));
  if (count == 0 || count > kMaxWait) hle_stop("WaitSynchronizationN on %u handles", unsigned(count));
  // docs/reference/SVC - 3dbrew.html lists 0xE0E01BF5 "an invalid address was used", but no
  // saved page says WaitSynchronizationN returns it for its handle list: stop, do not guess
  // (review 037 N2).
  if (!guest_range_ok(list, count * 4))
    hle_stop("WaitSynchronizationN handle list 0x%08x (%u handles) outside guest memory", unsigned(list),
             unsigned(count));
  KObject* objects[kMaxWait];
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t handle;
    memcpy(&handle, reinterpret_cast<const void*>(list + i * 4), 4);   // may be unaligned
    // 0xFFFF8000 names the calling thread (docs/reference/SVC - 3dbrew.html, "Handle to the
    // active thread"; Multi-threading - 3dbrew.html, "a handle alias for the currently active
    // thread"). Review 037 N3.
    objects[i] = handle == kHandleCurrentThread ? thread_current() : handle_get_any(handle);
    if (objects[i] == nullptr) {
      cpu->r[0] = kResultInvalidHandle;
      return;
    }
    if (objects[i]->kind != ObjKind::event && objects[i]->kind != ObjKind::thread &&
        objects[i]->kind != ObjKind::semaphore && objects[i]->kind != ObjKind::mutex)
      hle_stop("WaitSynchronizationN on a %s", kKindName[unsigned(objects[i]->kind)]);
  }
  cpu->r[1] = threads_wait_any(objects, count);
  cpu->r[0] = kResultSuccess;
}
