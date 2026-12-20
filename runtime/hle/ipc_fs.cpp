// The file system service "fs:USER" and the files it opens (docs/overnight/026-mutex-recursion.md,
// 028-romfs-open.md, 029-romfs-read.md, 052-save-archive-read.md, 056-b-save-write.md).
// Command headers:
// docs/reference/Filesystem services - 3dbrew.html; request and reply of each command: its own
// saved page. Only the commands the game's own run has asked for are answered.
// HLE-STATUS [fs:USER] partial: RomFS read in place; SaveData as a host directory (D11), its changes reach a later run only through ControlArchive commit (the run works in a view, a helper thread makes each commit durable behind an undo copy, put back at start after a kill); DeleteFile of a closed existing file; savestate: stored, the save files copied, an open one reopened by its name
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../shared/boundary.h"
#include "handles.h"
#include "ipc.h"
#include "state.h"

#include "svc_handlers.h"

namespace {

// The RomFS level-3 image: a byte range of the user's own container, read in place
// (PLAN.md §6.3). Set once from the --romfs argument; -1 while none was given.
int g_romfs_fd = -1;
uint64_t g_romfs_offset = 0;
uint64_t g_romfs_size = 0;
char g_romfs_spec[4096];

// One number of the --romfs argument, decimal or 0x-hex; the whole text, nothing after it.
bool parse_u64(const char* text, uint64_t* out) {
  if (*text == 0) return false;
  char* end = nullptr;
  *out = strtoull(text, &end, 0);
  return *end == 0;
}

// The save data, by the owner's rule D11: one host file per guest file under --save-dir, one
// subdirectory per archive. Archive 0x4 SaveData is "<save-dir>/savedata"; when it is missing,
// OpenArchive creates it: the game's first boot sees it formatted and empty (ledger A73).
char g_save_dir[4096] = "build/save";
// The u64 handles OpenArchive gave out and CloseArchive has not taken back; 0 is none.
uint64_t g_archives[16];
uint64_t g_archive_next = 1;

bool archive_open(uint64_t handle) {
  for (const uint64_t a : g_archives)
    if (handle != 0 && a == handle) return true;
  return false;
}

// A save file is at most this large: SetSize beyond it stops. The game asks for 0x14DC
// (ledger A82); the archive's real quota is on no saved page.
constexpr uint64_t kSaveFileMax = 0x100000;

// --- the commit (ControlArchive action 0, "Commits save data changes":
// docs/reference/FS_ControlArchive - 3dbrew.html) ----------------------------------------------
// A later run sees the archive's files as of the last commit (or, after a kill or a power loss
// while the commit's durability work still runs, the one before), never a mix of committed and
// uncommitted ones, and never a file torn by a kill between the game's writes.
// Two directories: <save-dir>/savedata holds the archive as committed, and only the helper thread
// below changes it; the guest's view is savedata/ itself until this run's first change, then
// <save-dir>/savedata.work, a copy made then (without fsync) and kept for the rest of the run
// (g_view_work). Every change of the game goes to the view; its own reads see it. A commit takes
// a copy of the view's files into memory (a job) and returns; the helper then makes it durable,
// in this order, each step on disk before the next (fsync):
//   1. the archive's files copied to an undo directory: into savedata.undo.tmp, files and
//      directory fsynced, then renamed to savedata.undo and the rename synced;
//   2. the job's files written into savedata/ in place, the files it no longer has unlinked;
//   3. the files and savedata/ fsynced; savedata.undo renamed to savedata.drop - that rename is
//      the commit point - and the rename synced; savedata.drop removed.
// So savedata/ is written in place only after its undo copy is durable (step 1 before 2): a power
// loss at any point leaves either savedata/ as committed before, or savedata.undo beside it,
// which the next start puts back. At start (fs_save_recover) what a killed run left is undone: a
// savedata.undo is put back in place of savedata/, savedata.work and the commit's other own
// names are removed. Only a directory renamed to a free name is used: Android's shared storage
// (a FUSE file system) has no renameat2 RENAME_EXCHANGE (state.cpp, no_exchange). The four names
// beside savedata/ in --save-dir are the archive's own.
// The game's FS reply never waits for an fsync - on the RG DS
// Plus's exFAT card one fsync flushes the whole device (sync_blockdev) and held the guest 150-430
// ms. What it costs: a commit is durable some time after the game was told it succeeded (the
// helper's time, 50-450 ms measured there); a kill or power loss in that time loses that commit
// only (the next run sees the one before); and the archive's files are written twice per commit
// (the view, then savedata/).
// ASSUMPTION: the game commits after every change it makes to the archive: its only FSFile
// Write call site, 0x0042CA20 in 0x0042C964 (after OpenFile Write|Create 0x0042C9D0 and SetSize
// 0x0042C9F0), is followed by the file's Close (0x0042CA3C) and, when every step succeeded, by
// the commit at 0x0042CA58 (0x002FBFA8 sends ControlArchive 0x080D0144 from 0x00435E4C); its
// other archive change path, 0x0041E7CC, commits at 0x0041E7E4; every other OpenFile site opens
// Read (flags 1). A file select's delete (the owner's recording 20261204-123600, replayed with
// --svc-trace) sends DeleteFile, ControlArchive action 0, CloseArchive. Flips if a run shows a
// change the game closes the archive on uncommitted (CloseArchive below stops on it).
bool g_changed = false;    // the view holds changes no commit has taken
bool g_view_work = false;  // the guest's view is savedata.work (from this run's first change on)

// The helper's queue: the jobs the commits handed over, oldest first, run one at a time in that
// order. g_q_lock guards everything here; the guest threads (one runs at a time) and the helper
// are its only users. The helper runs no guest code and touches no guest memory: a job is the
// files' bytes on the host heap.
struct SaveFile {
  char name[260];   // "/" and the name
  char* data;
  size_t size;
};
struct SaveJob {
  uint32_t frame;   // the guest frame of its commit, for the --measure line
  uint32_t n;
  SaveFile* files;
  SaveJob* next;
};
pthread_mutex_t g_q_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t g_q_work = PTHREAD_COND_INITIALIZER;   // the helper waits for a job
pthread_cond_t g_q_idle = PTHREAD_COND_INITIALIZER;   // a guest thread waits for an empty queue
SaveJob* g_q_head = nullptr;
SaveJob** g_q_tail = &g_q_head;
bool g_q_busy = false;        // the helper runs a job it took off the queue
bool g_helper_on = false;     // the helper thread exists (made at the first commit)
char g_failed[4800];          // not empty: a job failed - why; the helper takes no more
uint32_t g_failed_frame = 0;
bool g_failed_told = false;   // its STOP line is printed
thread_local bool t_helper = false;

void job_free(SaveJob* job) {
  for (uint32_t i = 0; i < job->n; ++i) free(job->files[i].data);
  free(job->files);
  free(job);
}

// Until the helper has nothing queued or running (or has failed).
void wait_idle() {
  pthread_mutex_lock(&g_q_lock);
  while (g_failed[0] == '\0' && (g_q_head != nullptr || g_q_busy))
    pthread_cond_wait(&g_q_idle, &g_q_lock);
  pthread_mutex_unlock(&g_q_lock);
}

bool helper_failed(char* why, size_t size, uint32_t* frame) {
  pthread_mutex_lock(&g_q_lock);
  const bool failed = g_failed[0] != '\0';
  if (failed) {
    snprintf(why, size, "%s", g_failed);
    *frame = g_failed_frame;
  }
  pthread_mutex_unlock(&g_q_lock);
  return failed;
}

// OOT3D_FS_KILL_AT=<n>: the n-th of the steps below (counted from 1 in this process, on the
// guest threads and the helper together) prints "guest: FS KILL <n> <step>" and the process kills
// itself (SIGKILL) - the kill tests' way (tests/guest/save_kill.sh, tests/rom/checks/save-kill.sh)
// to end a run at each step. With it set, a guest thread's step first waits for the helper's
// queue to empty, so the steps keep one order from run to run (the helper's steps of a commit
// come before the guest's steps of the next change); without it nothing here waits.
void kill_point(const char* step) {
  static const uint32_t at = [] {
    const char* e = getenv("OOT3D_FS_KILL_AT");
    return e != nullptr ? uint32_t(strtoul(e, nullptr, 10)) : 0u;
  }();
  static uint32_t n = 0;
  if (at == 0) return;
  if (!t_helper) wait_idle();
  if (__atomic_add_fetch(&n, 1, __ATOMIC_SEQ_CST) != at) return;
  fprintf(stderr, "guest: FS KILL %u %s\n", unsigned(at), step);
  raise(SIGKILL);
}

void archive_path(char* out, size_t size, const char* suffix) {
  snprintf(out, size, "%s/savedata%s", g_save_dir, suffix);
}

// The guest's view of the archive: savedata/ until the run's first change, then savedata.work.
void view_path(char* out, size_t size, const char* name) {
  snprintf(out, size, "%s/savedata%s%s", g_save_dir, g_view_work ? ".work" : "", name);
}

// A directory of the commit's own (savedata.undo.tmp, .drop, .work) removed; false when
// something that is not a directory of files is at the name (never followed, never removed).
bool remove_own(const char* dir) {
  struct stat64 st;
  if (lstat64(dir, &st) != 0) return errno == ENOENT;
  if (!S_ISDIR(st.st_mode)) return false;
  state_remove_files(dir);
  return lstat64(dir, &st) != 0 && errno == ENOENT;
}

// Every entry of `dir` must be a regular file with a name OpenFile admits (it makes no other);
// `each` gets its "/name" and host path and returns false to stop. false: *bad says why.
template <typename F>
bool each_save_file(const char* dir, char* bad, size_t bad_size, F each) {
  DIR* d = opendir(dir);
  if (d == nullptr) {
    snprintf(bad, bad_size, "cannot read %s: %s", dir, strerror(errno));
    return false;
  }
  bool ok = true;
  while (ok) {
    errno = 0;
    const dirent* e = readdir(d);
    if (e == nullptr) {
      if (errno != 0) {
        snprintf(bad, bad_size, "cannot read %s: %s", dir, strerror(errno));
        ok = false;
      }
      break;
    }
    if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
    char name[260], path[4600];
    snprintf(name, sizeof name, "/%s", e->d_name);
    snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
    struct stat64 st;
    if (strlen(e->d_name) > 254 || !fs_save_name_ok(name) || lstat64(path, &st) != 0 ||
        !S_ISREG(st.st_mode)) {
      snprintf(bad, bad_size, "%s is not a file OpenFile could have made", path);
      ok = false;
    } else {
      ok = each(name, path);
    }
  }
  closedir(d);
  return ok;
}

// --measure (spike S43): the guest thread's part of a save and the helper's each print one line,
// "guest: SAVE frame <f> <change|commit|durable> <ms> ms: <step> <ms>, ...; <guest|helper>
// thread: <n> voluntary switches, <n> involuntary, <n> major faults, user <ms> system <ms>": the
// frame the capture records (capture_state_frame; the commit's for the helper's line), each
// step's wall time (CLOCK_MONOTONIC) and the thread's rusage over the whole (RUSAGE_THREAD; a
// voluntary switch is one "to await availability of a resource", docs/reference/getrusage(2) -
// Linux man-pages 6.19.txt). "change" and "commit" are the time the game waits for; "durable" is
// the helper's, beside the game. A wall time far above user + system is time the thread was
// blocked in the kernel. A guest thread's whole also goes to the frame's STALL line
// (capture_measure_save). Nothing is read or printed while --measure is off.
struct SaveSteps {
  bool on = capture_measure_on();
  uint64_t t0 = 0, last = 0;
  rusage r0{};
  char text[512] = "";
  size_t used = 0;
  static uint64_t now() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
  }
  SaveSteps() {
    if (!on) return;
    getrusage(RUSAGE_THREAD, &r0);
    t0 = last = now();
  }
  void step(const char* name) {
    if (!on) return;
    const uint64_t t = now();
    if (used < sizeof text) {
      const int n = snprintf(text + used, sizeof text - used, "%s%s %.3f", used != 0 ? ", " : "",
                             name, double(t - last) / 1e6);
      if (n > 0) used += size_t(n);
    }
    last = t;
  }
  void end(const char* what, uint32_t frame) {
    if (!on) return;
    rusage r;
    getrusage(RUSAGE_THREAD, &r);
    const uint64_t all = last - t0;   // the sum of the steps
    const auto ms = [](const timeval& a, const timeval& b) {
      return double(a.tv_sec - b.tv_sec) * 1e3 + double(a.tv_usec - b.tv_usec) / 1e3;
    };
    fprintf(stderr,
            "guest: SAVE frame %u %s %.3f ms: %s; %s thread: %ld voluntary switches, %ld "
            "involuntary, %ld major faults, user %.3f system %.3f ms\n",
            unsigned(frame), what, double(all) / 1e6, text, t_helper ? "helper" : "guest",
            long(r.ru_nvcsw - r0.ru_nvcsw), long(r.ru_nivcsw - r0.ru_nivcsw),
            long(r.ru_majflt - r0.ru_majflt), ms(r.ru_utime, r0.ru_utime),
            ms(r.ru_stime, r0.ru_stime));
    if (!t_helper) capture_measure_save(all);
  }
};

