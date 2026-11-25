#include "handles.h"
#include "svc_handlers.h"
#include "threads.h"

// svc 0x21 CreateAddressArbiter. In: nothing. Out: r0 result, r1 handle.
void svc_create_address_arbiter(GuestCpu* cpu) {
  cpu->r[1] = handle_open(object_new(ObjKind::arbiter));
  cpu->r[0] = kResultSuccess;
}

// svc 0x22 ArbitrateAddress. In: r0 arbiter handle, r1 address, r2 type, r3 value, r4/r5
// timeout. Out: r0 result. Only type 0 SIGNAL: it "will resume up to value of the threads
// waiting on addr" (docs/reference/Multi-threading - 3dbrew.html, ArbitrateAddress). The
// waiting types stop, so no thread ever waits on an address and a signal wakes nobody.
void svc_arbitrate_address(GuestCpu* cpu) {
  if (handle_get(cpu->r[0], ObjKind::arbiter) == nullptr) {
    cpu->r[0] = kResultInvalidHandle;
    return;
  }
  if (cpu->r[2] != 0) hle_stop("ArbitrateAddress type %u", unsigned(cpu->r[2]));
  // What the kernel returns for an address outside the process is not on a saved page.
  if (!guest_range_ok(cpu->r[1], 4))
    hle_stop("ArbitrateAddress address 0x%08x", unsigned(cpu->r[1]));
  cpu->r[0] = kResultSuccess;
}

// svc 0x23 CloseHandle. In: r0 handle. Out: r0 result.
// "Using CloseHandle() with a KThread handle will terminate the specified thread only if the
// reference count reaches 0" (docs/reference/Multi-threading - 3dbrew.html, Threads). Ending
// a thread from outside is not implemented, so closing the last handle of a CreateThread
// thread that has not exited stops (review 037 N6). The main thread is exempt: the game was
// never given a handle to it, only duplicates of 0xFFFF8000, and closing those must not end
// it (tests/guest/t_duplicate.c); no saved page says what else holds it.
void svc_close_handle(GuestCpu* cpu) {
  KObject* object = handle_get_any(cpu->r[0]);
  if (object != nullptr && object->kind == ObjKind::thread && thread_created_and_running(object) &&
      handle_count(object) == 1)
    hle_stop("CloseHandle of the last handle of a thread that has not exited");
  cpu->r[0] = handle_close(cpu->r[0]) ? kResultSuccess : kResultInvalidHandle;
}

// svc 0x27 DuplicateHandle. In: r1 original. Out: r0 result, r1 new handle.
void svc_duplicate_handle(GuestCpu* cpu) {
  const uint32_t original = cpu->r[1];
  KObject* object = nullptr;
  if (original == kHandleCurrentThread) {
    object = thread_current();
  } else if (original == kHandleCurrentProcess) {
    hle_stop("DuplicateHandle of the current process");   // never seen; do not guess
  } else {
    object = handle_get_any(original);
  }
  if (object == nullptr) {
    cpu->r[0] = kResultInvalidHandle;
    return;
  }
  cpu->r[1] = handle_open(object);
  cpu->r[0] = kResultSuccess;
}
