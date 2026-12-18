// The log's ring and its thread (log_ring.h).
//
// The ring holds records of whole 16-byte units: a Head, then the text with its newline, wrapped
// at the ring's end. g_head and g_tail count bytes and never wrap. A caller reserves its record by
// moving g_head (compare and swap), copies the text in and stores Head::size last; until then the
// record is not ready and the thread waits at it. The thread writes a record, clears its bytes -
// any unit can be the next round's Head, and its size has to read 0 until it is stored - and
// moves g_tail.
#include "log_ring.h"

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <atomic>

#include "app_log.h"

namespace {

struct Head {
  uint32_t size;     // the text's bytes; 0: not ready
  uint32_t unused;
  uint64_t dropped;  // g_dropped as the line was put in: the gap is told before this line
};
constexpr size_t kUnit = sizeof(Head);
static_assert(kUnit == 16 && log_ring::kBytes % kUnit == 0);

// Below every thread of the run; the guest's and the render thread's are -16 on the Plus.
constexpr int kNice = 10;
// How long a signal's handler waits for the thread. ASSUMPTION: no write stalls longer; the
// longest second seen on the Plus had 398 ms (2026-12-18, the card kept busy). A log that ends without the lines before a crash
// would prove it wrong. There is a limit because the thread the signal interrupted may be
// half-way through a record of its own, which then never gets ready.
constexpr int kSignalFlushMs = 5000;
// The signals that end the process by default. main.cpp takes SIGINT and SIGTERM over for the run.
constexpr int kSignals[] = {SIGSEGV, SIGBUS, SIGILL,  SIGFPE, SIGABRT, SIGTRAP,
                            SIGSYS,  SIGHUP, SIGQUIT, SIGINT, SIGTERM};

alignas(kUnit) char g_ring[log_ring::kBytes];
std::atomic<uint64_t> g_head{0}, g_tail{0};
std::atomic<uint64_t> g_dropped{0}, g_told{0};  // lines dropped; of them, told in the log
std::atomic<bool> g_running{false};
sem_t g_wake;
int g_fd = 2;

// A signal handler uses the atomics too.
static_assert(std::atomic<uint64_t>::is_always_lock_free);

size_t record_bytes(size_t n) { return kUnit + (n + kUnit - 1) / kUnit * kUnit; }
Head* head_at(uint64_t at) { return reinterpret_cast<Head*>(g_ring + at % log_ring::kBytes); }

// The text's place from `at` on: [a, a + na) and, past the ring's end, its start for nb bytes.
struct Span {
  char* a;
  size_t na, nb;
};
Span span(uint64_t at, size_t n) {
  const size_t from = size_t(at % log_ring::kBytes);
  const size_t room = log_ring::kBytes - from;
  return {g_ring + from, n < room ? n : room, n < room ? 0 : n - room};
}

void write_all(const char* p, size_t n) {
  while (n > 0) {
    const ssize_t w = write(g_fd, p, n);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) return;  // nowhere to tell it
    p += w, n -= size_t(w);
  }
}

void put(const char* text, size_t n, bool end) {
  const size_t need = record_bytes(n);
  const int64_t room = int64_t(log_ring::kBytes - (end ? 0 : log_ring::kEndBytes));
  uint64_t at = g_head.load(std::memory_order_relaxed);
  do {
    // Signed: `at` may be older than the tail; the exchange then fails and gives the new one.
    if (int64_t(at + need - g_tail.load(std::memory_order_acquire)) > room) {
      g_dropped.fetch_add(1, std::memory_order_release);
      return;  // the ring is full, so the thread is at work already
    }
  } while (!g_head.compare_exchange_weak(at, at + need, std::memory_order_acq_rel,
                                         std::memory_order_relaxed));
  Head* h = head_at(at);
  h->dropped = g_dropped.load(std::memory_order_acquire);
  const Span s = span(at + kUnit, n);
  memcpy(s.a, text, s.na);
  memcpy(g_ring, text + s.na, s.nb);
  std::atomic_ref<uint32_t>(h->size).store(uint32_t(n), std::memory_order_release);
  sem_post(&g_wake);
}

void tell_dropped(uint64_t dropped) {
  const uint64_t told = g_told.load(std::memory_order_relaxed);
  if (dropped <= told) return;
  char line[80];
  const int n = snprintf(line, sizeof line, "log: %llu lines dropped here: the ring was full\n",
                         static_cast<unsigned long long>(dropped - told));
  write_all(line, size_t(n));
  g_told.store(dropped, std::memory_order_release);
}

