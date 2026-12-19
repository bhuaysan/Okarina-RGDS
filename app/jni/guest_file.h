// A file the guest writes without waiting for the disk (core::Start::slow_files): the guest writes
// into a pipe, and a thread of the app writes what arrives to the file. The guest's log and its
// input recording go this way on the RG DS Plus, whose files lie on an exFAT card: with the card
// kept busy one line of the log held the guest up to 675 ms (2026-12-19, docs/open-points.md,
// point 16).
//
// - The guest waits only when the pipe is full (kPipeBytes; the kernel may grant less).
// - What the guest has written outlives it, also when it is killed: the pipe keeps it and close()
//   writes it out. When the app dies, the guest's next write fails with EPIPE (runtime/guest/main.cpp
//   ignores SIGPIPE), and what the pipe held then is lost.
// - tail() gives the newest bytes the guest has written, from memory: the render thread reads the
//   guest's lines without the disk, and sees a line whose write() had returned.
#ifndef APP_JNI_GUEST_FILE_H
#define APP_JNI_GUEST_FILE_H

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <mutex>
#include <string>

class GuestFile {
 public:
  static constexpr int kPipeBytes = 1 << 20;     // an unprivileged process's most (pipe(7))
  static constexpr size_t kTailBytes = 65536;    // as much as last_guest_line() reads of a file

  GuestFile() = default;
  GuestFile(const GuestFile&) = delete;
  GuestFile& operator=(const GuestFile&) = delete;
  ~GuestFile() { close(); }

  // Makes the file anew (0600, no symlink followed) and starts the thread. False with errno.
  bool open(const char* path) {
    file_ = ::open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    int p[2];
    if (file_ < 0 || pipe2(p, O_CLOEXEC) != 0) return fail(errno);
    read_ = p[0], write_ = p[1];
    (void)fcntl(write_, F_SETPIPE_SZ, kPipeBytes);  // refused: the pipe keeps its 64 KB
    // Only the app's end: the guest's write() still waits for room instead of losing a line.
    if (fcntl(read_, F_SETFL, O_NONBLOCK) != 0) return fail(errno);
    if (const int e = pthread_create(&thread_, nullptr, writer, this); e != 0) return fail(e);
    pthread_setname_np(thread_, "okarina-guestf");
    on_ = true;
    return true;
  }
  bool on() const { return on_; }
  // The descriptor the guest gets. spawned(): the guest has its own copy, or was never started;
  // the app's is closed, so that the pipe ends with the guest.
  int guest_end() const { return write_; }
  void spawned() { shut(&write_); }

  // The newest bytes the guest has written, at most size - 1 and kTailBytes, NUL-terminated.
  size_t tail(char* out, size_t size) {
    std::lock_guard<std::mutex> l(mu_);
    pull();
    const size_t n = tail_.size() < size - 1 ? tail_.size() : size - 1;
    memcpy(out, tail_.data() + tail_.size() - n, n);
    out[n] = '\0';
    return n;
  }

  // Once the guest has ended: waits until all it wrote is in the file.
  void close() {
    shut(&write_);
    if (on_) pthread_join(thread_, nullptr);
    on_ = false;
    shut(&read_), shut(&file_);
  }

 private:
  static void shut(int* fd) {
    if (*fd >= 0) ::close(*fd);
    *fd = -1;
  }
  bool fail(int e) {
    shut(&write_), shut(&read_), shut(&file_);
    errno = e;
    return false;
  }
  // Takes what the pipe holds, under mu_, so that the file and the tail get it in one order.
  void pull() {
    char b[4096];
    while (read_ >= 0 && !ended_) {
      const ssize_t n = read(read_, b, sizeof b);
      if (n < 0 && errno == EINTR) continue;
      if (n < 0) return;  // EAGAIN: empty
      if (n == 0) {
        ended_ = true;
        return;
      }
      if (!broken_) unwritten_.append(b, size_t(n));
      tail_.append(b, size_t(n));
      if (tail_.size() > 2 * kTailBytes) tail_.erase(0, tail_.size() - kTailBytes);
    }
  }
  static void* writer(void* self) {
    // Below every thread of the run; a refusal leaves the priority it has.
    (void)setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), 10);
    GuestFile& f = *static_cast<GuestFile*>(self);
    std::string out;
    for (;;) {
      struct pollfd p = {f.read_, POLLIN, 0};
      (void)poll(&p, 1, -1);
      bool ended;
      {
        std::lock_guard<std::mutex> l(f.mu_);
        f.pull();
        out.swap(f.unwritten_);
        ended = f.ended_;
      }
      for (size_t at = 0; at < out.size();) {
        const ssize_t n = write(f.file_, out.data() + at, out.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {  // a full card: the guest plays on, its tail stays readable
          std::lock_guard<std::mutex> l(f.mu_);
          f.broken_ = true;
          break;
        }
        at += size_t(n);
      }
      out.clear();
      if (ended) return nullptr;
    }
  }

  int file_ = -1, read_ = -1, write_ = -1;
  bool on_ = false;
  pthread_t thread_ = {};
  std::mutex mu_;
  std::string unwritten_, tail_;         // mu_
  bool ended_ = false, broken_ = false;  // mu_
};

#endif  // APP_JNI_GUEST_FILE_H