// One file copied, no fsync (the view: nothing durable rests on it). false: errno says why.
bool copy_plain(const char* from, const char* to) {
  const int in = open(from, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (in < 0) return false;
  const int out = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
  bool ok = out >= 0;
  char buf[16384];
  while (ok) {
    const ssize_t n = read(in, buf, sizeof buf);
    if (n <= 0) {
      ok = n == 0;
      break;
    }
    for (ssize_t done = 0; ok && done < n;) {
      const ssize_t w = write(out, buf + done, size_t(n - done));
      ok = w > 0;
      done += w > 0 ? w : 0;
    }
  }
  const int saved = errno;
  close(in);
  if (out >= 0) close(out);
  errno = saved;
  return ok;
}

// `size` bytes from offset 0 of `fd` into `to`, or from `from` into it; false: errno says why.
bool read_all(int fd, char* to, size_t size) {
  for (size_t done = 0; done < size;) {
    const ssize_t n = pread64(fd, to + done, size - done, off64_t(done));
    if (n <= 0) return false;
    done += size_t(n);
  }
  return true;
}
bool write_all(int fd, const char* from, size_t size) {
  for (size_t done = 0; done < size;) {
    const ssize_t n = pwrite64(fd, from + done, size - done, off64_t(done));
    if (n <= 0) return false;
    done += size_t(n);
  }
  return true;
}

// The helper's part of one commit (the steps 1-3 above). false: why says what failed.
bool job_run(const SaveJob& job, char* why, size_t size) {
  SaveSteps steps;
  char dir[4200], tmp[4300], undo[4300], drop[4300];
  archive_path(dir, sizeof dir, "");
  archive_path(tmp, sizeof tmp, ".undo.tmp");
  archive_path(undo, sizeof undo, ".undo");
  archive_path(drop, sizeof drop, ".drop");
  // 1. The undo copy.
  if (!remove_own(tmp) || mkdir(tmp, 0755) != 0) {
    snprintf(why, size, "cannot make %s", tmp);
    return false;
  }
  char bad[4600] = "";
  bool ok = each_save_file(dir, bad, sizeof bad, [&](const char* name, const char* from) {
    char to[4600];
    snprintf(to, sizeof to, "%s%s", tmp, name);
    if (state_copy_file(from, to)) return true;
    snprintf(bad, sizeof bad, "%s cannot be copied: %s", from, strerror(errno));
    return false;
  });
  if (!ok) return snprintf(why, size, "%s", bad), false;
  steps.step("undo copy+fsync");
  if (!state_sync_dir(tmp)) return snprintf(why, size, "cannot sync %s", tmp), false;
  steps.step("fsync undo dir");
  kill_point("undo copied");
  if (rename(tmp, undo) != 0 || !state_sync_dir(g_save_dir))
    return snprintf(why, size, "cannot put %s in place", undo), false;
  steps.step("rename+fsync save-dir");
  kill_point("undo in place");
  // 2. The job's files in place; what it no longer has unlinked.
  ok = each_save_file(dir, bad, sizeof bad, [&](const char* name, const char* path) {
    for (uint32_t i = 0; i < job.n; ++i)
      if (strcmp(job.files[i].name, name) == 0) return true;
    if (unlink(path) == 0) return true;
    snprintf(bad, sizeof bad, "cannot unlink %s: %s", path, strerror(errno));
    return false;
  });
  for (uint32_t i = 0; ok && i < job.n; ++i) {
    const SaveFile& f = job.files[i];
    char path[4600];
    snprintf(path, sizeof path, "%s%s", dir, f.name);
    const int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0644);
    ok = fd >= 0 && ftruncate64(fd, off64_t(f.size)) == 0 && write_all(fd, f.data, f.size);
    if (!ok) snprintf(bad, sizeof bad, "cannot write %s: %s", path, strerror(errno));
    if (fd >= 0) close(fd);
  }
  if (!ok) return snprintf(why, size, "%s", bad), false;
  steps.step("apply");
  kill_point("applied");
  // 3. Durable, then the commit point.
  ok = each_save_file(dir, bad, sizeof bad, [&](const char*, const char* path) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    const bool synced = fd >= 0 && fsync(fd) == 0;
    if (fd >= 0) close(fd);
    if (!synced) snprintf(bad, sizeof bad, "%s cannot be synced: %s", path, strerror(errno));
    return synced;
  });
  if (!ok) return snprintf(why, size, "%s", bad), false;
  steps.step("fsync files");
  if (!state_sync_dir(dir)) return snprintf(why, size, "cannot sync %s", dir), false;
  steps.step("fsync dir");
  kill_point("commit synced");
  if (!remove_own(drop) || rename(undo, drop) != 0 || !state_sync_dir(g_save_dir))
    return snprintf(why, size, "cannot move %s aside", undo), false;
  steps.step("rename+fsync save-dir");
  kill_point("committed");
  if (!remove_own(drop)) return snprintf(why, size, "cannot remove %s", drop), false;
  steps.step("remove undo");
  kill_point("undo removed");
  steps.end("durable", job.frame);
  return true;
}

