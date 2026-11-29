// Guest threads and the guest lock (PLAN.md §4.3, docs/overnight/021-threads.md).
#ifndef RUNTIME_HLE_THREADS_H
#define RUNTIME_HLE_THREADS_H

#include "handles.h"

// Event reset types (docs/reference/SVC - 3dbrew.html, enum ResetType). Stored in KObject::a
// of an event; KObject::b of an event is 1 while it is signalled.
constexpr uint32_t kResetOneshot = 0;
constexpr uint32_t kResetSticky = 1;

KObject* thread_current();   // the object of the thread that holds the guest lock
uint32_t thread_current_slot();   // its slot: 0 for the main thread (--svc-trace's th= is slot + 1)
void threads_init();         // the main thread's object; called from hle_init()
// True for a thread made by CreateThread that has not exited yet (never for the main thread).
bool thread_created_and_running(const KObject* thread);

// Called by svc_dispatch() before every handler: the virtual clock moves on by one call's step
// (ledger A79, A80), and the sleepers whose wake time it reaches become ready. Every call, not
// only GetSystemTick, so that a thread that yields or polls in a loop while another sleeps
// lets the sleeper's time come (review 110, B1).
void threads_clock_step();

// svc 0x28 GetSystemTick's count: the virtual clock, after this call's own step.
uint64_t threads_system_tick();

// Called by svc_dispatch() after every handler: if a thread of higher priority than the
// caller has become ready, the caller hands it the guest lock and waits for its turn.
void threads_preempt();

// Block the calling thread until one of objects[0..count) is signalled; returns its index.
// An object that is already signalled returns at once. timeout_ns < 0: no timeout; otherwise
// the wait ends with kWaitTimedOut when the virtual clock reaches now + timeout_ns (ROADMAP
// D30; 0: at once, when nothing is signalled). Kinds: event, thread, semaphore
// (KObject::b of a semaphore is its count; a wait that returns for it consumes one), mutex
// (KObject::b is how many times its owner has locked it, 0 while it is free, KObject::p the
// owner's thread object; a wait that returns for it locks it once more for the waiter).
constexpr uint32_t kWaitTimedOut = 0xFFFFFFFFu;
uint32_t threads_wait_any(KObject* const* objects, uint32_t count, int64_t timeout_ns);

// Unlock a mutex the calling thread holds once; the last unlock frees it and hands it to the
// highest-priority thread that waits for it. False, and nothing changes, if the caller does
// not hold it.
bool threads_release_mutex(KObject* mutex);

// Mark an event signalled and wake the threads that wait for it (a ONESHOT event wakes
// exactly one, the highest-priority waiter, and is reset by that).
void threads_signal(KObject* event);

// Block the calling thread on an address of an address arbiter until
// threads_arbitrate_signal() names the same arbiter and address (svc_handles.cpp).
void threads_arbitrate_wait(KObject* arbiter, uint32_t address);

// Wake up to count of the threads that wait on that arbiter and address, the highest priority
// first; a negative count wakes all of them.
void threads_arbitrate_signal(KObject* arbiter, uint32_t address, int32_t count);

#endif  // RUNTIME_HLE_THREADS_H
