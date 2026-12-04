// frames: 11400
#include "hid_test.h"
#include "vblank_test.h"

// Round 210 (ROADMAP item 128, D42): the gyroscope ring as the game reads it (spike S26,
// docs/spikes/S26-gyro-reader.md sections 2, 3, 7). With EnableGyroscopeLow before frame 1 and
// the turns of f_hid_gyro_ring.input, a reader woken by the gyroscope event at every VBlank pair
// takes the two new entries and checks, at every pair f:
//  - the index (+0x10) is 2f-1 mod 32; when entry 0 was written, +8 holds the +0 tick before it
//    and +0 a larger one; the second entry is 0 on every word;
//  - every value is 0 or 5..2000 in size (the game's band and dead zone, the cap);
//  - the sum S of each word's values, in 0.01 degree, against the script's turns T so far (in
//    2^-16 degree, mapped as word 0 = pitch, word 1 = yaw, word 2 = -roll): the carry
//    T * 100 - S * 2^16 is below 5 steps (5 * 2^16), outside the saturation phase and its drain.
// Phases: odd turns on all three axes for 10000 frames; exactly 90 degrees of yaw in 60 frames
// (98304 a frame), whose values must sum to 9000 steps exactly; 1 degree a second of pitch
// (1092 a frame) for 600 frames, which arrives in pulses of at least 5 steps; 45.8 degrees a
// frame on two axes for 10 frames, written as 2000 a pair and drained after; then rest.
#define PHASE1_END 10000u
#define PHASE2_END 10060u
#define PHASE3_END 10660u
#define PHASE4_END 10670u

static uint32_t gyro_event, gyro_done;
static uint64_t gyro_stack[512];
static volatile uint32_t frames_seen;
static int64_t sum[3], total[3];
static int64_t yaw_at_phase1_end;
static uint32_t saw_cap, saw_slow;

static void turn_of(uint32_t f, int64_t t[3]) {    // the script's turn at pair f, by ring word
  int64_t yaw = 0, pitch = 0, roll = 0;
  if (f <= PHASE1_END) yaw = 12345, pitch = -6789, roll = 101;
  else if (f <= PHASE2_END) yaw = 98304;
  else if (f <= PHASE3_END) pitch = 1092;
  else if (f <= PHASE4_END) yaw = 3000000, pitch = -3000000;
  t[0] = pitch, t[1] = yaw, t[2] = -roll;
}

static int64_t abs64(int64_t v) { return v < 0 ? -v : v; }

static void reader(uint32_t arg) {
  (void)arg;
  const volatile uint8_t* g = (const volatile uint8_t*)0x10002000u + 0x158;
  uint32_t tick_lo = 0, tick_hi = 0;
  for (uint32_t f = 1;; ++f) {
    vb_wait(gyro_event);
    const uint32_t index = *(const volatile uint32_t*)(g + 0x10);
    CHECK(index == (2 * f - 1) % 32);
    const uint32_t first = (2 * f - 2) % 32;
    const uint32_t lo = *(const volatile uint32_t*)g, hi = *(const volatile uint32_t*)(g + 4);
    if (first == 0) {
      CHECK(*(const volatile uint32_t*)(g + 8) == tick_lo && *(const volatile uint32_t*)(g + 12) == tick_hi);
      CHECK(hi > tick_hi || (hi == tick_hi && lo > tick_lo));
      tick_lo = lo, tick_hi = hi;
    } else {
      CHECK(lo == tick_lo && hi == tick_hi);
    }
    const volatile int16_t* e0 = (const volatile int16_t*)(g + 0x20 + 6 * first);
    const volatile int16_t* e1 = (const volatile int16_t*)(g + 0x20 + 6 * index);
    int64_t t[3];
    turn_of(f, t);
    for (int k = 0; k < 3; ++k) {
      const int32_t v = e0[k];
      CHECK(e1[k] == 0);
      CHECK(v == 0 || (v >= 5 && v <= 2000) || (v <= -5 && v >= -2000));
      if (v == 2000 || v == -2000) saw_cap = saw_cap + 1;
      if (k == 0 && f > PHASE2_END && f <= PHASE3_END && v != 0) saw_slow = saw_slow + 1;
      sum[k] += v;
      total[k] += t[k];
      const int64_t carry = total[k] * 100 - sum[k] * 65536;
      if (f <= PHASE4_END - 10 || f > PHASE4_END + 40) CHECK(abs64(carry) < 5 * 65536);
    }
    if (f == PHASE1_END) yaw_at_phase1_end = sum[1];
    if (f == PHASE2_END) CHECK(sum[1] - yaw_at_phase1_end == 9000);   // 90 degrees exactly
    frames_seen = f;
    struct Regs s = {{gyro_done, 0, 0, 0, 0, 0}};
    svc_call(0x18, &s);
  }
}

void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  const uint32_t hid = hid_session();
  CHECK(hid_ipc_handles(hid) == 0);
  gyro_event = t_cmd()[7];
  CHECK(hid_map(t_cmd()[3], 1) == 0);
  gyro_done = gsp_new_event();
  t_cmd()[0] = 0x00130000u;                           // EnableGyroscopeLow, before frame 1
  CHECK(hid_send(hid) == 0);
  struct Regs t = {{0x18, (uint32_t)reader, 0, (uint32_t)(gyro_stack + 512), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &t);
  CHECK(t.r[0] == 0);
  for (;;) {
    CHECK(vb_wait(gyro_done) == 0);
    if (frames_seen == PHASE4_END + 700) break;
  }
  CHECK(saw_cap >= 20);                               // two words at 2000 for 10 pairs at least
  CHECK(saw_slow >= 50 && saw_slow <= 200);           // 1.67 steps a frame, pulses of 5 to 6
  // At rest at the end: the whole of every turn, but under 5 steps per word, has arrived.
  for (int k = 0; k < 3; ++k) CHECK(abs64(total[k] * 100 - sum[k] * 65536) < 5 * 65536);
  PASS("hid_gyro_ring");
  for (;;) vb_wait(vb_done);
}