void* helper_main(void*) {
  t_helper = true;
  pthread_mutex_lock(&g_q_lock);
  for (;;) {
    while (g_q_head == nullptr) pthread_cond_wait(&g_q_work, &g_q_lock);
    SaveJob* job = g_q_head;
    g_q_head = job->next;
    if (g_q_head == nullptr) g_q_tail = &g_q_head;
    g_q_busy = true;
    pthread_mutex_unlock(&g_q_lock);
    char why[4600] = "";
    const bool ok = job_run(*job, why, sizeof why);
    pthread_mutex_lock(&g_q_lock);
    g_q_busy = false;
    if (!ok) {   // the rest is not run: each job rests on the one before it
      snprintf(g_failed, sizeof g_failed, "%s", why);
      g_failed_frame = job->frame;
      while (SaveJob* rest = g_q_head) {
        g_q_head = rest->next;
        job_free(rest);
      }
      g_q_tail = &g_q_head;
    }
    if (!ok) capture_commit(boundary::kCommitFailed);
    else if (!g_q_head) capture_commit(boundary::kCommitIdle);
    job_free(job);
    pthread_cond_broadcast(&g_q_idle);
  }
}

// The helper is made with every signal blocked, so that it never takes one meant for the process
// (a guest thread's own fault and service-call signals are sent to that thread).
void helper_start() {
  if (g_helper_on) return;
  sigset_t all, old;
  sigfillset(&all);
  pthread_sigmask(SIG_SETMASK, &all, &old);
  pthread_t t;
  const int e = pthread_create(&t, nullptr, helper_main, nullptr);
  pthread_sigmask(SIG_SETMASK, &old, nullptr);
  if (e != 0) hle_stop("ControlArchive commit: no host thread for the save's durability work");
  pthread_detach(t);
  g_helper_on = true;
  atexit([] { fs_save_end(); });
}

// A guest thread learns of a failed job here: at every fs:USER request, at every VBlank
// (threads.cpp) and where it waits for the queue. It stops by name.
void failed_stop() {
  char why[4800];
  uint32_t frame = 0;
  if (!helper_failed(why, sizeof why, &frame)) return;
  g_failed_told = true;
  hle_stop("ControlArchive commit of frame %u (on the save's helper thread): %s", unsigned(frame),
           why);
}

// Before every change (OpenFile Write|Create of a new file, SetSize, Write, DeleteFile): the
// first one after a commit waits for the helper's queue (the commits before it are on disk, so
// savedata/ is the view's last commit), and the run's first one makes the view (above).
void before_change() {
  if (g_changed) return;
  SaveSteps steps;
  if (g_helper_on) {
    wait_idle();
    failed_stop();
  }
  steps.step("wait");
  if (!g_view_work) {
    char dir[4200], work[4300];
    archive_path(dir, sizeof dir, "");
    archive_path(work, sizeof work, ".work");
    if (!remove_own(work) || mkdir(work, 0755) != 0) hle_stop("SaveData: cannot make %s", work);
    char bad[4600] = "";
    const bool ok = each_save_file(dir, bad, sizeof bad, [&](const char* name, const char* from) {
      char to[4600];
      snprintf(to, sizeof to, "%s%s", work, name);
      if (copy_plain(from, to)) return true;
      snprintf(bad, sizeof bad, "%s cannot be copied: %s", from, strerror(errno));
      return false;
    });
    if (!ok) hle_stop("SaveData: %s", bad);
    g_view_work = true;
    // Every save file the game has open now refers to the view's copy, at the same descriptor.
    for (const KObject* o = objects_first(); o != nullptr; o = o->live_next) {
      if (o->kind != ObjKind::session || o->a != kServiceFsFile || o->c == 0 || (o->b & 1) != 0)
        continue;
      char path[4400];
      view_path(path, sizeof path, static_cast<const char*>(o->p));
      const int mode = (o->b >> 1) == 1 ? O_RDONLY : O_WRONLY | O_CREAT;
      const int fd = open(path, mode | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0644);
      if (fd < 0 || dup2(fd, int(o->c - 1)) < 0) hle_stop("SaveData: cannot reopen %s", path);
      close(fd);
    }
    steps.step("view");
  }
  g_changed = true;
  steps.end("change", capture_state_frame());
}

