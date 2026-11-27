// The boundary's input block (runtime/shared/boundary.h, "Input"; round 082, ledger A177/A178).
//   t_input <dir>
//     layout   the block's words are at 0x100-0x10f of the control page, the file size and the
//              frame slots are where layout version 1 had them;
//     tear     a writer process (attach(), as the guest maps the file, but writing as the app
//              does) writes 2,000,000 samples, each made from one counter c, while this process
//              reads; every sample read must be one c's whole sample, and c must never go back.
//              Reads that met the writer mid-write are allowed (they return false) and counted;
//     no wait  with input_seq held odd (a writer stopped mid-write), read_input returns false
//              after its bounded tries instead of waiting, and leaves the old sample alone.
//   t_input live <file> <pad> <touch_xy> <touch_down> -- <command...>
//     the app's side for a guest program: creates the boundary file, writes one input sample,
//     runs the command (the guest with --boundary <file>), reads and frees every frame it
//     publishes until it ends, and prints "t_input: command exit <n>"; exits 0 when it could do
//     that, 1 otherwise.
#include "boundary.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

using namespace boundary;

int g_fail = 0;

#define CHECK(c)                                                       \
  do {                                                                 \
    if (!(c)) {                                                        \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);               \
      g_fail = 1;                                                      \
    }                                                                  \
  } while (0)

// Sample c: the pad's twelve bits are c's low bits, touch_xy the rest of c, touch_down a hash of
// c. A sample whose words come from two counters fails consistent(); the file's first sample,
// all zero, is counter 0.
Input make(uint32_t c) {
  Input in;
  in.pad = c & kPadMask;
  in.touch_xy = c >> 12;
  in.touch_down = c * 2654435761u ^ 0x5A5A5A5Au;
  return in;
}
bool consistent(const Input& in, uint32_t* c) {
  *c = in.pad | in.touch_xy << 12;
  if (in.pad == 0 && in.touch_xy == 0 && in.touch_down == 0) return true;  // before the writer
  const Input want = make(*c);
  return in.pad == want.pad && in.touch_xy == want.touch_xy && in.touch_down == want.touch_down;
}

int tests(const char* dir) {
  // layout
  CHECK(offsetof(Control, input_seq) == 0x100 && offsetof(Control, input_pad) == 0x104);
  CHECK(offsetof(Control, input_touch_xy) == 0x108 && offsetof(Control, input_touch_down) == 0x10c);
  CHECK(offsetof(Control, input_seq) % 64 == 0 && offsetof(Control, input_seq) >= 0x084 + 60);
  CHECK(kLayoutVersion == 2 && sizeof(Control) == 0x1000 && kFileBytes == 0x1000 + 3 * (8u << 20));
  char path[4096];
  snprintf(path, sizeof path, "%s/input.bin", dir);
  Map m;
  const char* why = "";
  if (!create(path, 2000, &m, &why)) {
    printf("FAIL create: %s\n", why);
    return 1;
  }
  CHECK(slot(m, 0) == m.base + 0x1000 && slot(m, 1) == m.base + 0x1000 + (8u << 20));
  Input z;
  CHECK(read_input(*m.control, &z) && z.pad == 0 && z.touch_xy == 0 && z.touch_down == 0);

  // tear: the child writes, this process reads.
  constexpr uint32_t kSamples = 2000000;
  const pid_t child = fork();
  if (child == 0) {
    Map w;
    const char* wy;
    if (!attach(path, &w, &wy)) _exit(2);
    for (uint32_t c = 1; c <= kSamples; ++c) {
      write_input(*w.control, make(c));
      for (volatile uint32_t d = 0; d < 64; d = d + 1) {
      }  // a pause, so that reads also fall between writes, not only into them
    }
    _exit(0);
  }
  uint32_t last = 0, reads = 0, missed = 0, changes = 0, torn = 0, back = 0;
  for (;;) {
    int status;
    const bool ended = waitpid(child, &status, WNOHANG) == child;
    for (int i = 0; i < 1000; ++i) {
      Input in;
      ++reads;
      if (!read_input(*m.control, &in, 1)) {
        ++missed;
        continue;
      }
      uint32_t c;
      if (!consistent(in, &c)) ++torn;
      else if (c < last) ++back;
      else if (c != last) ++changes, last = c;
    }
    if (ended) {
      CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
      break;
    }
  }
  printf("tear: %u reads, %u met a write, %u changes seen, %u torn, %u went back, last %u\n",
         reads, missed, changes, torn, back, last);
  CHECK(torn == 0 && back == 0 && last == kSamples);
  CHECK(changes >= 1000);   // the reads overlapped the writes, many times

  // no wait: input_seq held odd.
  write_input(*m.control, make(77));
  Input keep = make(5);
  store(m.control->input_seq, load(m.control->input_seq) + 1);
  CHECK(!read_input(*m.control, &keep));
  CHECK(keep.pad == make(5).pad && keep.touch_xy == make(5).touch_xy);
  store(m.control->input_seq, load(m.control->input_seq) + 1);
  uint32_t c = 0;
  CHECK(read_input(*m.control, &keep) && consistent(keep, &c) && c == 77);
  unlink(path);
  if (g_fail) return 1;
  printf("PASS input\n");
  return 0;
}

int live(int argc, char** argv) {
  // live <file> <pad> <touch_xy> <touch_down> -- <command...>
  if (argc < 8 || strcmp(argv[6], "--") != 0) {
    printf("usage: t_input live <file> <pad> <touch_xy> <touch_down> -- <command...>\n");
    return 1;
  }
  Map m;
  const char* why = "";
  if (!create(argv[2], 2000, &m, &why)) {
    printf("FAIL create: %s\n", why);
    return 1;
  }
  Input in;
  in.pad = uint32_t(strtoul(argv[3], nullptr, 0));
  in.touch_xy = uint32_t(strtoul(argv[4], nullptr, 0));
  in.touch_down = uint32_t(strtoul(argv[5], nullptr, 0));
  write_input(*m.control, in);
  const pid_t child = fork();
  if (child == 0) {
    execvp(argv[7], argv + 7);
    _exit(127);
  }
  uint32_t k = 0;
  for (;;) {
    const uint8_t* record;
    uint32_t size;
    bool bad;
    const Next r = next(m, k, &record, &size, &bad, &why);
    if (r == Next::kFrame) {
      done(m, k++);
      continue;
    }
    if (r == Next::kStopped) {
      if (bad) printf("FAIL frame %u: %s\n", k, why);
      break;
    }
    int status;  // kTimeout: a guest that ended without a word (a STOP before its first frame)
    if (waitpid(child, &status, WNOHANG) == child) {
      printf("t_input: %u frames\nt_input: command exit %d\n", k,
             WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
      return 0;
    }
  }
  int status = 0;
  while (waitpid(child, &status, 0) < 0) {
  }
  printf("t_input: %u frames\nt_input: command exit %d\n", k,
         WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status));
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc >= 2 && strcmp(argv[1], "live") == 0) return live(argc, argv);
  if (argc != 2) {
    printf("usage: t_input <dir> | t_input live <file> <pad> <xy> <down> -- <cmd...>\n");
    return 1;
  }
  return tests(argv[1]);
}
