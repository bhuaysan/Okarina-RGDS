// The guest's files that go through the app (app/jni/guest_file.h) on a disk that hangs: a FIFO
// with a full, small pipe stands for the disk, its reader for the moment the disk goes on.
// - The guest's write() returns while the disk hangs, and tail() has its newest lines then.
// - Once the disk goes on, close() leaves every byte in the file, in order.
// - A guest killed with its lines still under way loses none of them.
// - tail() after much more than it keeps gives the end, cut to the caller's size.
// - A symlink in the file's place is refused.
// t_guest_file <scratch dir>. Prints "PASS guest_file" last.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>

#include <string>
#include <thread>

#include "guest_file.h"

namespace {
int g_fail = 0;
void check(bool ok, const char* what) {
  if (ok) return;
  printf("FAIL guest_file: %s\n", what);
  ++g_fail;
}
double now() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return double(t.tv_sec) + double(t.tv_nsec) / 1e9;
}
std::string lines(int from, int to) {
  std::string s;
  char b[40];
  for (int i = from; i < to; ++i) s.append(b, size_t(snprintf(b, sizeof b, "guest: line %d\n", i)));
  return s;
}
void put(int fd, const std::string& s) {
  for (size_t at = 0; at < s.size();) {
    const ssize_t n = write(fd, s.data() + at, s.size() - at);
    if (n <= 0) return;
    at += size_t(n);
  }
}
std::string read_file(const char* path) {
  std::string s;
  char b[4096];
  const int fd = open(path, O_RDONLY);
  for (ssize_t n; (n = read(fd, b, sizeof b)) > 0;) s.append(b, size_t(n));
  close(fd);
  return s;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) return 2;
  char path[1200], link[1200];
  snprintf(path, sizeof path, "%s/guest-file", argv[1]);
  snprintf(link, sizeof link, "%s/guest-file-link", argv[1]);
  static char tail[GuestFile::kTailBytes + 1];

  // The disk hangs.
  unlink(path);
  check(mkfifo(path, 0600) == 0, "no FIFO");
  const int disk = open(path, O_RDWR | O_CLOEXEC);
  check(fcntl(disk, F_SETPIPE_SZ, 4096) >= 4096, "the FIFO's size");
  {
    GuestFile f;
    check(f.open(path) && f.on(), "open on the disk that hangs");
    const std::string all = lines(0, 4000);  // about 70 KB, the disk takes 4
    const double t0 = now();
    put(f.guest_end(), all);
    check(now() - t0 < 1.0, "the guest's writes waited for the disk");
    f.tail(tail, sizeof tail);
    check(strstr(tail, "\nguest: line 3999\n") != nullptr, "tail() misses the line just written");
    std::string got;
    std::thread goes_on([&] {
      char b[4096];
      while (got.size() < all.size()) {
        const ssize_t n = read(disk, b, sizeof b);
        if (n <= 0) break;
        got.append(b, size_t(n));
      }
    });
    f.close();
    goes_on.join();
    check(got == all, "the file is not what the guest wrote");
  }
  close(disk), unlink(path);

  // A guest that is killed.
  {
    GuestFile f;
    check(f.open(path), "open");
    const pid_t child = fork();
    if (child == 0) {
      put(f.guest_end(), lines(0, 2000));
      raise(SIGKILL);
    }
    f.spawned();
    int st = 0;
    waitpid(child, &st, 0);
    check(WIFSIGNALED(st), "the child was not killed");
    f.close();
    check(read_file(path) == lines(0, 2000), "a killed guest's lines are missing");
    struct stat s;
    check(stat(path, &s) == 0 && (s.st_mode & 0777) == 0600, "the file's mode");
  }

  // Much more than tail() keeps; opened again, the file starts anew.
  {
    GuestFile f;
    check(f.open(path), "open again");
    const std::string all = lines(0, 30000);
    put(f.guest_end(), all);
    const size_t n = f.tail(tail, sizeof tail);
    check(n >= 60000 && all.compare(all.size() - n, n, tail) == 0, "tail() is not the end");
    char few[17];
    check(f.tail(few, sizeof few) == 16 && all.compare(all.size() - 16, 16, few) == 0,
          "tail() cut to the caller's size");
    f.close();
    check(read_file(path) == all, "the long file is not what the guest wrote");
  }

  unlink(link);
  check(symlink(path, link) == 0, "no symlink");
  {
    GuestFile f;
    check(!f.open(link) && errno == ELOOP && !f.on(), "a symlink was followed");
  }
  unlink(link), unlink(path);
  if (g_fail != 0) return 1;
  printf("PASS guest_file\n");
  return 0;
}
