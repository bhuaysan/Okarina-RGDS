// Host test of app/jni/private_dir.h (round 128, blocker 94): the app's own directories are 0700
// and its own; a wider mode is repaired, a symlink / file / foreign uid is refused.
// ROADMAP item 140: app/jni/shared_save.h, the packaged game's save folder in shared storage: only
// the shape Main.java makes is taken, and the folder must be a real directory (no symlink).
// Usage: t_private_dir <scratch dir>      Last line "PASS private_dir".
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "private_dir.h"
#include "shared_save.h"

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

  // Item 140: the shared save folder's shape.
  const char* good[] = {"/storage/emulated/0/OoT3D-Native/saves", "/storage/1234-ABCD/OoT3D-Native/saves"};
  for (const char* g : good) check(shared_save_path_ok(g), "a shared save path Main.java makes is refused");
  const char* bad[] = {"", "/", "/storage/OoT3D-Native/saves", "/sdcard/OoT3D-Native/saves",
                       "/data/data/x/OoT3D-Native/saves", "/storage/emulated/0/OoT3D-Native/saves/",
                       "/storage/emulated/0/OoT3D-Native/saves2", "/storage/emulated/0/OoT3D-Native/save",
                       "/storage/emulated/0/../0/OoT3D-Native/saves", "/storage/./0/OoT3D-Native/saves",
                       "/storage//0/OoT3D-Native/saves", "storage/emulated/0/OoT3D-Native/saves",
                       "/storage/emulated/0/x/OoT3D-Native/saves/../../OoT3D-Native/saves",
                       "/storage/emulated/0/OoT3D-Nativeasaves"};
  for (const char* b : bad) {
    if (shared_save_path_ok(b)) printf("FAIL shared save path taken: \"%s\"\n", b), ++failures;
    check(!shared_save_dir(b, why, sizeof why) && why[0] != '\0', "a bad shape is not refused by name");
  }
  // The savestates beside the saves; a buffer too small is refused, not cut.
  char st[128];
  check(shared_states_path("/storage/emulated/0/OoT3D-Native/saves", st, sizeof st) &&
            strcmp(st, "/storage/emulated/0/OoT3D-Native/states") == 0,
        "the states folder is not OoT3D-Native/states beside the saves");
  check(!shared_states_path("/storage/emulated/0/OoT3D-Native/saves", st, 20),
        "a states path longer than its buffer is not refused");
  // The folder: made when missing, taken when it is a directory of any mode, refused as a symlink
  // (the target untouched), a file or under a missing parent.
  snprintf(p, sizeof p, "%s/shared", base);
  check(shared_save_dir_at(p, why, sizeof why), "a new shared folder is refused");
  struct stat sst;
  check(stat(p, &sst) == 0 && S_ISDIR(sst.st_mode), "the shared folder was not made");
  chmod(p, 0777);
  check(shared_save_dir_at(p, why, sizeof why), "a 0777 shared folder (FUSE's modes) is refused");
  snprintf(q, sizeof q, "%s/shared-link", base);
  check(symlink(p, q) == 0, "cannot make the shared symlink");
  check(!shared_save_dir_at(q, why, sizeof why) && strstr(why, "symlink") != nullptr,
        "a symlinked shared folder is not refused as a symlink");
  snprintf(q, sizeof q, "%s/file", base);
  check(!shared_save_dir_at(q, why, sizeof why), "a file as the shared folder is not refused");
  snprintf(q, sizeof q, "%s/no/such/OoT3D-Native/saves", base);
  check(!shared_save_dir_at(q, why, sizeof why) && strstr(why, "cannot make") != nullptr,
        "a shared folder under a missing parent is not refused");

  if (failures == 0) printf("PASS private_dir\n");
  return failures == 0 ? 0 : 1;
}