// The guest thread's part of a commit: the view's files into a job, queued. The game's reply
// waits for nothing else.
void commit() {
  if (g_helper_on) failed_stop();
  if (!g_changed) return;
  SaveSteps steps;
  char work[4300];
  archive_path(work, sizeof work, ".work");
  SaveJob* job = static_cast<SaveJob*>(calloc(1, sizeof(SaveJob)));
  if (job == nullptr) hle_stop("ControlArchive commit: out of memory");
  const uint32_t frame = capture_state_frame();
  job->frame = frame;
  uint32_t cap = 0;
  char bad[4600] = "";
  const bool ok = each_save_file(work, bad, sizeof bad, [&](const char* name, const char* path) {
    if (job->n == cap) {
      cap = cap == 0 ? 8 : cap * 2;
      SaveFile* more = static_cast<SaveFile*>(realloc(job->files, cap * sizeof(SaveFile)));
      if (more == nullptr) hle_stop("ControlArchive commit: out of memory");
      job->files = more;
    }
    SaveFile& f = job->files[job->n];
    f = SaveFile{};
    snprintf(f.name, sizeof f.name, "%s", name);
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat64 st;
    bool read = fd >= 0 && fstat64(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                uint64_t(st.st_size) <= kSaveFileMax;
    if (read) {
      f.size = size_t(st.st_size);
      f.data = static_cast<char*>(malloc(f.size != 0 ? f.size : 1));
      read = f.data != nullptr && read_all(fd, f.data, f.size);
    }
    if (fd >= 0) close(fd);
    ++job->n;   // freed with the job, read or not
    if (!read) snprintf(bad, sizeof bad, "%s cannot be read: %s", path, strerror(errno));
    return read;
  });
  if (!ok) hle_stop("ControlArchive commit: %s", bad);
  steps.step("copy");
  helper_start();
  pthread_mutex_lock(&g_q_lock);
  // A previous job could have failed while we copied this one.
  if (g_failed[0]) {
    pthread_mutex_unlock(&g_q_lock);
    job_free(job);
    failed_stop();
    return;
  }
  capture_commit(boundary::kCommitPending);
  *g_q_tail = job;
  g_q_tail = &job->next;
  pthread_cond_signal(&g_q_work);
  pthread_mutex_unlock(&g_q_lock);
  g_changed = false;
  steps.step("queue");
  steps.end("commit", frame);   // the job may be the helper's or freed by now
}

// The one path form the game sends to the save archive (OpenFile, DeleteFile): UTF16 (Filesystem
// services: PathType), "/" and a name of letters, digits, '_', '-' and '.' (not first), then the
// terminator, `size` bytes in all, descriptor "(size << 14) | 2". No guest path can leave the
// archive's directory. `name` (0x100 bytes) gets the ASCII name with its "/"; anything else
// stops, naming `what`.
void save_path_name(const char* what, uint32_t type, uint32_t size, uint32_t desc, uint32_t ptr,
                    char* name) {
  if (type != 4 || size < 6 || size > 0x200 || size % 2 != 0 || desc != ((size << 14) | 2) ||
      !guest_range_ok(ptr, size))
    hle_stop("%s path type %u size %u", what, unsigned(type), unsigned(size));
  const uint32_t chars = size / 2 - 1;
  for (uint32_t i = 0; i <= chars; ++i) {
    uint16_t c;
    memcpy(&c, reinterpret_cast<const char*>(ptr) + 2 * i, 2);   // may be unaligned
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-';
    const bool ok = i == chars ? c == 0 : i == 0 ? c == '/' : letter || (c == '.' && i > 1);
    if (!ok)
      hle_stop("%s path character %u of %u: 0x%04x", what, unsigned(i), unsigned(chars),
               unsigned(c));
    name[i] = char(c);
  }
}

}  // namespace

bool fs_save_dir_set(const char* dir, const char** why) {
  // Any name the host takes; the directory and its archive subdirectories are made when the
  // game opens an archive.
  *why = "the directory name is empty or too long";
  const size_t length = strlen(dir);
  if (length == 0 || length >= sizeof g_save_dir) return false;
  memcpy(g_save_dir, dir, length + 1);
  return true;
}

bool fs_save_lock(const char** why) {
  // Two guests never work in one --save-dir at once - a guest that
  // outlived its app (it ends at its next boundary wait, at most a wait timeout later: 1 s in the
  // app) would race the next guest's recovery and commits. The lock is flock(2) on the
  // directory itself (flock "places ... a lock on the open file specified by fd", any open file;
  // a lock file would be one more entry in a folder the player sees and the save tests compare),
  // held by this process until it ends ("released ... when all such file descriptors have been
  // closed": docs/reference/flock(2) - Linux man-pages 6.13.txt), so a killed guest never leaves
  // it held. On the device --save-dir may be shared storage, a FUSE file system: there flock(2)
  // is handled by the FUSE kernel module when the file system has no locking of its own, which
  // works between the processes of one device (docs/reference/libfuse - file locking on
  // FUSE.txt). ASSUMPTION: the device's FUSE folder takes flock(2) on a directory (no EINVAL or
  // ENOLCK); flips if a device run stops with "cannot lock --save-dir".
  // A held lock is waited for, up to kSaveLockWaitMs - longer than the app's
  // boundary wait (1 s), so a guest whose app just died ends first, and shorter than the app's
  // quiet limit (5 s), so the app hears this run's own end - then the run stops by name.
  constexpr int kSaveLockWaitMs = 4000, kStepMs = 50;
  *why = "cannot make --save-dir";
  if (mkdir(g_save_dir, 0755) != 0 && errno != EEXIST) return false;
  *why = "cannot open --save-dir";
  const int fd = open(g_save_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return false;
  for (int waited = 0;;) {
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) return true;  // kept open: held until the process ends
    if (errno != EWOULDBLOCK && errno != EINTR) {
      *why = "cannot lock --save-dir";
      close(fd);
      return false;
    }
    if (waited >= kSaveLockWaitMs) {
      *why = "another guest works in --save-dir (its lock stayed held for 4 s)";
      close(fd);
      return false;
    }
    if (waited == 0) fprintf(stderr, "guest: FS waiting for another guest's lock on --save-dir\n");
    const timespec step = {0, kStepMs * 1000000L};
    nanosleep(&step, nullptr);
    waited += kStepMs;
  }
}

bool fs_save_recover(const char** why) {
  // What a killed run left beside savedata/ (the commit, above): savedata.undo.tmp is an undo
  // copy never put in place, savedata.drop the undo of a finished commit or the changed files
  // a recovery killed before its second rename moved aside, savedata.work a killed run's view -
  // none is kept. savedata.undo holds the files of the last commit: it replaces savedata/,
  // through the free name .drop.
  char dir[4200], tmp[4300], undo[4300], drop[4300], work[4300];
  archive_path(dir, sizeof dir, "");
  archive_path(tmp, sizeof tmp, ".undo.tmp");
  archive_path(undo, sizeof undo, ".undo");
  archive_path(drop, sizeof drop, ".drop");
  archive_path(work, sizeof work, ".work");
  *why = "savedata.undo.tmp or savedata.drop in --save-dir is not a directory of files";
  if (!remove_own(tmp) || !remove_own(drop)) return false;
  *why = "savedata.work in --save-dir is not a directory of files";
  if (!remove_own(work)) return false;
  struct stat64 st;
  if (lstat64(undo, &st) != 0) {
    *why = "cannot read --save-dir";
    return errno == ENOENT;
  }
  *why = "savedata.undo in --save-dir is not a directory";
  if (!S_ISDIR(st.st_mode)) return false;
  *why = "cannot put savedata.undo back in place of savedata in --save-dir";
  if (lstat64(dir, &st) == 0) {
    if (rename(dir, drop) != 0) return false;
    kill_point("recover aside");
  } else if (errno != ENOENT) {
    return false;
  }
  if (rename(undo, dir) != 0 || !state_sync_dir(g_save_dir)) return false;
  kill_point("recovered");
  fprintf(stderr, "guest: FS save data put back to its last commit (a run was killed before it)\n");
  *why = "savedata.drop in --save-dir cannot be removed";
  return remove_own(drop);
}

void fs_save_check() {
  if (g_helper_on) failed_stop();
}

void fs_save_drain() {
  if (!g_helper_on) return;
  wait_idle();
  failed_stop();
}

bool fs_save_end() {
  static bool ended = false;
  if (ended) return !g_failed_told;
  ended = true;
  if (g_helper_on) {
    wait_idle();
    char why[4800];
    uint32_t frame = 0;
    if (!g_failed_told && helper_failed(why, sizeof why, &frame)) {
      g_failed_told = true;
      fprintf(stderr,
              "guest: STOP ControlArchive commit of frame %u (on the save's helper thread): %s\n",
              unsigned(frame), why);
    }
  }
  if (g_view_work) {   // what it holds beyond the last commit is dropped, as a kill drops it
    char work[4300];
    archive_path(work, sizeof work, ".work");
    remove_own(work);
  }
  return !g_failed_told;
}

