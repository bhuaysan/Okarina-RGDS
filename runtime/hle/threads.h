// The kernel object of the thread that is executing right now.
// There is exactly one guest thread until CreateThread exists, so this is the main thread.
#ifndef RUNTIME_HLE_THREADS_H
#define RUNTIME_HLE_THREADS_H

#include "handles.h"

KObject* thread_current();
void threads_init();   // creates the main thread's object; called from hle_init()

#endif  // RUNTIME_HLE_THREADS_H
