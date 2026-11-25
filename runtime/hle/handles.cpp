// The handle table (docs/overnight/016-handles-arbiter.md). Handle values are a rising
// counter, so a value is never handed out twice and a stale handle can never silently
// name a newer object.
#include "handles.h"

#include "svc_handlers.h"

namespace {

struct Entry {
  uint32_t handle;    // 0: the entry is free
  KObject* object;
};

Entry kTable[1024];
uint32_t kNext = 0x00010000u;

Entry* find(uint32_t handle) {
  for (Entry& e : kTable)
    if (e.handle == handle) return &e;
  return nullptr;
}

}  // namespace

KObject* object_new(ObjKind kind) {
  return new KObject{kind, 0, 0, 0, nullptr};
}

uint32_t handle_open(KObject* object) {
  for (Entry& e : kTable) {
    if (e.handle != 0) continue;
    e.handle = kNext++;
    e.object = object;
    ++object->refs;
    return e.handle;
  }
  hle_stop("handle table full");
}

KObject* handle_get_any(uint32_t handle) {
  if (handle == 0) return nullptr;
  const Entry* e = find(handle);
  if (e == nullptr) return nullptr;
  return e->object;
}

KObject* handle_get(uint32_t handle, ObjKind kind) {
  KObject* object = handle_get_any(handle);
  if (object == nullptr || object->kind != kind) return nullptr;
  return object;
}

void object_retain(KObject* object) {
  ++object->refs;
}

// The one place an object is deleted: when its last reference (handle or wait) goes.
void object_release(KObject* object) {
  if (--object->refs == 0) delete object;
}

bool handle_close(uint32_t handle) {
  if (handle == 0) return false;
  Entry* e = find(handle);
  if (e == nullptr) return false;
  KObject* object = e->object;
  e->handle = 0;
  e->object = nullptr;
  object_release(object);
  return true;
}

uint32_t handle_count(const KObject* object) {
  uint32_t n = 0;
  for (const Entry& e : kTable) n += e.handle != 0 && e.object == object;
  return n;
}