bool fs_romfs_set(const char* spec, const char** why) {
  // "<file>:<offset>:<size>", as `romtool romfs-range` prints it. The numbers follow the last
  // two colons, so the file name may contain colons of its own.
  *why = "expected <file>:<offset>:<size>";
  const size_t length = strlen(spec);
  if (length >= sizeof g_romfs_spec) return false;
  memcpy(g_romfs_spec, spec, length + 1);
  char* size_text = strrchr(g_romfs_spec, ':');
  if (size_text == nullptr) return false;
  *size_text++ = 0;
  char* offset_text = strrchr(g_romfs_spec, ':');
  if (offset_text == nullptr) return false;
  *offset_text++ = 0;
  uint64_t offset = 0, size = 0;
  if (g_romfs_spec[0] == 0 || !parse_u64(offset_text, &offset) || !parse_u64(size_text, &size) ||
      size == 0)
    return false;
  const int fd = open(g_romfs_spec, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    *why = "cannot open the file";
    return false;
  }
  struct stat64 st;
  if (fstat64(fd, &st) != 0 || offset > uint64_t(st.st_size) ||
      size > uint64_t(st.st_size) - offset) {
    close(fd);
    *why = "the range does not lie inside the file";
    return false;
  }
  g_romfs_fd = fd;
  g_romfs_offset = offset;
  g_romfs_size = size;
  return true;
}

namespace {

// `n` bytes at `at` of the level-3 image; false when they do not lie inside it.
bool romfs_pread(uint64_t at, void* to, size_t n) {
  if (at > g_romfs_size || n > g_romfs_size - at) return false;
  for (size_t done = 0; done < n;) {
    const ssize_t r = pread64(g_romfs_fd, static_cast<char*>(to) + done, n - done,
                              off64_t(g_romfs_offset + at + done));
    if (r <= 0) return false;
    done += size_t(r);
  }
  return true;
}

// One metadata entry of a table (docs/reference/RomFS - 3dbrew.html, "Directory Metadata
// Structure", "File Metadata Structure"): `words` words at `at` of the table, the last of them the
// name's length in bytes, the name (UTF-16) right after them. True when it lies inside the table
// and its name is the `n` ASCII characters at `name`.
bool romfs_entry(uint32_t table, uint32_t length, uint32_t at, uint32_t* w, uint32_t words,
                 const char* name, size_t n, bool* same) {
  const uint64_t head = uint64_t(words) * 4;
  if (at > length || head > length - at || !romfs_pread(uint64_t(table) + at, w, head))
    return false;
  const uint32_t bytes = w[words - 1];
  if (bytes > length - at - head) return false;
  *same = false;
  if (bytes != 2 * n) return true;
  uint16_t text[255];
  if (!romfs_pread(uint64_t(table) + at + head, text, bytes)) return false;
  for (size_t i = 0; i < n; ++i)
    if (text[i] != uint16_t(static_cast<unsigned char>(name[i]))) return true;
  *same = true;
  return true;
}

}  // namespace

bool fs_romfs_given() { return g_romfs_fd >= 0; }

bool fs_romfs_file(const char* path, uint64_t* offset, uint64_t* size, const char** why) {
  *why = "an \"@ romfs\" anchor needs --romfs";
  if (g_romfs_fd < 0) return false;
  static char text[320];
  snprintf(text, sizeof text, "the RomFS has no file %s with data", path);
  *why = text;
  // RomFS - 3dbrew.html, "Level 3 Header Format": words 3/4 the directory metadata table's offset
  // and length, 7/8 the file metadata table's, 9 the file data's offset. The root directory is
  // the directory table's first entry (offset 0, its parent "self if Root"); every unused link is
  // 0xFFFFFFFF.
  uint32_t h[10];
  if (*path != '/' || !romfs_pread(0, h, sizeof h)) return false;
  const uint32_t dirs = h[3], dirs_length = h[4], files = h[7], files_length = h[8];
  // Every entry is at least 0x18 bytes: more steps than that is a loop in the links.
  uint32_t steps = (dirs_length + files_length) / 0x18 + 1;
  uint32_t dir = 0;
  for (const char* p = path + 1;;) {
    const char* slash = strchr(p, '/');
    const size_t n = slash != nullptr ? size_t(slash - p) : strlen(p);
    // A directory: parent, next sibling, first child directory, first file, next in the hash
    // bucket, name length. A file: parent, next sibling, the u64 data offset (from the file data's
    // offset), the u64 data size, next in the hash bucket, name length.
    uint32_t d[6], f[8];
    bool same = false;
    if (n == 0 || n > 255 || !romfs_entry(dirs, dirs_length, dir, d, 6, "", 0, &same)) return false;
    uint32_t at = slash != nullptr ? d[2] : d[3];
    for (;; at = slash != nullptr ? d[1] : f[1]) {
      if (at == 0xFFFFFFFFu || steps-- == 0) return false;
      const bool ok = slash != nullptr ? romfs_entry(dirs, dirs_length, at, d, 6, p, n, &same)
                                       : romfs_entry(files, files_length, at, f, 8, p, n, &same);
      if (!ok) return false;
      if (same) break;
    }
    if (slash != nullptr) {
      dir = at;
      p = slash + 1;
      continue;
    }
    const uint64_t begin = uint64_t(h[9]) + (f[2] | uint64_t(f[3]) << 32);
    const uint64_t bytes = f[4] | uint64_t(f[5]) << 32;
    if (bytes == 0 || begin > g_romfs_size || bytes > g_romfs_size - begin) return false;
    *offset = begin;
    *size = bytes;
    return true;
  }
}

