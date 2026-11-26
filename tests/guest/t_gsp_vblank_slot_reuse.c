#include "vblank_test.h"

// Review 096 N1 (card 064): the threads a VBlank woke are remembered by thread slot
// (g_vblank_woken). ExitThread frees the slot, so a thread created later that reuses it must not
// count as woken. A and B wait for a sticky relay event; one VBlank wakes both. A exits; B
// creates C, which takes A's slot, and waits for something else. C clears the relay and waits for
// it again. C was not woken by that VBlank, so when every thread waits again the next VBlank is
// raised and wakes C, which signals main. Without the fix the stale bit makes it a STOP ("the
// last VBlank ran only the threads it woke") although C ran and was not woken.
static uint64_t stk_a[256], stk_b[256], stk_c[256];
static uint32_t never;

static void new_thread(void (*fn)(uint32_t), uint64_t* stk) {
  struct Regs c = {{0x2F, (uint32_t)fn, 0, (uint32_t)(stk + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &c);
  CHECK(c.r[0] == 0);
}
static void thread_c(uint32_t arg) {
  (void)arg;
  struct Regs clr = {{vb_relay, 0, 0, 0, 0, 0}};
  svc_call(0x19, &clr);                               // ClearEvent
  vb_wait(vb_relay);                                  // needs the next VBlank
  struct Regs s = {{vb_done, 0, 0, 0, 0, 0}};
  svc_call(0x18, &s);                                 // SignalEvent
  vb_wait(never);
}
static void thread_b(uint32_t arg) {
  (void)arg;
  vb_wait(vb_relay);
  new_thread(thread_c, stk_c);                    // takes the slot A leaves
  vb_wait(never);
}
static void thread_a(uint32_t arg) {
  (void)arg;
  vb_wait(vb_relay);
  struct Regs x = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x09, &x);                                 // ExitThread
}
void test_main(void) {
  const uint32_t gsp = gsp_session();
  { struct Regs e = {{0, 1, 0, 0, 0, 0}}; svc_call(0x17, &e); vb_relay = e.r[1]; }   // sticky
  gsp_map(gsp_register(gsp, 1, 0, vb_relay));
  vb_done = gsp_new_event();
  never = gsp_new_event();
  new_thread(thread_a, stk_a);                    // slot 1, waits at once
  new_thread(thread_b, stk_b);                    // slot 2
  CHECK(vb_wait(vb_done) == 0);
  PASS("gsp_vblank_slot_reuse");
}
