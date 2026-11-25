// The whole test framework for programs that run inside the guest loader.
//
// A test is one file, tests/guest/t_<name>.c, that defines test_main(). It makes real 3DS
// service calls with svc_call(), checks what came back with CHECK(), and ends with
// PASS("<name>"). tests/run.sh builds and runs every t_*.c and requires the line
// "debug: PASS <name>" and exit code 0. Nothing else has to be edited to add a test.
//
// Two more kinds of file use the same header:
//   s_<name>.c   must be STOPPED by the loader (exit 3, a "guest: STOP" line) before it
//                reaches a PASS - for requests that have no implementation on purpose
//   x_<name>.c   must print FAIL - it proves that a check is able to fail
//   c_<name>.c   must be killed by the host (SIGSEGV, exit 139) after it prints a line (with
//                --input-script c_<name>.input if that file exists) - it
//                writes memory the game may only read
//   f_<name>.c   first line "// frames: <n>"; runs with --frames <n> (and --input-script
//                f_<name>.input if that file exists) and never ends by itself:
//                it must print PASS <name> and then be ended by "guest: END after <n> frames"
//                (exit 4), with no FAIL and no STOP
//
//   #include "guest_test.h"
//   void test_main(void) {
//     struct Regs a = {{0}};
//     svc_call(0x21, &a);            // CreateAddressArbiter
//     CHECK(a.r[0] == 0);            // result code: success
//     CHECK(a.r[1] != 0);            // the handle
//     PASS("arbiter");
//   }
//
// Limits: no C library (no printf, no malloc), no division or modulo (no runtime support for
// them), no floating point. Registers in and out are listed per call in docs/hle-services.md.
#ifndef TESTS_GUEST_GUEST_TEST_H
#define TESTS_GUEST_GUEST_TEST_H

#include <stdint.h>

struct Regs {
  uint32_t r[6];  // r0..r5, before the call and after it
};
void svc_call(uint32_t number, struct Regs* io);  // rt.s
void test_main(void);

static inline uint32_t t_strlen(const char* s) {
  uint32_t n = 0;
  while (s[n]) ++n;
  return n;
}
static inline void t_print(const char* s) {  // svc 0x3D OutputDebugString
  struct Regs a = {{(uint32_t)s, t_strlen(s), 0, 0, 0, 0}};
  svc_call(0x3D, &a);
}
static inline void t_exit(void) {  // svc 0x03 ExitProcess
  struct Regs a = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x03, &a);
}

// The calling thread's thread-local block, and the service-request buffer inside it: 64
// words at +0x80, where a request is written before svc 0x32 and the reply is read after.
static inline uint32_t* t_tls(void) {
  uint32_t tls;
  __asm__ volatile("mrc p15, 0, %0, c13, c0, 3" : "=r"(tls));
  return (uint32_t*)tls;
}
static inline uint32_t* t_cmd(void) { return t_tls() + 0x80 / 4; }

#define T_STR2(x) #x
#define T_STR(x) T_STR2(x)
// A failed check prints where it failed and ends the program. The process still exits 0:
// the verdict is the PASS line, and its absence.
#define CHECK(cond)                                                \
  do {                                                             \
    if (!(cond)) {                                                 \
      t_print("FAIL " __FILE__ ":" T_STR(__LINE__) " " #cond);     \
      t_exit();                                                    \
    }                                                              \
  } while (0)
#define PASS(name) t_print("PASS " name)

#endif  // TESTS_GUEST_GUEST_TEST_H
