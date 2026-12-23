// okarina-linux's log (app/linux/log_ring.cpp) with a pipe in place of the card: while nobody
// reads the pipe the log's thread hangs in its write, as it does in a slow write to the card. Each
// case is a process of its own (the log starts once per process) that logs and says when it is
// done; only then is the pipe read. So a case whose callers waited for the write never gets there.
// Usage: t_linux_log; prints "PASS linux_log" last.
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <string>
#include <thread>
#include <vector>

#include "app_log.h"
#include "kms.h"
#include "log_ring.h"

namespace {

int g_failed = 0;
#define CHECK(c, ...)                                   \
  do {                                                  \
    if (!(c)) {                                         \
      ++g_failed;                                       \
      printf("FAIL %s:%d %s: ", __FILE__, __LINE__, #c); \
      printf(__VA_ARGS__);                              \
      printf("\n");                                     \
    }                                                   \
  } while (0)

int g_go = -1;  // the child's end of the "done logging" pipe
void go() { (void)!write(g_go, "g", 1); }

struct Result {
  std::vector<std::string> lines;
  bool went = false;   // the child said go while nobody read its log
  bool whole = false;  // the log ends with a newline
  int status = 0;      // waitpid's
};

// Runs `child` in a process whose log goes into a pipe of one page, read `late_ms` after its go().
Result run(void (*child)(), int late_ms = 0, bool trace = false) {
  int log[2], ready[2];
  if (pipe(log) != 0 || pipe(ready) != 0) abort();
  fcntl(log[1], F_SETPIPE_SZ, 4096);
  fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    const struct rlimit none = {0, 0};
    setrlimit(RLIMIT_CORE, &none);
    close(log[0]), close(ready[0]);
    g_go = ready[1];
    if (trace) {
      if (dup2(log[1], STDERR_FILENO) < 0 || setenv("VK_PLAY_TRACE", "1", 1)) _exit(98);
    }
    if (!log_ring::start(log[1])) _exit(99);
    child();
    exit(0);
  }
  close(log[1]), close(ready[1]);
  Result r;
  struct pollfd p = {ready[0], POLLIN, 0};
  char c;
  r.went = poll(&p, 1, 20000) == 1 && read(ready[0], &c, 1) == 1;
  if (late_ms > 0) usleep(useconds_t(late_ms) * 1000);
  std::string all;
  char buf[8192];
  ssize_t n;
  while ((n = read(log[0], buf, sizeof buf)) > 0) all.append(buf, size_t(n));
  close(log[0]), close(ready[0]);
  waitpid(pid, &r.status, 0);
  r.whole = !all.empty() && all.back() == '\n';
  for (size_t at = 0, e; (e = all.find('\n', at)) != std::string::npos; at = e + 1)
    r.lines.push_back(all.substr(at, e - at));
  return r;
}

bool exited(const Result& r) { return WIFEXITED(r.status) && WEXITSTATUS(r.status) == 0; }
unsigned long long dropped_in(const std::string& line) {
  unsigned long long n = 0;
  return sscanf(line.c_str(), "log: %llu lines dropped here", &n) == 1 ? n : 0;
}

// Four threads' lines while the write hangs; they fit, so none is lost.
constexpr int kThreads = 4, kEach = 400;
void four_threads(int each) {
  std::vector<std::thread> t;
  for (int i = 0; i < kThreads; ++i)
    t.emplace_back([i, each] {
      for (int k = 0; k < each; ++k) LOG("thread %d line %d of %s", i, k, "the test.");
    });
  for (std::thread& x : t) x.join();
}

void check_order() {
  const Result r = run([] {
    for (int k = 0; k < 1000; ++k) LOG("line %d", k);
    go();
  });
  CHECK(r.went && exited(r), "went %d status %x", r.went, r.status);
  CHECK(r.lines.size() == 1000, "%zu lines", r.lines.size());
  for (size_t k = 0; k < r.lines.size(); ++k)
    if (r.lines[k] != "line " + std::to_string(k)) {
      CHECK(false, "line %zu is [%s]", k, r.lines[k].c_str());
      break;
    }
}

// Each thread's lines whole and in its order; gaps only where they were counted.
void check_threads(int each, bool may_drop) {
  const Result r = may_drop ? run([] { go(); four_threads(50000); })
                            : run([] { four_threads(kEach); go(); });
  CHECK(r.went && exited(r) && r.whole, "went %d status %x", r.went, r.status);
  int last[kThreads] = {-1, -1, -1, -1};
  unsigned long long seen = 0, dropped = 0;
  for (const std::string& l : r.lines) {
    int i = -1, k = -1, end = 0;
    if (const unsigned long long d = dropped_in(l); d != 0) {
      dropped += d;
    } else if (sscanf(l.c_str(), "thread %d line %d of the test.%n", &i, &k, &end) == 2 &&
               size_t(end) == l.size() && i >= 0 && i < kThreads && k > last[i] && k < each) {
      last[i] = k, ++seen;
    } else {
      CHECK(false, "a torn or misplaced line: [%s]", l.c_str());
      break;
    }
  }
  CHECK(seen + dropped == 1ull * kThreads * unsigned(each), "%llu lines and %llu dropped of %d",
        seen, dropped, kThreads * each);
  CHECK(may_drop || dropped == 0, "%llu dropped", dropped);
  printf("  %d threads, %d lines each: %llu written, %llu dropped\n", kThreads, each, seen, dropped);
}

// The ring overflows while the write hangs: the callers go on, the gap is told where it is, lines
// follow once there is room, and a last gap is told before any line comes after it (the flush).
void check_overflow() {
  const Result r = run([] {
    for (int k = 0; k < 20000; ++k) LOG("line %d", k);
    go();
    log_ring::flush();
    LOG("line 20000");
  });
  CHECK(r.went && exited(r), "went %d status %x", r.went, r.status);
  long next = 0;
  int gaps = 0;
  for (const std::string& l : r.lines) {
    if (const unsigned long long d = dropped_in(l); d != 0) {
      next += long(d), ++gaps;
      continue;
    }
    if (l != "line " + std::to_string(next)) {
      CHECK(false, "[%s] where line %ld belongs", l.c_str(), next);
      break;
    }
    ++next;
  }
  CHECK(next == 20001, "ends at %ld", next);
  CHECK(gaps >= 1, "no gap told");  // more than one when the pipe still took lines
  CHECK(!r.lines.empty() && r.lines.back() == "line 20000", "the last line");
}

// The Plus handles a flip with the lock for both panels held. The trace
// must let the handler finish even when the log's destination is full.
void check_flip_trace() {
  const Result r = run([] {
    const int size = fcntl(STDERR_FILENO, F_GETPIPE_SZ);
    if (size <= 0) _exit(1);
    std::string page(size, 'x');
    page.back() = '\n';
    if (write(STDERR_FILENO, page.data(), page.size()) != size) _exit(1);
    void* event = nullptr;
    kms::Ops ops{};
    ops.ctx = &event;
    ops.surface_create = [](void* p, uint32_t, uint32_t, uint32_t) { return p; };
    ops.surface_destroy = [](void*, void*) {};
    ops.lock_front = [](void* p, void*) { return p; };
    ops.release = [](void*, void*, void*) {};
    ops.framebuffer = [](void*, void*, uint32_t*) { return 0; };
    ops.set_crtc = [](void*, const kms::Panel&, uint32_t) { return 0; };
    ops.page_flip = [](void* p, uint32_t, uint32_t, void* data) {
      *static_cast<void**>(p) = data;
      return 0;
    };
    kms::Screens s;
    kms::Panel panels[2]{};
    s.open(ops, panels, kms::Screens::kFlipEach);
    s.surface(0, 1);
    if (!s.present(0) || !s.present(0) || !event) _exit(2);
    kms::Screens::flipped(event, 1, 23, 1);
    s.release(0);
    go();
  }, 0, true);
  CHECK(r.went && exited(r) && !r.lines.empty() && r.lines.back() == "VK_FLIP 0 1000023000 2",
        "flip with a blocked log: went %d status %x, %zu lines", r.went, r.status, r.lines.size());
}

// A full ring still takes the run's verdict.
void check_end_line() {
  const Result r = run([] {
    for (int k = 0; k < 20000; ++k) LOG("line %d", k);
    LOG("END FAIL: %s", "the test");
    go();
  }, 50);
  CHECK(r.went && exited(r), "went %d status %x", r.went, r.status);
  CHECK(!r.lines.empty() && r.lines.back() == "END FAIL: the test", "last line [%s]",
        r.lines.empty() ? "" : r.lines.back().c_str());
  CHECK(r.lines.size() >= 2 && dropped_in(r.lines[r.lines.size() - 2]) != 0, "the gap before it");
}

// A signal ends the process as it would without the log, after the ring is written.
template <int kSignal>
void check_signal() {
  const Result r = run([] {
    for (int k = 0; k < 1000; ++k) LOG("line %d", k);
    LOG("END ok");
    go();
    if (kSignal == SIGSEGV) {
      volatile int* volatile nowhere = nullptr;
      *nowhere = 1;
    }
    if (kSignal == SIGABRT) abort();
    kill(getpid(), kSignal);
    for (;;) pause();
  }, 50);
  CHECK(r.went, "signal %d", kSignal);
  CHECK(WIFSIGNALED(r.status) && WTERMSIG(r.status) == kSignal, "signal %d: status %x", kSignal,
        r.status);
  CHECK(r.lines.size() == 1001 && r.lines.back() == "END ok", "signal %d: %zu lines", kSignal,
        r.lines.size());
}

// A flush with a limit comes back while the write hangs.
void check_flush_limit() {
  const Result r = run([] {
    for (int k = 0; k < 1000; ++k) LOG("line %d", k);
    const bool done = log_ring::flush(30);
    go();
    if (done || !log_ring::flush()) _exit(1);
  });
  CHECK(r.went && exited(r) && r.lines.size() == 1000, "went %d status %x, %zu lines", r.went,
        r.status, r.lines.size());
}

// Lines up to the limit, each cut there and whole, over several rounds of the ring.
void check_long_lines() {
  const Result r = run([] {
    go();
    const std::string x(6000, 'x');
    for (int k = 0; k < 200; ++k) {
      LOG("%d %.*s", k, 1 + k * 37 % 6000, x.c_str());
      log_ring::flush();
    }
  });
  CHECK(exited(r) && r.lines.size() == 200, "status %x, %zu lines", r.status, r.lines.size());
  for (size_t k = 0; k < r.lines.size(); ++k) {
    std::string want = std::to_string(k) + " " + std::string(1 + k * 37 % 6000, 'x');
    if (want.size() > log_ring::kMaxLine - 2) want.resize(log_ring::kMaxLine - 2);
    if (r.lines[k] != want) {
      CHECK(false, "line %zu has %zu bytes, not %zu", k, r.lines[k].size(), want.size());
      break;
    }
  }
}

}  // namespace

int main() {
  check_order();
  check_threads(kEach, false);
  check_threads(50000, true);
  check_overflow();
  check_flip_trace();
  check_end_line();
  check_signal<SIGTERM>();
  check_signal<SIGSEGV>();
  check_signal<SIGABRT>();
  check_flush_limit();
  check_long_lines();
  if (g_failed != 0) {
    printf("FAIL linux_log: %d\n", g_failed);
    return 1;
  }
  printf("PASS linux_log\n");
  return 0;
}
