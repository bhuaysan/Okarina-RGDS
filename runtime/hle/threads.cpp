// The main thread as a kernel object: what the game names with the alias
// kHandleCurrentThread (docs/reference/SVC - 3dbrew.html, reproduced in handles.h) when
// it asks for a real handle to itself with DuplicateHandle (docs/hle-services.md, 0x27).
// There is exactly one guest thread until CreateThread exists, so this is the main thread.
#include "threads.h"

namespace {
KObject* kMainThread = nullptr;
}

KObject* thread_current() {
  return kMainThread;
}

void threads_init() {
  kMainThread = object_new(ObjKind::thread);
  // One handle that is never closed: it keeps the object's refcount above zero, so the
  // object survives when the game closes every handle it was given.
  handle_open(kMainThread);
}
