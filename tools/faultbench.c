// Round 164 (ROADMAP item 107, lever 2): what one write fault of the guest's write tracking costs
// on this CPU, without simpleperf. The same path as runtime/hle/capture.cpp: a SIGSEGV handler on
// a signal stack (SA_SIGINFO | SA_ONSTACK) that makes the faulting page writable with mprotect and
// returns (sigreturn), and the re-guard with mprotect(PROT_READ) over a page or a run of pages.
// Run it on the device by tools/faultbench.sh; on the host it runs as well (numbers differ).
//
// Usage: faultbench [pages] [repeats]       (default 2048 pages, 7 repeats; medians are printed)
// Lines: "faultbench: <name> <us>" - microseconds per fault / per call / per page compare.
//   fault_seq      one write fault on each page of a run, in address order (handler: one mprotect)
//   fault_stride2  the same on every second page (the guarded neighbours keep the VMAs apart)
//   guard_1        one mprotect(PROT_READ) over one page (the re-guard of a lone page), seq order
//   guard_stride2  the same on every second page
//   guard_run8     one mprotect over a run of 8 pages (us per call; per page = call / 8)
//   guard_run64    one mprotect over a run of 64 pages
//   memcmp_warm    memcmp of two equal 4 KiB pages that were just read (cache warm)
//   memcmp_cold    memcmp of two equal 4 KiB pages out of 32 MiB of data (cache cold)
// A fault's total on the device is fault_* + the re-guard of that page (guard_*), as the guest
// pays it: the fault now, the guard at the next compare.
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

enum { kPage = 4096 };
static volatile uint8_t* g_base;
static volatile uint32_t g_faults;
// A static bionic executable on ARM wants a TLS segment aligned to 32; this makes it one.
static __thread char g_tls_pad[1] __attribute__((aligned(32), used));

static uint64_t now_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

static void on_segv(int sig, siginfo_t* info, void* ctx) {
  (void)sig; (void)ctx;
  const int saved = errno;
  uintptr_t page = (uintptr_t)info->si_addr & ~(uintptr_t)(kPage - 1);
  if (mprotect((void*)page, kPage, PROT_READ | PROT_WRITE) != 0) _exit(2);
  g_faults = g_faults + 1;
  errno = saved;
}

static int cmp_u64(const void* a, const void* b) {
  const double x = *(const double*)a, y = *(const double*)b;
  return x < y ? -1 : x > y;
}
static double median(double* v, int n) {
  qsort(v, (size_t)n, sizeof *v, cmp_u64);
  return v[n / 2];
}

static void guard_all(uint32_t pages) {
  if (mprotect((void*)g_base, (size_t)pages * kPage, PROT_READ) != 0) { perror("mprotect"); exit(2); }
}

// one write per page at stride `step`, timed; the pages are guarded first (untimed)
static double faults(uint32_t pages, uint32_t step) {
  guard_all(pages);
  const uint32_t before = g_faults;
  uint32_t n = 0;
  const uint64_t t0 = now_ns();
  for (uint32_t i = 0; i < pages; i += step, ++n) g_base[(size_t)i * kPage] = 1;
  const uint64_t t1 = now_ns();
  if (g_faults - before != n) { fprintf(stderr, "faultbench: %u faults, want %u\n", g_faults - before, n); exit(2); }
  return (double)(t1 - t0) / 1e3 / n;
}

// re-guard: pages made writable first (untimed), then one mprotect(PROT_READ) per run
static double guards(uint32_t pages, uint32_t step, uint32_t run) {
  if (mprotect((void*)g_base, (size_t)pages * kPage, PROT_READ | PROT_WRITE) != 0) { perror("mprotect"); exit(2); }
  uint32_t n = 0;
  const uint64_t t0 = now_ns();
  for (uint32_t i = 0; i + run <= pages; i += step, ++n)
    if (mprotect((void*)(g_base + (size_t)i * kPage), (size_t)run * kPage, PROT_READ) != 0) { perror("mprotect"); exit(2); }
  const uint64_t t1 = now_ns();
  return (double)(t1 - t0) / 1e3 / n;
}

static int (*volatile g_memcmp)(const void*, const void*, size_t) = memcmp;
static volatile int g_sink;

static double compares(const uint8_t* a, const uint8_t* b, uint32_t pages, uint32_t span) {
  const uint64_t t0 = now_ns();
  for (uint32_t i = 0; i < pages; ++i) {
    const size_t off = (size_t)(i % span) * kPage;
    g_sink += g_memcmp(a + off, b + off, kPage);
  }
  return (double)(now_ns() - t0) / 1e3 / pages;
}

int main(int argc, char** argv) {
  g_tls_pad[0] = 1;
  const uint32_t pages = argc > 1 ? (uint32_t)atoi(argv[1]) : 2048;
  const int reps = argc > 2 ? atoi(argv[2]) : 7;
  if (pages < 128 || reps < 1 || reps > 64) { fprintf(stderr, "usage: faultbench [pages>=128] [repeats 1..64]\n"); return 2; }
  static char altstack[64 * 1024];
  stack_t ss = {.ss_sp = altstack, .ss_size = sizeof altstack, .ss_flags = 0};
  if (sigaltstack(&ss, NULL) != 0) { perror("sigaltstack"); return 2; }
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_sigaction = on_segv;
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigemptyset(&sa.sa_mask);
  if (sigaction(SIGSEGV, &sa, NULL) != 0) { perror("sigaction"); return 2; }
  g_base = mmap(NULL, (size_t)pages * kPage, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (g_base == MAP_FAILED) { perror("mmap"); return 2; }
  memset((void*)g_base, 0x5A, (size_t)pages * kPage);   // populated, as the heap is

  double fs[64], f2[64], g1[64], g2[64], g8[64], g64[64], mw[64], mc[64];
  const uint32_t cold_pages = 8192;                     // 32 MiB per buffer
  uint8_t* ca = malloc((size_t)cold_pages * kPage);
  uint8_t* cb = malloc((size_t)cold_pages * kPage);
  if (!ca || !cb) { perror("malloc"); return 2; }
  memset(ca, 0x33, (size_t)cold_pages * kPage);
  memset(cb, 0x33, (size_t)cold_pages * kPage);
  for (int r = 0; r < reps; ++r) {
    fs[r] = faults(pages, 1);
    f2[r] = faults(pages, 2);
    g1[r] = guards(pages, 1, 1);
    g2[r] = guards(pages, 2, 1);
    g8[r] = guards(pages, 8, 8);
    g64[r] = guards(pages, 64, 64);
    mw[r] = compares(ca, cb, 20000, 1);
    mc[r] = compares(ca, cb, cold_pages, cold_pages);
  }
  printf("faultbench: pages %u repeats %d (median)\n", pages, reps);
  printf("faultbench: fault_seq %.2f\n", median(fs, reps));
  printf("faultbench: fault_stride2 %.2f\n", median(f2, reps));
  printf("faultbench: guard_1 %.2f\n", median(g1, reps));
  printf("faultbench: guard_stride2 %.2f\n", median(g2, reps));
  printf("faultbench: guard_run8 %.2f (per call)\n", median(g8, reps));
  printf("faultbench: guard_run64 %.2f (per call)\n", median(g64, reps));
  printf("faultbench: memcmp_warm %.2f\n", median(mw, reps));
  printf("faultbench: memcmp_cold %.2f\n", median(mc, reps));
  return g_sink == 12345;   // keeps the compares alive
}
