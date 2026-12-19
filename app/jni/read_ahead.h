// Reads the shader cache's files once, on a thread of its own while the game runs, so that they
// are in the kernel's page cache when the render thread opens one for a draw
// (core::Start::slow_files). On the RG DS Plus such a load took up to 1767 ms with the card kept
// busy (2026-12-19, docs/open-points.md, point 16).
//
// The files hold about 1080 programs, 35 MB on the card with its 32 KB clusters. The memory is
// the page cache's: the kernel takes it back when a program needs it.
#ifndef APP_JNI_READ_AHEAD_H
#define APP_JNI_READ_AHEAD_H

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <atomic>

class ReadAhead {
 public:
  using Done = void (*)(uint32_t files, uint64_t bytes, double ms);

  ReadAhead() = default;
  ReadAhead(const ReadAhead&) = delete;
  ReadAhead& operator=(const ReadAhead&) = delete;
  ~ReadAhead() { stop(); }

  // Reads every <dir>/*.bin; `done` (from the thread) when all are read, not after a stop().
  bool start(const char* dir, Done done) {
    if (on_ || size_t(snprintf(dir_, sizeof dir_, "%s", dir)) >= sizeof dir_) return false;
    done_ = done, stop_.store(false);
    on_ = pthread_create(&thread_, nullptr, reader, this) == 0;
    if (on_) pthread_setname_np(thread_, "okarina-ahead");
    return on_;
  }
  // Ends the thread after the read it is in.
  void stop() {
    if (!on_) return;
    stop_.store(true);
    pthread_join(thread_, nullptr);
    on_ = false;
  }

 private:
  static double now_ms() {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return double(t.tv_sec) * 1e3 + double(t.tv_nsec) / 1e6;
  }
  static void* reader(void* self) {
    ReadAhead& r = *static_cast<ReadAhead*>(self);
    const id_t tid = id_t(syscall(SYS_gettid));
    // After the run's threads, on the CPU and on the card: ioprio_set(2), who 1 (a thread), class 3
    // (idle). A refusal leaves the priority it has.
    (void)setpriority(PRIO_PROCESS, tid, 10);
    (void)syscall(SYS_ioprio_set, 1, int(tid), 3 << 13);
    const double t0 = now_ms();
    uint32_t files = 0;
    uint64_t bytes = 0;
    DIR* d = opendir(r.dir_);
    if (d == nullptr) return nullptr;
    char b[16384];
    while (const dirent* e = readdir(d)) {
      if (r.stop_.load()) break;
      const size_t n = strlen(e->d_name);
      if (n < 4 || strcmp(e->d_name + n - 4, ".bin") != 0) continue;
      const int fd = openat(dirfd(d), e->d_name, O_RDONLY | O_CLOEXEC);
      if (fd < 0) continue;
      ++files;
      for (ssize_t got; !r.stop_.load() && (got = read(fd, b, sizeof b)) > 0;) bytes += uint64_t(got);
      close(fd);
    }
    closedir(d);
    if (!r.stop_.load() && r.done_ != nullptr) r.done_(files, bytes, now_ms() - t0);
    return nullptr;
  }

  char dir_[1200] = "";
  Done done_ = nullptr;
  std::atomic<bool> stop_{false};
  bool on_ = false;
  pthread_t thread_ = {};
};

#endif  // APP_JNI_READ_AHEAD_H
