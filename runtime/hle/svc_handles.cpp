#include "handles.h"
#include "svc_handlers.h"
#include "threads.h"

// svc 0x21 CreateAddressArbiter. In: nothing. Out: r0 result, r1 handle.
void svc_create_address_arbiter(GuestCpu* cpu) {
  cpu->r[1] = handle_open(object_new(ObjKind::arbiter));
  cpu->r[0] = kResultSuccess;
}

// svc 0x23 CloseHandle. In: r0 handle. Out: r0 result.
void svc_close_handle(GuestCpu* cpu) {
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
