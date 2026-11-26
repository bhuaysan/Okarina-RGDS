// svc 0x38 GetResourceLimit and 0x3A GetResourceLimitCurrentValues
// (docs/overnight/017-resource-limit.md). The game asks for its own resource limit, then
// reads the committed-memory value (limit name 1) and sizes its heap from it: that is
// measured on the game's own code.
#include "handles.h"

#include "svc_handlers.h"

// svc 0x38 GetResourceLimit. In: r1 process handle. Out: r0 result, r1 handle.
void svc_get_resource_limit(GuestCpu* cpu) {
  if (cpu->r[1] != kHandleCurrentProcess) {
    hle_stop("GetResourceLimit for process handle 0x%08x", unsigned(cpu->r[1]));
  }
  cpu->r[1] = handle_open(object_new(ObjKind::resource_limit));
  cpu->r[0] = kResultSuccess;
}

// svc 0x3A GetResourceLimitCurrentValues.
// In: r0 pointer to `count` 64-bit outputs, r1 resource-limit handle,
//     r2 pointer to `count` 32-bit limit names, r3 count. Out: r0 result.
void svc_get_resource_limit_current_values(GuestCpu* cpu) {
  KObject* limit = handle_get(cpu->r[1], ObjKind::resource_limit);
  if (limit == nullptr) {
    cpu->r[0] = kResultInvalidHandle;
    return;
  }
  const uint32_t count = cpu->r[3];
  if (count == 0 || count > 16) {
    hle_stop("GetResourceLimitCurrentValues count %u", unsigned(count));
  }
  // The exact error code for a bad pointer is unknown; any value with bit 31 set is correct
  // for now. Nothing is written.
  if (!guest_range_ok(cpu->r[2], 4 * count) || !guest_range_ok(cpu->r[0], 8 * count)) {
    cpu->r[0] = kResultInvalidHandle;
    return;
  }
  // What the kernel answers for values in read-only memory is on no saved page (card 071).
  if (!guest_range_writable(cpu->r[0], 8 * count))
    hle_stop("GetResourceLimitCurrentValues values at 0x%08x: read-only memory", unsigned(cpu->r[0]));
  const uint32_t* names = reinterpret_cast<const uint32_t*>(cpu->r[2]);
  uint64_t* values = reinterpret_cast<uint64_t*>(cpu->r[0]);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t name = names[i];
    if (name != 1) {  // 1 is the committed-memory limit; the name's meaning is [from memory]
      hle_stop("GetResourceLimitCurrentValues name %u", unsigned(name));
    }
    values[i] = guest_commit_total();
  }
  cpu->r[0] = kResultSuccess;
}