void fs_request(uint32_t* cmd) {
  fs_save_check();
  switch (cmd[0]) {
    case 0x08010002:  // Initialize (docs/reference/FS_Initialize - 3dbrew.html)
      // Request word 1 "Must be value 32 (ProcessId Header)": descriptor 0x20, "Let kernel set
      // value to calling process ProcessID" in word 2 (docs/reference/IPC - 3dbrew.html,
      // Handle Translation). The reply is the header and the result code (the page, Response).
      if (cmd[1] != 0x20) hle_stop("fs:USER Initialize word 1 0x%08x", unsigned(cmd[1]));
      cmd[0] = ipc_header(0x801, 1, 0);
      cmd[1] = 0;   // result
      return;
    case 0x08030204: {  // OpenFileDirectly (docs/reference/FS_OpenFileDirectly - 3dbrew.html)
      // Words: 1 transaction, 2 archive ID, 3/4 archive path type/size, 5/6 file path type/size,
      // 7 open flags, 8 attributes, 9/10 and 11/12 the two paths' descriptors and pointers.
      // Answered: what the game sends (ledger A47) - archive 0x3 SelfNCCH, an EMPTY archive
      // path, and a 0xC-byte BINARY file path of zeros, "the main CXI RomFS", which is the
      // level-3 image; open flags bit 0 Read only (Filesystem services: Archives, PathType,
      // RomFS, OpenFlags). Anything else stops.
      if (cmd[2] != 3) hle_stop("OpenFileDirectly archive 0x%08x", unsigned(cmd[2]));
      if (cmd[3] != 1 || cmd[4] != 1 || cmd[9] != ((1u << 14) | 0x802))
        hle_stop("OpenFileDirectly archive path type %u size %u", unsigned(cmd[3]),
                 unsigned(cmd[4]));
      if (cmd[5] != 2 || cmd[6] != 12 || cmd[11] != ((12u << 14) | 2) ||
          !guest_range_ok(cmd[12], 12))
        hle_stop("OpenFileDirectly file path type %u size %u", unsigned(cmd[5]), unsigned(cmd[6]));
      uint32_t path[3];
      memcpy(path, reinterpret_cast<const void*>(cmd[12]), sizeof path);   // may be unaligned
      if ((path[0] | path[1] | path[2]) != 0)
        hle_stop("OpenFileDirectly SelfNCCH file path %08x %08x %08x", unsigned(path[0]),
                 unsigned(path[1]), unsigned(path[2]));
      if (cmd[7] != 1 || cmd[8] != 0)
        hle_stop("OpenFileDirectly open flags 0x%08x attributes 0x%08x", unsigned(cmd[7]),
                 unsigned(cmd[8]));
      if (g_romfs_fd < 0) hle_stop("OpenFileDirectly RomFS: no --romfs was given");
      KObject* file = object_new(ObjKind::session);
      file->a = kServiceFsFile;
      file->b = 1u << 1;   // open flags 1, Read
      // Reply (the page, Response): header, result, word 2, the file session handle. Word 2 is
      // the handle's translate descriptor, 0x10: moved (IPC, Handle Translation; ledger A48).
      cmd[0] = ipc_header(0x803, 1, 2);
      cmd[1] = 0;   // result
      cmd[2] = 0x10;
      cmd[3] = handle_open(file);
      return;
    }
    case 0x080C00C2: {  // OpenArchive (docs/reference/FS_OpenArchive - 3dbrew.html)
      // Words: 1 archive ID, 2 path type, 3 path size, 4 "(PathSize << 14) | 2", 5 the path.
      // Answered: what the game sends (ledger A73) - archive 0x4 SaveData with an EMPTY path
      // (Filesystem services: Archives, PathType); the path's bytes are not read. Anything
      // else stops.
      if (cmd[1] != 4) hle_stop("OpenArchive archive 0x%08x", unsigned(cmd[1]));
      if (cmd[2] != 1 || cmd[4] != ((cmd[3] << 14) | 2))
        hle_stop("OpenArchive SaveData path type %u size %u", unsigned(cmd[2]), unsigned(cmd[3]));
      char dir[4200];
      snprintf(dir, sizeof dir, "%s/savedata", g_save_dir);
      if ((mkdir(g_save_dir, 0755) != 0 && errno != EEXIST) ||
          (mkdir(dir, 0755) != 0 && errno != EEXIST))
        hle_stop("OpenArchive SaveData: cannot create %s", dir);
      uint32_t slot = 0;
      while (slot < 16 && g_archives[slot] != 0) ++slot;
      if (slot == 16) hle_stop("OpenArchive: 16 archives open");
      g_archives[slot] = g_archive_next++;
      // Reply (the page, Response): header, result, the u64 archive handle.
      cmd[0] = ipc_header(0x80C, 3, 0);
      cmd[1] = 0;   // result
      cmd[2] = uint32_t(g_archives[slot]);
      cmd[3] = uint32_t(g_archives[slot] >> 32);
      return;
    }
    case 0x080E0080: {  // CloseArchive (docs/reference/FS_CloseArchive - 3dbrew.html)
      // Words 1-2 the u64 archive handle; reply header and result. A handle that is not open
      // stops. What a console does with uncommitted changes when the last handle closes (keep
      // them for a later commit, or drop them) is on no saved page, and the game commits first
      // (the ASSUMPTION at g_changed): closing the last one with uncommitted changes stops.
      const uint64_t handle = cmd[1] | uint64_t(cmd[2]) << 32;
      if (!archive_open(handle))
        hle_stop("CloseArchive 0x%llx: not open", (unsigned long long)handle);
      for (uint64_t& a : g_archives)
        if (a == handle) a = 0;
      bool last = true;
      for (const uint64_t a : g_archives) last = last && a == 0;
      if (last && g_changed) hle_stop("CloseArchive 0x%llx: uncommitted changes", (unsigned long long)handle);
      cmd[0] = ipc_header(0x80E, 1, 0);
      cmd[1] = 0;   // result
      return;
    }
    case 0x080D0144: {  // ControlArchive (docs/reference/FS_ControlArchive - 3dbrew.html)
      // Words: 1-2 the u64 archive handle, 3 action, 4 input size, 5 output size,
      // 6 "(inputSize << 4) | 0xA", 7 input, 8 "(outputSize << 4) | 0xC", 9 output. Answered:
      // what the game sends (ledger A82) - action 0 "Commits save data changes", input and
      // output "None". The game still passes one byte each, two bytes of its stack it neither
      // sets nor reads (0x002FC070-0x002FC0B8): sizes 1, and neither buffer is touched. The
      // commit takes every change since the last one (commit() above). Reply: header, result.
      const uint64_t handle = cmd[1] | uint64_t(cmd[2]) << 32;
      if (!archive_open(handle))
        hle_stop("ControlArchive 0x%llx: not open", (unsigned long long)handle);
      if (cmd[3] != 0 || cmd[4] != 1 || cmd[5] != 1 || cmd[6] != 0x1A || cmd[8] != 0x1C)
        hle_stop("ControlArchive action %u input 0x%x output 0x%x", unsigned(cmd[3]),
                 unsigned(cmd[4]), unsigned(cmd[5]));
      commit();
      cmd[0] = ipc_header(0x80D, 1, 0);
      cmd[1] = 0;   // result
      return;
    }
    case 0x080201C2: {  // OpenFile (docs/reference/FS_OpenFile - 3dbrew.html)
      // Words: 1 transaction, 2-3 the u64 archive handle, 4/5 path type/size (with the
      // terminator), 6 open flags, 7 attributes, 8 "(Size << 14) | 2", 9 the path. Answered:
      // what the game sends (ledgers A74, A82) - a UTF16 path (Filesystem services: PathType)
      // of one name in the archive's root, attributes 0, open flags (OpenFlags: bit 0 Read,
      // 1 Write, 2 Create) either 1 Read, or 6 Write|Create: the file is made, empty, when it
      // does not exist.
      const uint64_t archive = cmd[2] | uint64_t(cmd[3]) << 32;
      if (!archive_open(archive))
        hle_stop("OpenFile archive 0x%llx: not open", (unsigned long long)archive);
      const uint32_t flags = cmd[6];
      if ((flags != 1 && flags != 6) || cmd[7] != 0)
        hle_stop("OpenFile open flags 0x%x attributes 0x%x", unsigned(flags), unsigned(cmd[7]));
      char name[0x100];
      save_path_name("OpenFile", cmd[4], cmd[5], cmd[8], cmd[9], name);
      hid_input_open_seen(name);   // an "@ open" anchor of --input-script
      char path[4400];
      view_path(path, sizeof path, name);
      // Never through a link, and never waiting for a writer of a FIFO: either is the host's,
      // not the game's, and stops below.
      const int mode = flags == 1 ? O_RDONLY : O_WRONLY | O_CREAT;
      struct stat64 st;
      if (flags != 1 && lstat64(path, &st) != 0) {   // the open makes the file
        before_change();
        view_path(path, sizeof path, name);
      }
      const int fd = open(path, mode | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0644);
      if (flags != 1) kill_point("open for writing");
      if (fd < 0) {
        if (errno != ENOENT) hle_stop("OpenFile: cannot open %s", path);
        // No such file: 0xC8804478, "Object doesn't exist / failed to open object(file)"
        // (docs/reference/Filesystem services PXI - 3dbrew.html, Errors; ledger A74).
        cmd[0] = ipc_header(0x802, 1, 0);
        cmd[1] = 0xC8804478;
        return;
      }
      if (fstat64(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        hle_stop("OpenFile: %s is not a file", path);
      }
      // Its name, "/" and the name, for a savestate: a load reopens the file by it (KObject::p,
      // freed by Close).
      char* kept = strdup(name);
      if (kept == nullptr) hle_stop("OpenFile: out of memory");
      KObject* file = object_new(ObjKind::session);
      file->a = kServiceFsFile;
      file->b = flags << 1;         // its open flags; bit 0 is set by Close
      file->c = uint32_t(fd) + 1;   // a save file; 0 is the RomFS image
      file->p = kept;
      // Reply (the page, Response): header, result, the moved-handle descriptor, the handle.
      cmd[0] = ipc_header(0x802, 1, 2);
      cmd[1] = 0;   // result
      cmd[2] = 0x10;
      cmd[3] = handle_open(file);
      return;
    }
    case 0x08040142: {  // DeleteFile (docs/reference/FS_DeleteFile - 3dbrew.html)
      // Words: 1 transaction, 2-3 the u64 archive handle, 4/5 path type/size, 6 "(Size << 14)
      // | 2", 7 the path; reply header and result. Answered: a file of the open SaveData
      // archive, by the path form OpenFile takes. The page names no errors and no game call
      // site settles one, so a file that does not exist, one that is still open as a file
      // session, or anything but a regular file stops; the host file is unlinked (D11).
      const uint64_t archive = cmd[2] | uint64_t(cmd[3]) << 32;
      if (!archive_open(archive))
        hle_stop("DeleteFile archive 0x%llx: not open", (unsigned long long)archive);
      char name[0x100];
      save_path_name("DeleteFile", cmd[4], cmd[5], cmd[6], cmd[7], name);
      for (const KObject* o = objects_first(); o != nullptr; o = o->live_next)
        if (o->kind == ObjKind::session && o->a == kServiceFsFile && o->c != 0 && (o->b & 1) == 0 &&
            strcmp(static_cast<const char*>(o->p), name) == 0)
          hle_stop("DeleteFile %s: still open as a file", name);
      char path[4400];
      view_path(path, sizeof path, name);
      struct stat64 st;
      if (lstat64(path, &st) != 0) {
        if (errno == ENOENT) hle_stop("DeleteFile %s: no such file", name);
        hle_stop("DeleteFile: cannot stat %s", path);
      }
      if (!S_ISREG(st.st_mode)) hle_stop("DeleteFile: %s is not a file", path);
      before_change();
      view_path(path, sizeof path, name);
      if (unlink(path) != 0) hle_stop("DeleteFile: cannot unlink %s", path);
      kill_point("delete");
      cmd[0] = ipc_header(0x804, 1, 0);
      cmd[1] = 0;   // result
      return;
    }
    default:
      hle_stop("service fs:USER command 0x%08x", unsigned(cmd[0]));
  }
}

// A file session: from OpenFileDirectly the RomFS level-3 image (KObject::c 0), from OpenFile a
// save file (KObject::c its host descriptor + 1). KObject::b: bit 0 is set once the game has
// sent Close (the handle itself goes with CloseHandle), bits 1-3 are the open flags. Read needs
// flag Read, SetSize and Write need flag Write; without it they stop (no saved page gives the
// result a console answers).
void fs_file_request(KObject* file, uint32_t* cmd) {
  fs_save_check();
  if ((file->b & 1) != 0) hle_stop("file command 0x%08x after Close", unsigned(cmd[0]));
  const uint32_t flags = file->b >> 1;
  const bool write = cmd[0] == 0x08030102 || cmd[0] == 0x08050080;
  if ((cmd[0] == 0x080200C2 && (flags & 1) == 0) || (write && (flags & 2) == 0))
    hle_stop("file command 0x%08x on a file opened with flags 0x%x", unsigned(cmd[0]),
             unsigned(flags));
  switch (cmd[0]) {
    case 0x080200C2: {  // Read (docs/reference/FSFile_Read - 3dbrew.html)
      // Words 1-2 the u64 file offset, 3 the size, 4 "(Size << 4) | 0xC" (a buffer mapping
      // the server writes, IPC, Buffer Mapping Translation), 5 the buffer.
      const uint64_t offset = cmd[1] | uint64_t(cmd[2]) << 32;
      const uint32_t size = cmd[3];
      if (size > 0x0FFFFFFF || cmd[4] != ((size << 4) | 0xC))
        hle_stop("FSFile Read descriptor 0x%08x for 0x%x bytes", unsigned(cmd[4]), unsigned(size));
      int fd = g_romfs_fd;
      uint64_t base = g_romfs_offset, total = g_romfs_size;
      struct stat64 st;
      if (file->c != 0) {   // a save file: all of it, as large as it is now
        fd = int(file->c - 1);
        base = 0;
        if (fstat64(fd, &st) != 0) hle_stop("FSFile Read: the save file cannot be read");
        total = uint64_t(st.st_size);
      }
      // How the server answers a read past the end is not on a saved page: that stops.
      if (offset > total || size > total - offset)
        hle_stop("FSFile Read 0x%x bytes at 0x%llx beyond the %s (0x%llx bytes)", unsigned(size),
                 (unsigned long long)offset, file->c != 0 ? "save file" : "RomFS image",
                 (unsigned long long)total);
      if (!guest_range_ok(cmd[5], size))
        hle_stop("FSFile Read into 0x%08x, 0x%x bytes: not guest memory", unsigned(cmd[5]),
                 unsigned(size));
      // pread into a read-only page fails (EFAULT) and would stop as "gave no data".
      if (!guest_range_writable(cmd[5], size))
        hle_stop("FSFile Read into 0x%08x, 0x%x bytes: read-only memory", unsigned(cmd[5]),
                 unsigned(size));
      char* to = reinterpret_cast<char*>(cmd[5]);
      // --capture's write tracking: the kernel writes the bytes, so no fault marks them (A217).
      capture_will_write(cmd[5], size);
      for (uint32_t done = 0; done < size;) {
        const ssize_t n = pread64(fd, to + done, size - done, off64_t(base + offset + done));
        if (n <= 0)
          hle_stop("FSFile Read: the %s gave no data at 0x%llx",
                   file->c != 0 ? "save file" : "RomFS file", (unsigned long long)(offset + done));
        done += uint32_t(n);
      }
      if (file->c == 0) hid_input_romfs_read_seen(offset, size);   // an "@ romfs" anchor
      // Reply (the page, Response): header, result, "Total read data".
      cmd[0] = ipc_header(0x802, 2, 0);
      cmd[1] = 0;   // result
      cmd[2] = size;
      return;
    }
    case 0x08050080: {  // SetSize (docs/reference/FSFile_SetSize - 3dbrew.html)
      // Words 1-2 the u64 new size; reply header and result. Only a save file (a RomFS file is
      // opened Read only); bytes it adds read as zeros (ftruncate).
      const uint64_t size = cmd[1] | uint64_t(cmd[2]) << 32;
      if (size > kSaveFileMax)
        hle_stop("FSFile SetSize 0x%llx: above 0x%llx", (unsigned long long)size,
                 (unsigned long long)kSaveFileMax);
      before_change();
      if (ftruncate64(int(file->c - 1), off64_t(size)) != 0)
        hle_stop("FSFile SetSize: the save file cannot be resized");
      kill_point("set size");
      cmd[0] = ipc_header(0x805, 1, 0);
      cmd[1] = 0;   // result
      return;
    }
    case 0x08030102: {  // Write (docs/reference/FSFile_Write - 3dbrew.html)
      // Words 1-2 the u64 file offset, 3 the size, 4 WriteOption, 5 "(Size << 4) | 0xA" (a
      // buffer mapping the server reads, IPC), 6 the data. Answered: what the game sends (ledger
      // A82) - WriteOption 0x101, "Flush" and "Update Time Stamp" (Filesystem services,
      // WriteOption): the host write is made at once, and the host sets the time. A write that
      // does not lie inside the file as large as it is now stops: the game sets the size first,
      // and how the server answers one past the end is not on a saved page.
      const uint64_t offset = cmd[1] | uint64_t(cmd[2]) << 32;
      const uint32_t size = cmd[3];
      const int fd = int(file->c - 1);
      if (size > 0x0FFFFFFF || cmd[5] != ((size << 4) | 0xA))
        hle_stop("FSFile Write descriptor 0x%08x for 0x%x bytes", unsigned(cmd[5]), unsigned(size));
      if (cmd[4] != 0x101) hle_stop("FSFile Write option 0x%x", unsigned(cmd[4]));
      struct stat64 st;
      if (fstat64(fd, &st) != 0) hle_stop("FSFile Write: the save file cannot be read");
      const uint64_t total = uint64_t(st.st_size);
      if (offset > total || size > total - offset)
        hle_stop("FSFile Write 0x%x bytes at 0x%llx beyond the save file (0x%llx bytes)",
                 unsigned(size), (unsigned long long)offset, (unsigned long long)total);
      if (!guest_range_ok(cmd[6], size))
        hle_stop("FSFile Write from 0x%08x, 0x%x bytes: not guest memory", unsigned(cmd[6]),
                 unsigned(size));
      const char* from = reinterpret_cast<const char*>(cmd[6]);
      before_change();
      for (uint32_t done = 0; done < size;) {
        const ssize_t n = pwrite64(fd, from + done, size - done, off64_t(offset + done));
        if (n <= 0)
          hle_stop("FSFile Write: the save file took no data at 0x%llx",
                   (unsigned long long)(offset + done));
        done += uint32_t(n);
      }
      kill_point("write");
      // Reply (the page, Response): header, result, "Total written data".
      cmd[0] = ipc_header(0x803, 2, 0);
      cmd[1] = 0;   // result
      cmd[2] = size;
      return;
    }
    case 0x08080000:  // Close (docs/reference/FSFile_Close - 3dbrew.html): header and result
      file->b |= 1;
      if (file->c != 0) close(int(file->c - 1));   // a save file's host descriptor
      free(file->p);
      file->p = nullptr;
      cmd[0] = ipc_header(0x808, 1, 0);
      cmd[1] = 0;   // result
      return;
    default:
      hle_stop("service fs:USER file command 0x%08x", unsigned(cmd[0]));
  }
}

// --- savestates (state.h, docs/savestate.md) -------------------------------------------------
// Stored: the open archives and the next archive handle; each open save file's name (its session
// is an OBJECT record: flags in b; its host descriptor is not stored). The save files themselves
// are copied into the state (<dir>/savedata/, state.cpp), and a load copies them into its own
// --save-dir, which must not hold any yet, and reopens every open save file by its name with its
// flags. The RomFS image is the loading run's own --romfs.
namespace {
// A name OpenFile admits (its loop above): "/" and 1 to 254 letters, digits, '_', '-' and '.'
// (not first).
bool name_ok(const char* name, size_t max) {
  const size_t n = strnlen(name, max);
  if (n < 2 || n >= max || n > 255 || name[0] != '/') return false;
  for (size_t i = 1; i < n; ++i) {
    const char c = name[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
          c == '-' || (c == '.' && i > 1)))
      return false;
  }
  return true;
}
char g_fs_why[512];
}  // namespace

