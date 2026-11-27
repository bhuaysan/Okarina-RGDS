// The boundary between the 32-bit guest process and the 64-bit app (ROADMAP D17): one file in
// the app's private storage that both map MAP_SHARED, and the protocol both sides run on it.
// The layout is spike S11's "Proposed boundary layout" (docs/spikes/S11-frame-handover.md), the
// P3 part only: a control page and a ring of frame slots, each slot one frame in the --capture
// record format (docs/pica-capture.md, "Frame record"), so the app and pica-replay consume the
// same bytes and this header does not define a frame's content a second time.
//
// Compiled by the guest (NDK armv7a, 32-bit), the app's native library (NDK aarch64) and the
// host tools (x86-64): only fixed-width fields, every offset and size pinned by static_assert,
// so a difference between the three compilers stops the build. The file never holds a pointer.
//
// Two wake-up words, each written by one side only, each a non-private futex the other side
// waits on. futex(2) (docs/reference/futex(2) - Linux man-pages 6.13.txt): FUTEX_WAIT "tests
// that the value at the futex word ... still contains the expected value val, and if so, then
// sleeps"; without FUTEX_PRIVATE_FLAG the futex may be "shared with another process" (S11
// measured that the _PRIVATE form never wakes the other process). A wait therefore only avoids
// a lost wake-up if every event the waiter waits for changes the word it waits on. S11's sketch
// made the words the frame counters; then a change of run_state or app_request (review 117:
// "must wake the waiter, not wait for its 100 ms timeout") would change no futex word and a
// wake sent between the waiter's check and its FUTEX_WAIT would be lost. So here the futex words
// are event counters (guest_signal, app_signal), bumped after every change the other side waits
// for, and the frame counters (frame_seq, frame_done) are plain words beside them (round 078).
//
// Liveness. A waiter that times out counts it (guest_timeouts, app_timeouts; a test fails on
// any) and checks that the other side still exists. The app holds an exclusive flock(2) on the
// file for as long as it lives; the lock "is released ... when all such file descriptors have
// been closed" and "Locks created by flock() are preserved across an execve(2)" (docs/reference/
// flock(2) - Linux man-pages 6.13.txt), so the app opens the file O_CLOEXEC and the guest, which
// opens it itself, can take a shared lock only once the app has died: then the app is gone.
// The guest's end is what the app sees in run_state, and its exit code in exit_code.
//
// Input (round 082, ROADMAP item 68, owner's approval 2026-11-27 for this region only; layout
// version 2): the app's latest buttons and touch, one sample of three words at 0x100 of the
// control page, on cache lines of its own. One writer (the app's UI thread), one reader (the
// guest, once per frame); the file size and the frame slots do not move. See "Input" below.
// Round 096 (ROADMAP item 76, D21: the integrator's approval; layout version 3) adds two words
// to the sample, the circle pad (0x110) and the buttons pressed since the guest's last read
// (0x114), and one word the guest writes, the sequence number of the sample it read last
// (0x140, a cache line of its own): a press and release between two guest frames is then still
// seen for one frame ("The latch" below).
#ifndef RUNTIME_SHARED_BOUNDARY_H
#define RUNTIME_SHARED_BOUNDARY_H

#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

// A test's hook between next()'s load of run_state and its load of frame_seq
// (tests/boundary/t_boundary_order.cpp forces the guest's last publish and stop there); empty
// in every build of the guest, the app and the tools.
#ifndef BOUNDARY_BETWEEN_LOADS
#define BOUNDARY_BETWEEN_LOADS()
#endif

