// Host test of app/jni/private_dir.h (round 128, blocker 94): the app's own directories are 0700
// and its own; a wider mode is repaired, a symlink / file / foreign uid is refused.
// Usage: t_private_dir <scratch dir>      Last line "PASS private_dir".
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "private_dir.h"

static int failures = 0;
static void check(bool ok, const char* what) {
  if (ok) return;
  printf("FAIL %s\n", what);
  ++failures;
}
static unsigned mode_of(const char* p) {
  struct stat st;
  return lstat(p, &st) == 0 ? unsigned(st.st_mode & 07777) : 99999u;
}

int main(int argc, char** argv) {
  if (argc != 2) return 2;
  char base[1024], p[1200], q[1200], why[128];
  snprintf(base, sizeof base, "%s/private_dir", argv[1]);
  snprintf(p, sizeof p, "rm -rf '%s'", base);
  if (system(p) != 0) return 2;
  mkdir(argv[1], 0700);
  mkdir(base, 0700);
  umask(0);  // a 0700 result must come from the code, not from the umask

  snprintf(p, sizeof p, "%s/new", base);
  check(private_dir(p, why, sizeof why) == PrivateDir::kOk, "a new directory is not ok");
  check(mode_of(p) == 0700, "a new directory is not 0700");
  check(private_dir(p, why, sizeof why) == PrivateDir::kOk, "an existing 0700 directory is not ok");

  const unsigned wide[] = {0777, 0755, 0750, 0705, 0770, 0701};
  for (unsigned m : wide) {
    snprintf(p, sizeof p, "%s/wide%o", base, m);
    mkdir(p, m);
    chmod(p, m);
    const PrivateDir r = private_dir(p, why, sizeof why);
    char what[200];
    snprintf(what, sizeof what, "mode %o is not repaired (result %d)", m, int(r));
    check(r == PrivateDir::kRepaired, what);
    snprintf(what, sizeof what, "mode %o is not 0700 afterwards (%o)", m, mode_of(p));
    check(mode_of(p) == 0700, what);
    char want[32];
    snprintf(want, sizeof want, "was mode %o", m);
    snprintf(what, sizeof what, "the repair does not name the old mode %o: \"%s\"", m, why);
    check(strstr(why, want) != nullptr, what);
  }

  // A symlink to a directory is refused, not followed (and the target is untouched).
  snprintf(p, sizeof p, "%s/target", base);
  mkdir(p, 0755);
  chmod(p, 0755);
  snprintf(q, sizeof q, "%s/link", base);
  check(symlink(p, q) == 0, "cannot make the symlink");
  check(private_dir(q, why, sizeof why) == PrivateDir::kRefused, "a symlink is not refused");
  check(strstr(why, "symlink") != nullptr, "the symlink refusal does not say symlink");
  check(mode_of(p) == 0755, "the symlink's target was changed");
  snprintf(q, sizeof q, "%s/dangling", base);
  check(symlink("/nonexistent-r128", q) == 0, "cannot make the dangling symlink");
  check(private_dir(q, why, sizeof why) == PrivateDir::kRefused, "a dangling symlink is not refused");

  snprintf(q, sizeof q, "%s/file", base);
  const int fd = open(q, O_CREAT | O_WRONLY, 0600);
  if (fd >= 0) close(fd);
  check(fd >= 0 && private_dir(q, why, sizeof why) == PrivateDir::kRefused, "a file is not refused");

  // A directory of another uid is refused.
  if (geteuid() == 0) {
    snprintf(q, sizeof q, "%s/foreign", base);
    mkdir(q, 0700);
    check(chown(q, 12345, 12345) == 0, "chown failed");
    check(private_dir(q, why, sizeof why) == PrivateDir::kRefused, "a foreign uid is not refused");
  } else {
    // "/" is root's: refused for the uid, never chmod'ed.
    const unsigned before = mode_of("/");
    check(private_dir("/", why, sizeof why) == PrivateDir::kRefused, "root's / is not refused");
    check(strstr(why, "uid") != nullptr, "the foreign refusal does not name the uid");
    check(mode_of("/") == before, "a foreign directory's mode was changed");
  }
  snprintf(q, sizeof q, "%s/no/such/dir", base);
  check(private_dir(q, why, sizeof why) == PrivateDir::kRefused, "a missing parent is not refused");

  if (failures == 0) printf("PASS private_dir\n");
  return failures == 0 ? 0 : 1;
}