const char* fs_save_dir() { return g_save_dir; }

const char* fs_savedata_dir() {
  static char dir[4200];
  view_path(dir, sizeof dir, "");
  return dir;
}

bool fs_save_name_ok(const char* name) { return name_ok(name, 257); }

void fs_state_save(StateFs* s) {
  *s = StateFs{};
  for (uint32_t i = 0; i < 16; ++i) s->archives[i] = g_archives[i];
  s->archive_next = g_archive_next;
}

uint32_t fs_state_files(StateFsFile* out, uint32_t max) {
  uint32_t n = 0;
  for (const KObject* o = objects_first(); o != nullptr && n < max; o = o->live_next) {
    if (o->kind != ObjKind::session || o->a != kServiceFsFile || o->c == 0 || (o->b & 1) != 0) continue;
    StateFsFile& f = out[n++];
    f = StateFsFile{};
    f.object = o->index;
    snprintf(f.name, sizeof f.name, "%s", static_cast<const char*>(o->p));
  }
  return n;
}

const char* fs_state_check(const StateFs& s, const StateFsFile* files, uint32_t files_n,
                           const StateObject* objects, uint32_t n) {
  // Archive handles: OpenArchive hands out g_archive_next and counts up from 1, so every open
  // one is below the next, and none twice.
  bool ok = s.archive_next >= 1;
  for (uint32_t i = 0; ok && i < 16; ++i) {
    ok = s.archives[i] < s.archive_next;
    for (uint32_t j = 0; ok && j < i; ++j) ok = s.archives[i] == 0 || s.archives[i] != s.archives[j];
  }
  if (!ok) return "the fs:USER record is malformed";
  for (uint32_t k = 0; k < files_n; ++k) {
    const StateFsFile& f = files[k];
    const StateObject* o = f.object < n ? &objects[f.object] : nullptr;
    if (o == nullptr || o->kind != uint32_t(ObjKind::session) || o->a != kServiceFsFile || o->c == 0 ||
        (o->b & 1) != 0 || f.pad != 0 || !name_ok(f.name, sizeof f.name))
      return "an FSFILE record is malformed";
    for (uint32_t j = 0; j < k; ++j)
      if (files[j].object == f.object) return "an FSFILE record is malformed";
  }
  // Every file session as OpenFileDirectly (RomFS: c 0, Read) or OpenFile (c the descriptor + 1,
  // Read or Write|Create) makes it, bit 0 set by Close; an open save file has its FSFILE record.
  for (uint32_t i = 0; i < n; ++i) {
    const StateObject& o = objects[i];
    if (o.kind != uint32_t(ObjKind::session) || o.a != kServiceFsFile) continue;
    const uint32_t flags = o.b >> 1;
    bool named = false;
    for (uint32_t k = 0; k < files_n; ++k) named |= files[k].object == i;
    snprintf(g_fs_why, sizeof g_fs_why, "object %u is an fs:USER file no OpenFile could have left", unsigned(i));
    if ((flags != 1 && flags != 6) || (o.c == 0 && flags != 1) || (o.c != 0 && (o.b & 1) == 0 && !named))
      return g_fs_why;
    if (o.c == 0 && (o.b & 1) == 0 && !fs_romfs_given()) return "the state has the RomFS open: give --romfs";
  }
  return nullptr;
}