namespace boundary {

constexpr uint32_t kMagic = 0x4233544Fu;  // the bytes "OT3B" in file order (review 117's nit)
constexpr uint32_t kLayoutVersion = 3;  // 2: the input block (round 082); 3: stick, latch (096)
constexpr uint32_t kPage = 0x1000;
// The ring: one slot the guest writes, one the app renders, one ready (S11).
constexpr uint32_t kFrameSlots = 3;
// One slot holds the largest frame record measured so far with headroom: 7.2 MB, frame 2 of the
// real program (docs/pica-capture.md, "Size": the first heap comparison records everything the
// game put there), 373 KB at the 95th percentile, 42 KB at the median; S12 measured about
// 150 KB of lists per frame. 8 MiB takes the 7.2 MB frame with 16 % to spare. Copying it costs
// about 4 ms on each side at S11's measured 1.8 GB/s, once; the 95th percentile costs about
// 0.2 ms, under 1 % of a 33.3 ms frame, so no measured frame breaks the copy budget D17 names.
// A larger frame is refused by name (publish(), kTooBig), never cut.
constexpr uint32_t kFrameSlotBytes = 8u << 20;
constexpr uint32_t kSlotHeaderBytes = 0x40;
constexpr uint32_t kFileBytes = kPage + kFrameSlots * kFrameSlotBytes;
// Every wait ends after this many milliseconds unless the app sets another (wait_ms), S11's.
constexpr uint32_t kDefaultWaitMs = 100;

// run_state (guest) and app_request (app).
constexpr uint32_t kStarting = 0, kRunning = 1, kStopped = 2;
constexpr uint32_t kRun = 0, kStop = 1;

struct Control {              // offset 0, one page
  uint32_t magic;             // 0x000 app, before the guest starts
  uint32_t layout_version;    // 0x004 app
  uint32_t file_bytes;        // 0x008 app
  uint32_t frame_slots;       // 0x00c app
  uint32_t frame_slot_bytes;  // 0x010 app
  uint32_t run_state;         // 0x014 guest: kStarting, kRunning, kStopped
  int32_t exit_code;          // 0x018 guest, valid once kStopped
  uint32_t app_request;       // 0x01c app: kRun, kStop
  uint32_t wait_ms;           // 0x020 app: the timeout of every wait, both sides
  uint32_t guest_timeouts;    // 0x024 guest: waits that ended by their timeout
  uint32_t app_timeouts;      // 0x028 app: waits that ended by their timeout
  uint32_t frame_seq;         // 0x02c guest: frames published (frame k is in slot k % 3)
  uint32_t frame_done;        // 0x030 app: frames it has finished reading
  uint8_t pad0[0x040 - 0x034];
  uint32_t guest_signal;      // 0x040 guest; futex word the app waits on: +1 after each publish
                              //       and each change of run_state
  uint8_t pad1[0x080 - 0x044];
  uint32_t app_signal;        // 0x080 app; futex word the guest waits on: +1 after each change
                              //       of frame_done and of app_request
  uint8_t pad2[0x100 - 0x084];
  // 0x100 app: the input sample (struct Input below), read by the guest once per frame
  uint32_t input_seq;         // 0x100 even: the words below are one whole sample; odd: the app
                              //       is writing them (a sequence lock, see read_input)
  uint32_t input_pad;         // 0x104 PAD bits 0-11 as "PAD State" of docs/reference/HID Shared
                              //       Memory - 3dbrew.html (bit set = pressed); no other bit
  uint32_t input_touch_xy;    // 0x108 bottom-screen pixel: x (0-319) in bits 0-15, y (0-239) in
                              //       bits 16-31; 0 while not touched
  uint32_t input_touch_down;  // 0x10c 1 while the bottom screen is touched, else 0
  uint32_t input_cpad;        // 0x110 the circle pad: X (s16) in bits 0-15, Y (s16) in bits
                              //       16-31, each from -kCpadMax to kCpadMax, Y positive up
                              //       (round 096)
  uint32_t input_pressed;     // 0x114 PAD bits 0-11 held in any sample the app wrote since the
                              //       sample the guest acknowledged last (the latch, round 096)
  uint8_t pad3[0x140 - 0x118];
  uint32_t input_ack;         // 0x140 guest: the input_seq of the last sample it read (round 096)
  uint8_t pad4[0x1000 - 0x144];
};

struct SlotHeader {           // at the start of each slot
  uint32_t seq;               // 0x00 guest: the frame this slot holds (frame k: k)
  uint32_t bytes_used;        // 0x04 guest: the frame record's size, at kSlotHeaderBytes
  uint8_t pad[kSlotHeaderBytes - 0x08];
};

static_assert(offsetof(Control, magic) == 0x000 && offsetof(Control, layout_version) == 0x004);
static_assert(offsetof(Control, file_bytes) == 0x008 && offsetof(Control, frame_slots) == 0x00c);
static_assert(offsetof(Control, frame_slot_bytes) == 0x010 && offsetof(Control, run_state) == 0x014);
static_assert(offsetof(Control, exit_code) == 0x018 && offsetof(Control, app_request) == 0x01c);
static_assert(offsetof(Control, wait_ms) == 0x020 && offsetof(Control, guest_timeouts) == 0x024);
static_assert(offsetof(Control, app_timeouts) == 0x028 && offsetof(Control, frame_seq) == 0x02c);
static_assert(offsetof(Control, frame_done) == 0x030);
static_assert(offsetof(Control, guest_signal) == 0x040 && offsetof(Control, app_signal) == 0x080);
static_assert(offsetof(Control, input_seq) == 0x100 && offsetof(Control, input_pad) == 0x104);
static_assert(offsetof(Control, input_touch_xy) == 0x108 &&
              offsetof(Control, input_touch_down) == 0x10c);
static_assert(offsetof(Control, input_cpad) == 0x110 && offsetof(Control, input_pressed) == 0x114);
static_assert(offsetof(Control, input_ack) == 0x140);
static_assert(sizeof(Control) == kPage);
static_assert(offsetof(SlotHeader, seq) == 0 && offsetof(SlotHeader, bytes_used) == 4);
static_assert(sizeof(SlotHeader) == kSlotHeaderBytes);
static_assert(kFrameSlotBytes % kPage == 0 && kFileBytes % kPage == 0);
// The words are accessed with the compilers' __atomic builtins (GCC and Clang, all three
// builds; the NDK's C++ library has no std::atomic_ref): a futex word is a plain 32-bit word.
static_assert(__atomic_always_lock_free(sizeof(uint32_t), 0));

// --- the mapped file --------------------------------------------------------------------------
struct Map {
  Control* control = nullptr;
  uint8_t* base = nullptr;  // the whole file
  int fd = -1;
};

inline uint8_t* slot(const Map& m, uint32_t k) {
  return m.base + kPage + (k % kFrameSlots) * kFrameSlotBytes;
}

inline uint32_t load(const uint32_t& word) { return __atomic_load_n(&word, __ATOMIC_ACQUIRE); }
inline void store(uint32_t& word, uint32_t value) {
  __atomic_store_n(&word, value, __ATOMIC_RELEASE);
}

// futex(2): FUTEX_WAKE of every waiter; FUTEX_WAIT with a relative CLOCK_MONOTONIC timeout.
inline void wake(uint32_t& word) {
  syscall(SYS_futex, &word, FUTEX_WAKE, 0x7FFFFFFF, nullptr, nullptr, 0);
}
inline void signal(uint32_t& word) {
  __atomic_fetch_add(&word, 1, __ATOMIC_ACQ_REL);
  wake(word);
}
// Sleeps while `word` holds `seen`, at most `ms` milliseconds. False when the timeout ended it.
inline bool wait(uint32_t& word, uint32_t seen, uint32_t ms) {
  struct timespec t = {time_t(ms / 1000), long(ms % 1000) * 1000000L};
  for (;;) {
    if (syscall(SYS_futex, &word, FUTEX_WAIT, seen, &t, nullptr, 0) == 0) return true;
    if (errno == EAGAIN) return true;  // the word changed before the wait began
    if (errno == ETIMEDOUT) return false;
    if (errno != EINTR) return true;   // the caller re-checks every condition
  }
}

// --- input (round 082) ------------------------------------------------------------------------
// One sample: the buttons and the touch the app saw last.
struct Input {
  uint32_t pad = 0;         // PAD bits 0-11
  uint32_t touch_xy = 0;    // x | y << 16, 0 while not touched
  uint32_t touch_down = 0;  // 1 while touched
  uint32_t cpad = 0;        // the circle pad: X (s16) | Y (s16) << 16, 0 centred (round 096)
  uint32_t pressed = 0;     // the latch (round 096): set by write_sample(), not by its caller
};
constexpr uint32_t kPadMask = 0xFFFu;  // the twelve buttons of "PAD State", bits 0-11
constexpr uint32_t kTouchWidth = 320, kTouchHeight = 240;  // the 3DS bottom screen
// The circle pad's range: docs/reference/HID Shared Memory - 3dbrew.html, PAD entry +0xC, "The
// range for these fields is approximately: -0x9C (bottom/left) - 0x9C(top/right)" (ledger A200).
constexpr int32_t kCpadMax = 0x9C;
inline uint32_t cpad_word(int32_t x, int32_t y) { return (uint32_t(x) & 0xFFFFu) | uint32_t(y) << 16; }

// A sequence lock, so that a read never mixes two samples and the guest never waits for the app
// (a design decision of round 082). Its correctness rests on the fence rules of the C++ memory
// model ([atomics.fences]: a release fence before a relaxed store synchronises with an acquire
// fence after a relaxed load that reads it), which no page in docs/reference/ holds, and on the
// compilers emitting a DMB for those fences on armv7a and aarch64: ledger A178, measured by
// tests/boundary/t_input on the host and on the RG DS. The writer makes input_seq odd, issues a
// release fence, stores the words (relaxed atomics) and makes input_seq even again with a
// release store; the reader loads input_seq (acquire), the words (relaxed), issues an acquire
// fence and loads input_seq again: equal and even, the words are one sample. Every access is a
// 32-bit __atomic, as for the futex words above, so none is a data race. One writer only: two
// would need a lock between them; the app writes from its UI thread alone.
inline void write_input(Control& c, const Input& in) {
  const uint32_t s = __atomic_load_n(&c.input_seq, __ATOMIC_RELAXED);
  __atomic_store_n(&c.input_seq, s + 1, __ATOMIC_RELAXED);
  __atomic_thread_fence(__ATOMIC_RELEASE);
  __atomic_store_n(&c.input_pad, in.pad, __ATOMIC_RELAXED);
  __atomic_store_n(&c.input_touch_xy, in.touch_xy, __ATOMIC_RELAXED);
  __atomic_store_n(&c.input_touch_down, in.touch_down, __ATOMIC_RELAXED);
  __atomic_store_n(&c.input_cpad, in.cpad, __ATOMIC_RELAXED);
  __atomic_store_n(&c.input_pressed, in.pressed, __ATOMIC_RELAXED);
  __atomic_store_n(&c.input_seq, s + 2, __ATOMIC_RELEASE);
}

// Reads one whole sample into *out (and its input_seq into *seq when given). It tries `tries`
// times and never waits: false when every try met the writer in the middle of a write (the
// caller then keeps the sample it had).
inline bool read_input(const Control& c, Input* out, uint32_t tries = 64, uint32_t* seq = nullptr) {
  for (uint32_t i = 0; i < tries; ++i) {
    const uint32_t s0 = __atomic_load_n(&c.input_seq, __ATOMIC_ACQUIRE);
    Input in;
    in.pad = __atomic_load_n(&c.input_pad, __ATOMIC_RELAXED);
    in.touch_xy = __atomic_load_n(&c.input_touch_xy, __ATOMIC_RELAXED);
    in.touch_down = __atomic_load_n(&c.input_touch_down, __ATOMIC_RELAXED);
    in.cpad = __atomic_load_n(&c.input_cpad, __ATOMIC_RELAXED);
    in.pressed = __atomic_load_n(&c.input_pressed, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    const uint32_t s1 = __atomic_load_n(&c.input_seq, __ATOMIC_RELAXED);
    if (s0 == s1 && (s0 & 1) == 0) {
      *out = in;
      if (seq != nullptr) *seq = s0;
      return true;
    }
  }
  return false;
}

// --- the latch (round 096, ROADMAP item 76) ---------------------------------------------------
// The guest reads the block once per frame and the app writes it at every event, so a press and
// release between two reads left no trace (review 181: three 3-7 ms presses lost). Now each
// sample also carries `pressed`, the OR of the buttons of every sample the app wrote since the
// one the guest acknowledged last, and the guest takes `pad | pressed` for a sample it has not
// taken before and `pad` alone for one it has (take_input): a press shorter than a frame is held
// for exactly the next frame the guest reads, and a held button is unchanged. A design decision
// of round 096; the alternative of holding a release back in the app needs a timer and a second
// writer.
//
// Each word still has one writer: the sample's words the app (write_sample, its UI thread), the
// acknowledgement input_ack the guest (take_input, release store after its read). The app loads
// input_ack (acquire) before it writes a sample; equal to the input_seq of the app's own last
// sample, the guest has read that sample, which held every latched button, so the latch starts
// again from the new sample's buttons. A guest that reads the last sample just after the app
// loaded input_ack (not yet equal) makes the app keep the latch one sample longer: the button is
// then seen in one more frame, never in none. A failed read (every try met a write) takes and
// acknowledges nothing.
struct Latch {
  uint32_t pressed = 0;  // the buttons latched since the guest's last acknowledged sample
};

// The app: writes `in` (its pressed field is ignored) with the latch.
inline void write_sample(Control& c, Latch& l, Input in) {
  const uint32_t mine = __atomic_load_n(&c.input_seq, __ATOMIC_RELAXED);  // the app's own word
  if (__atomic_load_n(&c.input_ack, __ATOMIC_ACQUIRE) == mine) l.pressed = 0;
  l.pressed |= in.pad & kPadMask;
  in.pressed = l.pressed;
  write_input(c, in);
}

struct Reader {
  Input last;         // the last sample read (kept when a read fails)
  uint32_t seq = 1;   // its input_seq; odd: no sample taken yet (input_seq is even after a write)
  bool taken = false; // whether `last` has already given its latched buttons to a frame
};

// The guest, once per frame: reads the latest sample into r.last (the old one is kept when every
// try met a write) and returns the buttons of this frame: pad | pressed for a sample not taken
// before, pad for one already taken. Acknowledges the sample it read.
inline uint32_t take_input(Control& c, Reader& r) {
  uint32_t seq = 0;
  Input in;
  if (read_input(c, &in, 64, &seq)) {
    if (seq != r.seq) r.taken = false;
    r.last = in;
    r.seq = seq;
    __atomic_store_n(&c.input_ack, seq, __ATOMIC_RELEASE);
  }
  const uint32_t buttons = r.taken ? r.last.pad : r.last.pad | r.last.pressed;
  r.taken = true;
  return buttons;
}

// --- the app ----------------------------------------------------------------------------------
// Creates (or truncates) the file, maps it, writes the identity and the sizes, and takes the
// exclusive lock that tells the guest the app is alive. Before the guest is started.
inline bool create(const char* path, uint32_t wait_ms, Map* m, const char** why) {
  *why = "cannot create the boundary file";
  m->fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (m->fd < 0) return false;
  *why = "cannot lock the boundary file";
  if (flock(m->fd, LOCK_EX | LOCK_NB) != 0) return false;
  *why = "cannot size or map the boundary file";
  if (ftruncate(m->fd, kFileBytes) != 0) return false;
  void* p = mmap(nullptr, kFileBytes, PROT_READ | PROT_WRITE, MAP_SHARED, m->fd, 0);
  if (p == MAP_FAILED) return false;
  m->base = static_cast<uint8_t*>(p);
  m->control = reinterpret_cast<Control*>(p);
  Control& c = *m->control;
  c.layout_version = kLayoutVersion;
  c.file_bytes = kFileBytes;
  c.frame_slots = kFrameSlots;
  c.frame_slot_bytes = kFrameSlotBytes;
  c.wait_ms = wait_ms;
  store(c.magic, kMagic);
  return true;
}

// What the app's wait for the next frame found.
enum class Next { kFrame, kStopped, kTimeout };

// Waits for frame `k` (the next the app has not read): kFrame with the slot's record in
// *record and its size in *size, checked against k (the slot's seq and the record's own frame
// number and size, docs/pica-capture.md); kStopped when the guest has ended and published no
// frame k; kTimeout after one wait ended by its timeout (counted), so the caller can check that
// the guest process is alive and call again. A slot whose header does not name frame k, or whose
// record does not, is a broken protocol: *why says so and kStopped is returned with *bad set.
inline Next next(Map& m, uint32_t k, const uint8_t** record, uint32_t* size, bool* bad,
                 const char** why) {
  Control& c = *m.control;
  *bad = false;
  for (;;) {
    const uint32_t seen = load(c.guest_signal);
    // run_state before frame_seq (review 178, falsification): the guest stores its last frame_seq
    // and then run_state, both with release order, so a reader that sees kStopped here also sees
    // the last frame below. Loaded the other way round, a publish and a stop falling between the
    // two loads ended the read one frame short with no error.
    const bool stopped = load(c.run_state) == kStopped;
    BOUNDARY_BETWEEN_LOADS();
    const uint32_t ahead = load(c.frame_seq) - k;  // differences: a wrap does no harm (S11)
    if (ahead >= 1 && ahead <= kFrameSlots) {
      // Each field of the slot is read once from shared memory, then checked and used as read.
      const uint8_t* s = slot(m, k);
      const uint8_t* r = s + kSlotHeaderBytes;
      uint32_t seq, used, magic, number, bytes;
      memcpy(&seq, s, 4);
      memcpy(&used, s + 4, 4);
      memcpy(&magic, r, 4);
      memcpy(&number, r + 4, 4);
      memcpy(&bytes, r + 8, 4);
      if (seq != k || used < 16 || used > kFrameSlotBytes - kSlotHeaderBytes ||
          magic != 0x4D415246u || number != k || bytes != used) {
        *bad = true;
        *why = "a slot does not hold the frame its sequence number names";
        return Next::kStopped;
      }
      *record = r;
      *size = used;
      return Next::kFrame;
    }
    if (ahead != 0) {
      *bad = true;
      *why = "frame_seq is behind the frames read or more than the ring ahead of them";
      return Next::kStopped;
    }
    if (stopped) return Next::kStopped;
    if (!wait(c.guest_signal, seen, c.wait_ms)) {
      store(c.app_timeouts, c.app_timeouts + 1);
      return Next::kTimeout;
    }
  }
}

// The app has finished reading frame `k`: its slot is free again.
inline void done(Map& m, uint32_t k) {
  store(m.control->frame_done, k + 1);
  signal(m.control->app_signal);
}

// The app asks the guest to end; the guest sees it at its next publish or wait.
inline void request_stop(Map& m) {
  store(m.control->app_request, kStop);
  signal(m.control->app_signal);
}

// --- the guest --------------------------------------------------------------------------------
// Opens and maps the file the app created, refusing one whose identity or sizes are not this
// header's (two builds from different headers stop at start instead of corrupting frames).
inline bool attach(const char* path, Map* m, const char** why) {
  *why = "cannot open the boundary file";
  m->fd = open(path, O_RDWR | O_CLOEXEC);
  if (m->fd < 0) return false;
  struct stat st;
  *why = "the boundary file is not the size this build expects";
  if (fstat(m->fd, &st) != 0 || uint64_t(st.st_size) != kFileBytes) return false;
  *why = "cannot map the boundary file";
  void* p = mmap(nullptr, kFileBytes, PROT_READ | PROT_WRITE, MAP_SHARED, m->fd, 0);
  if (p == MAP_FAILED) return false;
  m->base = static_cast<uint8_t*>(p);
  m->control = reinterpret_cast<Control*>(p);
  const Control& c = *m->control;
  *why = "the boundary file's identity or sizes are not this build's";
  return load(c.magic) == kMagic && c.layout_version == kLayoutVersion &&
         c.file_bytes == kFileBytes && c.frame_slots == kFrameSlots &&
         c.frame_slot_bytes == kFrameSlotBytes && c.wait_ms != 0;
}

// True once the app's exclusive lock is gone: the app has died (above, "Liveness").
inline bool app_gone(const Map& m) { return flock(m.fd, LOCK_SH | LOCK_NB) == 0; }

inline void set_state(Map& m, uint32_t state, int32_t code) {
  if (state == kStopped) m.control->exit_code = code;
  store(m.control->run_state, state);
  signal(m.control->guest_signal);
}

enum class Publish { kOk, kStop, kGone, kTooBig };

// Publishes frame k (the frame record `record` of `size` bytes, k frames published before it).
// While the ring is full it waits for the app (back-pressure: S11 — "the guest waits on it only
// when the ring is full ... the back-pressure that paces a guest that runs ahead"); kStop when
// the app asked the guest to end, kGone when a wait timed out and the app has died, kTooBig when
// the record does not fit a slot. Nothing is published in those cases.
inline Publish publish(Map& m, uint32_t k, const void* record, uint32_t size) {
  Control& c = *m.control;
  if (size > kFrameSlotBytes - kSlotHeaderBytes) return Publish::kTooBig;
  for (;;) {
    const uint32_t seen = load(c.app_signal);
    if (load(c.app_request) == kStop) return Publish::kStop;
    if (k - load(c.frame_done) < kFrameSlots) break;
    if (!wait(c.app_signal, seen, c.wait_ms)) {
      store(c.guest_timeouts, c.guest_timeouts + 1);
      if (app_gone(m)) return Publish::kGone;
    }
  }
  uint8_t* s = slot(m, k);
  SlotHeader* h = reinterpret_cast<SlotHeader*>(s);
  memcpy(s + kSlotHeaderBytes, record, size);
  h->seq = k;
  h->bytes_used = size;
  store(c.frame_seq, k + 1);  // release: the slot's bytes are visible before the count
  signal(c.guest_signal);
  return Publish::kOk;
}

}  // namespace boundary

#endif  // RUNTIME_SHARED_BOUNDARY_H
