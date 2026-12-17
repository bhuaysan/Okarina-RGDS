// Which guest program a run starts: libguest.so, the 32-bit one whose CPU runs the game's own code,
// or libguest64.so, which translates that code for a CPU without 32-bit state (runtime/guest64).
//
// The device is asked by trying: the 32-bit program is executed once without arguments, which makes
// it print its usage and exit, and only the kernel's ENOEXEC ("an executable is not in a recognized
// format, is for the wrong architecture", execve(2)) picks the other one. Android's list of ABIs
// does not tell: ro.product.cpu.abilist32 is empty on the RG DDS, which has no 32-bit state, and on
// the RG DS, which runs the 32-bit guest (both read on 2026-12-17).
#pragma once

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

namespace guest_pick {

// 0 when the kernel executes `program`, else execve's errno. vfork: the app's process is large and
// has many threads; the child only makes system calls.
inline int exec_error(const char* program) {
  int fd[2];
  if (pipe2(fd, O_CLOEXEC) != 0) return errno;
  const int null = open("/dev/null", O_RDWR | O_CLOEXEC);
  char* const argv[] = {const_cast<char*>(program), nullptr};
  char* const envp[] = {nullptr};
  const pid_t pid = vfork();
  if (pid == 0) {
    if (null >= 0) dup2(null, 1), dup2(null, 2);
    execve(program, argv, envp);
    const int e = errno;
    (void)!write(fd[1], &e, sizeof e);
    _exit(127);
  }
  int err = pid < 0 ? errno : 0;
  close(fd[1]);
  if (null >= 0) close(null);
  if (pid > 0) {
    int e = 0;
    ssize_t n;
    while ((n = read(fd[0], &e, sizeof e)) < 0 && errno == EINTR) {}
    if (n == ssize_t(sizeof e)) err = e;
    while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
  }
  close(fd[0]);
  return err;
}

// The guest's path in `libs`. Without a libguest64.so there (okarina-linux's package) nothing is
// tried. Any other error than ENOEXEC leaves libguest.so, whose start then fails by name.
// Returns the error of the try, 0 without one.
inline int pick(const char* libs, char* out, size_t size) {
  char other[1200];
  snprintf(out, size, "%s/libguest.so", libs);
  snprintf(other, sizeof other, "%s/libguest64.so", libs);
  if (access(other, X_OK) != 0) return 0;
  const int err = exec_error(out);
  if (err == ENOEXEC) snprintf(out, size, "%s", other);
  return err;
}

}  // namespace guest_pick