// The thread's step: writes the oldest record; false when there is none, or it is not ready (its
// caller wakes the thread when it is).
bool write_one() {
  const uint64_t at = g_tail.load(std::memory_order_relaxed);
  // Read before the head: with an empty ring every line before these drops is written.
  const uint64_t dropped = g_dropped.load(std::memory_order_acquire);
  if (g_head.load(std::memory_order_acquire) == at) {
    tell_dropped(dropped);
    return false;
  }
  Head* h = head_at(at);
  const size_t n = std::atomic_ref<uint32_t>(h->size).load(std::memory_order_acquire);
  if (n == 0) return false;
  tell_dropped(h->dropped);
  static char line[log_ring::kMaxLine];  // one write() for a line that wraps too
  const Span s = span(at + kUnit, n);
  memcpy(line, s.a, s.na);
  memcpy(line + s.na, g_ring, s.nb);
  write_all(line, n);
  const size_t all = record_bytes(n);
  const Span c = span(at, all);
  memset(c.a, 0, c.na);
  memset(g_ring, 0, c.nb);
  g_tail.store(at + all, std::memory_order_release);
  return true;
}

void* writer(void*) {
  // A refusal leaves the priority it has: the log works the same.
  (void)setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), kNice);
  for (;;) {
    while (write_one()) {
    }
    while (sem_wait(&g_wake) != 0 && errno == EINTR) {
    }
  }
  return nullptr;
}

// Empties the ring, then lets the signal do what it does by default, so the exit status stays.
void on_ending_signal(int s) {
  log_ring::flush(kSignalFlushMs);
  struct sigaction sa = {};
  sa.sa_handler = SIG_DFL;
  sigaction(s, &sa, nullptr);
  raise(s);  // blocked here, so taken as the handler returns
}

void on_exit_flush() {
  log_ring::flush();
  g_running.store(false);  // a line from a later destructor is written by its caller
  log_ring::flush();
}

}  // namespace

namespace log_ring {

bool start(int fd) {
  g_fd = fd;
  if (sem_init(&g_wake, 0, 0) != 0) return false;
  // The thread takes no signal: the handlers wait for it.
  sigset_t all, before;
  sigfillset(&all);
  pthread_sigmask(SIG_SETMASK, &all, &before);
  pthread_t t;
  const int r = pthread_create(&t, nullptr, writer, nullptr);
  pthread_sigmask(SIG_SETMASK, &before, nullptr);
  if (r != 0) return false;
  pthread_setname_np(t, "okarina-log");
  pthread_detach(t);
  g_running.store(true);
  atexit(on_exit_flush);
  for (const int s : kSignals) {
    struct sigaction old = {}, sa = {};
    sigaction(s, nullptr, &old);
    if (old.sa_handler != SIG_DFL) continue;  // ignored (nohup) or someone's: left alone
    sa.sa_handler = on_ending_signal;
    sigaction(s, &sa, nullptr);
  }
  return true;
}

// Called by the signal handlers too: only atomics, sem_post, clock_gettime and nanosleep.
bool flush(int timeout_ms) {
  if (!g_running.load() && g_head.load() == g_tail.load()) return true;
  const uint64_t head = g_head.load(std::memory_order_acquire);
  const uint64_t dropped = g_dropped.load(std::memory_order_acquire);
  struct timespec t0 = {}, t = {};
  clock_gettime(CLOCK_MONOTONIC, &t0);
  sem_post(&g_wake);
  while (g_tail.load(std::memory_order_acquire) < head ||
         g_told.load(std::memory_order_acquire) < dropped) {
    clock_gettime(CLOCK_MONOTONIC, &t);
    const int64_t ms = int64_t(t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000;
    if (timeout_ms >= 0 && ms >= timeout_ms) return false;
    const struct timespec step = {0, 1000000};
    nanosleep(&step, nullptr);
  }
  return true;
}

}  // namespace log_ring

void app_log(const char* fmt, ...) {
  char line[log_ring::kMaxLine];
  va_list a;
  va_start(a, fmt);
  int n = vsnprintf(line, sizeof line - 1, fmt, a);
  va_end(a);
  if (n < 0) return;
  if (size_t(n) > sizeof line - 2) n = int(sizeof line - 2);
  line[n++] = '\n';
  if (g_running.load(std::memory_order_acquire))
    put(line, size_t(n), strncmp(line, "END ", 4) == 0);
  else
    write_all(line, size_t(n));
}