const char* fs_state_load(const StateFs& s, const StateFsFile* files, const uint64_t* sizes,
                          uint32_t files_n, KObject* const* objects, uint32_t n) {
  for (uint32_t i = 0; i < 16; ++i) g_archives[i] = s.archives[i];
  g_archive_next = s.archive_next;
  // A closed save file keeps a c that is not 0 (it was a save file) and no descriptor.
  for (uint32_t i = 0; i < n; ++i) {
    KObject* o = objects[i];
    if (o->kind == ObjKind::session && o->a == kServiceFsFile && o->c != 0) o->c = 0xFFFFFFFFu;
  }
  for (uint32_t k = 0; k < files_n; ++k) {
    KObject* o = objects[files[k].object];
    char path[4400];
    view_path(path, sizeof path, files[k].name);
    const int mode = (o->b >> 1) == 1 ? O_RDONLY : O_WRONLY;
    const int fd = open(path, mode | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat64 st;
    if (fd < 0 || fstat64(fd, &st) != 0 || !S_ISREG(st.st_mode) || uint64_t(st.st_size) < sizes[k]) {
      if (fd >= 0) close(fd);
      snprintf(g_fs_why, sizeof g_fs_why, "cannot reopen the save file %s", path);
      return g_fs_why;
    }
    o->c = uint32_t(fd) + 1;
    o->p = strdup(files[k].name);
    if (o->p == nullptr) return "out of memory";
  }
  return nullptr;
}
