// Kernel objects and the handles the game uses to name them.
#ifndef RUNTIME_HLE_HANDLES_H
#define RUNTIME_HLE_HANDLES_H

#include <stdint.h>

enum class ObjKind : uint8_t { arbiter, event, mutex, thread, session, memory_block, resource_limit, semaphore };

// One kernel object. Several handles may refer to the same object (DuplicateHandle);
// the object is deleted when its last handle is closed.
struct KObject {
  ObjKind kind;
  uint32_t refs = 0;   // open handles, threads waiting on it, and a thread its own until it exits
  uint32_t a = 0;      // meaning depends on kind; unused by arbiters; a memory block's size
  uint32_t b = 0;      // a memory block: the address it is mapped at, 0 while unmapped
  void* p = nullptr;
  uint32_t c = 0;      // a memory block: the permission the game must map it with, 3 RW or 1 R
};

constexpr uint32_t kResultSuccess = 0;
// Returned for a handle that is not open or names an object of another kind
// (docs/reference/SVC - 3dbrew.html, the table of result codes).
constexpr uint32_t kResultInvalidHandle = 0xD8E007F7;

// Two values the kernel accepts in place of a real handle (docs/hle-services.md).
constexpr uint32_t kHandleCurrentThread = 0xFFFF8000;
constexpr uint32_t kHandleCurrentProcess = 0xFFFF8001;

KObject* object_new(ObjKind kind);                    // refs == 0 until a handle is opened
uint32_t handle_open(KObject* object);                // a new handle for it; never 0
KObject* handle_get_any(uint32_t handle);             // the object behind an open handle of any kind, or nullptr
KObject* handle_get(uint32_t handle, ObjKind kind);   // nullptr unless open AND of that kind
void object_retain(KObject* object);                  // +1 reference: keeps it alive, e.g. while a thread waits on it
void object_release(KObject* object);                 // -1; deletes the object at zero
bool handle_close(uint32_t handle);                   // false if the handle is not open
uint32_t handle_count(const KObject* object);         // how many open handles name it

#endif  // RUNTIME_HLE_HANDLES_H
