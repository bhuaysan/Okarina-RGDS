// Guest threads and the guest lock (PLAN.md §4.3, docs/overnight/021-threads.md).
//
// Each guest thread is one host thread with its own GuestCpu (g_cpu is thread-local), its own
// thread-local block and its own signal stack. Exactly one guest thread runs at a time: the
// one g_owner names. Ownership changes hands only inside a service call - when the owner
// blocks, sleeps or exits, or when it made a higher-priority thread ready - and it is handed
// directly to the chosen thread, never left for the host scheduler to decide.
// Choice: the lowest priority number among the ready threads; within one priority, the one
// that became ready first (docs/reference/Multi-threading - 3dbrew.html: the scheduler always
// runs the highest-priority runnable thread and never time-slices).
//
// A thread that gives the lock away inside a service call leaves its continuation as data, never
// on its host stack: its GuestCpu (GuestThread::cpu) holds the registers the game gets back, and
// whoever ends the block - the waker, the timeout, the arbiter's SIGNAL - writes the call's result
// registers there and drops the references the block held. Once the thread has its turn again,
// all that is left on its host stack is the return through svc_common's restore tail
// (runtime/guest/entry.s): svc_dispatch's threads_preempt() then finds no ready thread that
// outranks it, since hand_over() chose it as the best, and nothing else runs between.
#include "threads.h"

#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "interp.h"
#include "ipc.h"
#include "state.h"
#include "svc_handlers.h"

namespace {

// kMaxThreads (guest.h): one thread-local block per slot; g_vblank_woken and g_audio_woken
// have one bit per slot.
static_assert(kMaxThreads <= 32, "g_vblank_woken and g_audio_woken hold one bit per slot");
constexpr uint32_t kMainPriority = 0x30;             // Multi-threading: "seems to be 0x30"
constexpr uint32_t kSignalStack = 64 * 1024;         // as trap.cpp's for the main thread
// CreateThread with a priority above 0x3F (docs/reference/Multi-threading - 3dbrew.html).
constexpr uint32_t kResultBadPriority = 0xE0E01BFD;

// The open continuation of a thread that does not hold the lock (GuestThread::cont).
enum class Cont : uint8_t {
  running,     // holds the lock, or is between svc_common and its handler
  start,       // made by CreateThread, never run: it starts at entry (guest_enter)
  wait,        // in WaitSynchronizationN: the waker or the timeout writes r0 (and r1)
  arbiter,     // in ArbitrateAddress: the SIGNAL writes r0
  sleep,       // in SleepThread with time left: no result registers
  preempted,   // ready, gave the lock to a better thread (or yielded): its results are in place
  poll,        // in a poll yield (threads_poll_yield): parked until the next idle event
};

struct GuestThread {
  KObject* object;
  GuestCpu* cpu;         // its host thread's g_cpu: where its registers wait while it is blocked
  Cont cont;             // what is left of its service call while another thread has the lock
  uint32_t slot;         // index of its thread-local block, and into g_threads
  uint32_t priority;     // lower number = higher priority
  int32_t processor;     // CreateThread's processor id (-2, 0 or 1); 0 for the main thread
  uint64_t seq;          // when it last became ready or began to wait: first come, first served
  bool ready;            // wants the lock and is not blocked
  bool sleeping;         // in SleepThread: wakes when the clock reaches wake_at
  bool timed;            // in a wait with a timeout: it times out when the clock reaches wake_at
  bool polling;          // in a poll yield: not ready until the next idle event (ready_pollers)
  uint64_t wake_at;      // while sleeping or timed: the tick count at which it wakes
  KObject* wait[kMaxWaitObjects];   // while blocked in threads_wait_any: its own copy of the list,
  uint32_t wait_count;              //   one reference each; wait_count is 0 while not waiting
  KObject* arbiter;      // non-null while blocked in threads_arbitrate_wait
  uint32_t address;      // the address it waits on there
  uint32_t mutexes;      // how many mutexes it holds
  uint32_t entry, stack_top, arg;
  pthread_t host;        // not for the main thread (slot 0), which is not ours to join
  pthread_cond_t turn;   // signalled when it becomes g_owner; only this thread waits on it
  void* sigstack;        // its signal stack (malloc); freed only after the host thread is joined
};

// Host threads that have run ExitThread but may still be on their way out of pthread_exit,
// and so may still have their signal stack installed. The next CreateThread joins them and
// frees the stacks (review 037 N5). At most every slot but the main thread's is here.
struct Exited {
  pthread_t host;
  void* sigstack;
};
Exited g_exited[kMaxThreads];
uint32_t g_exited_count = 0;

pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;   // protects everything below
// Each thread waits for its turn on its own GuestThread::turn, and a hand-over signals only the
// new owner's: no thread wakes only to find it is not the owner and sleep again, which cost about
// a third of the guest's CPU while one shared condition variable was broadcast (docs/perf.md,
// p5-scene2 by part). Who becomes g_owner does not depend on how the wake-up is delivered.
GuestThread* g_threads[kMaxThreads];
GuestThread* g_owner = nullptr;
uint64_t g_seq = 0;
// The VBlank raised when no thread can run (idle_vblank, ledger A69): true while it wakes its
// waiters, so that make_ready() leaves the choice to hand_over(). g_vblank_woken: one bit per
// slot of the threads the last such VBlank woke, kept while only they have had the lock since.
bool g_idle = false;
uint32_t g_vblank_woken = 0;
// g_audio_woken: the same for the last audio frame (idle_audio); it stops a run only when no
// VBlank can be raised (A302).
uint32_t g_audio_woken = 0;
// The VBlank pairs raised so far, --frames (0: no limit) and --stop-at-frame (0: none).
uint32_t g_frames = 0, g_frames_max = 0, g_stop_at = 0;
// --lever's mask (ipc.h kLever*, ROADMAP D39): set by main() before the game starts, read only.
uint32_t g_lever = 0;
// Whether a wake-up of a thread that is not g_owner was reported (once, wait_for_turn).
bool g_woke_other = false;
// The virtual clock that GetSystemTick reads (ledger A79): ARM11 ticks, 268,111,856 per second
// (docs/reference/Hardware - 3dbrew.html), counted from 0 at the start of the process (A46).
// It moves with the guest's progress only, never with host time, so that runs are the same:
// each service call adds kTicksPerCall (A80), before its handler runs; when no thread is ready,
// it moves on to the earliest event (hand_over, D33): a VBlank pair's 1/60 s grid point, an
// audio frame's grid point, or a sleeper's or a timed wait's wake time.
constexpr uint64_t kTicksPerSecond = 268111856;
constexpr uint64_t kTicksPerCall = 268;   // about 1 us per service call (A80)
uint64_t g_ticks = 0;

// ns (> 0) as ticks, rounded up: a sleep never ends before the time asked. In two parts, so
// that no product overflows.
uint64_t ticks_from_ns(uint64_t ns) {
  return ns / 1000000000 * kTicksPerSecond + (ns % 1000000000 * kTicksPerSecond + 999999999) / 1000000000;
}

// VBlank k is at ceil(k * kTicksPerSecond / 60): a 60 Hz grid from tick 0 (A79). The index of
// the one after now: k = floor(now * 60 / kTicksPerSecond), in two parts like ticks_from_ns.
uint64_t vblank_at(uint64_t k) {
  return k / 60 * kTicksPerSecond + (k % 60 * kTicksPerSecond + 59) / 60;
}
uint64_t next_vblank_index(uint64_t now) {
  const uint64_t k = now / kTicksPerSecond * 60 + now % kTicksPerSecond * 60 / kTicksPerSecond;
  return vblank_at(k) > now ? k : k + 1;
}
// g_vblank_k: the grid index of the next VBlank pair. It moves on past a raised pair, and past
// the grid points the clock passes while no VBlank can be raised (no relay event, "skip PDC").
// A grid point the clock passes by service-call steps, which since round 101 also happens while
// the sound thread runs just after an audio frame due shortly before a VBlank, is not lost: that
// pair is raised at the next idle, at once (A303's half that still holds). Since round 154 (D33)
// no wake-up jump passes a grid point while a VBlank can be raised (hand_over).
uint64_t g_vblank_k = 1;

// The DSP's audio frames on the virtual clock (the owner's decision D23, ledger A299): frame k
// at ceil(k * 268,111,856 * 160 / 32,728) ticks, a grid from tick 0 like VBlank's. The rate:
// docs/reference/Hardware - 3dbrew.html, the DSP "24ch 32728Hz sampling rates", the ARM11
// "268,111,856.0" Hz; DSP Memory Region - 3dbrew.html, "160 samples per audio frame". So a frame
// is 1,310,739.95 ticks, 204.55 a second. 160 / 32,728 = 20 / 4,091; in two parts like vblank_at.
constexpr uint64_t kAudioNum = kTicksPerSecond * 20, kAudioDen = 4091;
uint64_t audio_at(uint64_t k) {
  return k / kAudioDen * kAudioNum + (k % kAudioDen * kAudioNum + kAudioDen - 1) / kAudioDen;
}
// The index of the first audio frame after now (A300: the DSP's first frame is the first grid
// point after the start-up pipe write has started it, seen at an idle).
uint64_t next_audio(uint64_t now) {
  const uint64_t k = now / kAudioNum * kAudioDen + now % kAudioNum * kAudioDen / kAudioNum;
  return audio_at(k) > now ? k : k + 1;
}
// g_audio_k: the index of the next audio frame to raise, valid once g_audio_on; g_audio_frames:
// the audio frames raised so far (printed with guest: END).
bool g_audio_on = false;
uint64_t g_audio_k = 0;
uint32_t g_audio_frames = 0;

// When the next audio frame is due, or UINT64_MAX while the DSP has not started (A78) or sleeps
// (D30, round 135: no audio frames from its sleep request until it is woken; the first after the
// wake-up is the first grid point after the clock then, as at start-up, A300).
uint64_t audio_due() {
  if (g_audio_on && !dsp_started()) g_audio_on = false;
  if (!g_audio_on) {
    if (!dsp_started()) return UINT64_MAX;
    g_audio_on = true;
    g_audio_k = next_audio(g_ticks);
  }
  return audio_at(g_audio_k);
}

bool before(const GuestThread* a, const GuestThread* b) {
  return b == nullptr || a->priority < b->priority ||
         (a->priority == b->priority && a->seq < b->seq);
}

GuestThread* best_ready() {
  GuestThread* best = nullptr;
  for (GuestThread* t : g_threads)
    if (t != nullptr && t->ready && before(t, best)) best = t;
  return best;
}

void wake_waiters(KObject* o);
void make_ready(GuestThread* t);

// The end of a blocked WaitSynchronizationN, written by whoever ends it into the waiting thread's
// GuestCpu (threads.h): the result, the index on success, and the release of the wait's references.
// index < 0: the timeout, r1 stays as the caller passed it (svc_sync.cpp's ASSUMPTION).
void finish_wait(GuestThread* t, int32_t index) {
  if (index < 0) {
    t->cpu->r[0] = kResultWaitTimeout;
  } else {
    t->cpu->r[1] = uint32_t(index);
    t->cpu->r[0] = kResultSuccess;
  }
  const uint32_t count = t->wait_count;
  t->wait_count = 0;
  for (uint32_t i = 0; i < count; ++i) object_release(t->wait[i]);
}

// Every sleeper, and every timed waiter (ROADMAP D30), whose wake time the clock has reached
// becomes ready: the earliest wake time first, and among equal ones the thread that began to
// sleep or wait first. A timed waiter leaves its wait with the timeout written (finish_wait).
void wake_sleepers() {
  for (;;) {
    GuestThread* due = nullptr;
    for (GuestThread* t : g_threads)
      if (t != nullptr && (t->sleeping || t->timed) && t->wake_at <= g_ticks &&
          (due == nullptr || t->wake_at < due->wake_at ||
           (t->wake_at == due->wake_at && t->seq < due->seq)))
        due = t;
    if (due == nullptr) return;
    if (due->timed) {
      due->timed = false;
      finish_wait(due, -1);
    }
    due->sleeping = false;
    make_ready(due);
  }
}

// The earliest timeout of a timed wait (D30), or UINT64_MAX when no thread waits with one.
uint64_t first_timeout() {
  uint64_t at = UINT64_MAX;
  for (const GuestThread* t : g_threads)
    if (t != nullptr && t->timed && t->wake_at < at) at = t->wake_at;
  return at;
}

// Whether a thread is parked in a poll yield (threads_poll_yield).
bool any_polling() {
  for (const GuestThread* t : g_threads)
    if (t != nullptr && t->polling) return true;
  return false;
}

// After an idle event (a VBlank pair, an audio frame, a wake time): the threads parked in a poll
// yield are ready again, after the threads the event woke (a later seq), so that among equal
// priorities a woken one runs first. A poller spins on the 3DS until an interrupt; here its yield
// waits for the next event, the time it would have spun (ROADMAP D30 as amended in round 200).
void ready_pollers() {
  for (GuestThread* t : g_threads)
    if (t != nullptr && t->polling) {
      t->polling = false;
      t->ready = true;
      t->seq = ++g_seq;
    }
}

// With --frames N the run ends at the first idle after the Nth VBlank pair that would queue GX
// completions or the next pair (guest: END, exit 4): the audio frames due before that are still
// raised (A301). The line before it counts the audio frames raised in the run.
// --stop-at-frame N stops the run at the same point as --frames N would end it: at an idle, so
// no service call (a save write included) is in flight. Checked first, so with both at the same
// N the run stops. The text is fixed; the app's tests and the device check match it.
void end_if_done() {
  if (g_stop_at != 0 && g_frames == g_stop_at)
    hle_stop("forced at frame %u (test)", unsigned(g_frames));
  fs_save_check();   // a commit the save's helper thread could not make durable stops here
  if (g_frames_max != 0 && g_frames == g_frames_max) {
    state_save_end();
    fs_save_drain();
    fs_save_end();
    hid_input_report_unseen();   // an anchor that never came (round 117)
    interp_report();
    fprintf(stderr, "dsp: %u audio frames\n", unsigned(g_audio_frames));
    fprintf(stderr, "guest: END after %u frames\n", unsigned(g_frames));
    capture_exit_code(4);
    exit(4);
  }
}

// No thread is ready and the VBlank pair is the next event (hand_over): with none sleeping and no
// timed wait, the one thing left that could wake one (the owner's decision of 2026-11-25, ledger
// A69). GSP queues the top and bottom
// screen's VBlank (gsp_vblank) and its relay event is signalled here; the threads that wait for
// it become ready. Without a relay event, with "skip PDC" set, or with nobody waiting for the
// event, nothing can wake a thread, and the run stops as before. It stops as well when the
// last such VBlank ran only the threads it woke (with the audio frames' since, A301): the game
// then waits for something else. Each VBlank pair is a frame; with --frames N the run ends at
// the first idle after the Nth pair, after the stops above have been checked. The audio frame
// is no longer raised here but on its own grid (idle_audio, D23).
// With --input-script or the app's input (--boundary), HID's sections are written last and its
// two events are signalled (ledgers A81, A177); once the game enabled the accelerometer, its
// section and event too, with or without input (round 146).
// A VBlank pair moves the virtual clock on to its 1/60 s boundary (ledger A79's (2)), or leaves
// it when service-call steps have passed that boundary; GX completions alone do not move it
// ("a transfer ends long before the next VBlank").
// timeout: a sleeper or a timed wait is pending (D30, D33). Its wake time will wake a thread
// whatever this VBlank does, so neither stuck stop applies: the VBlanks go on, each on its grid
// point, until then.
constexpr const char* kStuck = "no guest thread can run: every one is waiting or has ended";

// The rest of idle_vblank from the frame boundary on: the input of the frame a pair has just
// counted, then the choice of the next owner. A process that loads a savestate enters here
// (threads_state_resume), so the loaded run takes that frame's input itself; everything it
// reads is in the state but pair and timeout, which the state stores (docs/savestate.md).
// g_idle is true on entry.
void idle_vblank_rest(bool pair, bool timeout) {
  if (pair) {
    // The script's or the app's input, then HID's events (A81, A177); a script's HOME or SLEEP
    // line puts APT's notification event first (round 132), the accelerometer's (round 146) and
    // the gyroscope's (round 210) come last: signalled here like HID's, under the
    // scheduler's lock, so threads_signal (which takes that lock) is not used. hid_input_frame
    // stops by name before it puts more than kHidFrameEvents.
    KObject* input[kHidFrameEvents];
    for (uint32_t i = 0, n = hid_input_frame(g_frames, g_ticks, input); i < n; ++i) {
      input[i]->b = 1;
      wake_waiters(input[i]);
    }
  }
  g_idle = false;
  for (GuestThread* t : g_threads)   // none was ready before: every ready one was woken now
    if (t != nullptr && t->ready) g_vblank_woken |= 1u << t->slot;
  // A thread in a poll yield goes on after any event: the run is not stuck while one is parked.
  if (g_vblank_woken == 0 && !timeout && !any_polling()) hle_stop("%s", kStuck);
  ready_pollers();
  g_owner = best_ready();
}

void idle_vblank(bool timeout = false) {
  if (g_vblank_woken != 0 && !timeout && !any_polling())
    hle_stop("no guest thread can run: every one is waiting, and the last VBlank ran only the "
             "threads it woke");
  end_if_done();
  bool pair = false;
  KObject* event = gsp_vblank(&pair);
  if (event == nullptr) hle_stop("%s", kStuck);
  if (pair) {   // on its grid point, or at once when overdue; the next one after both
    if (vblank_at(g_vblank_k) > g_ticks) g_ticks = vblank_at(g_vblank_k);
    g_vblank_k = next_vblank_index(g_ticks);
  }
  g_idle = true;
  event->b = 1;
  wake_waiters(event);
  if (pair) {
    ++g_frames;
    capture_frame(g_frames);   // --capture: the frame before it is complete
    // The save point (docs/savestate.md): every guest thread is parked in a service call with
    // its results written, the clock is on the pair's grid point, and the frame's input is next.
    state_at_frame(g_frames, timeout);
  }
  idle_vblank_rest(pair, timeout);
}

// No thread is ready, and the next audio frame is due before every other event (D23, A301):
// the clock moves on to it (an overdue one is raised at once), the DSP runs the frame
// (dsp_audio_frame: the voices, the mixer, --audio-out) and the event the game registered for
// it is signalled (A78's signal). The threads it wakes count with the last VBlank's for A70
// while only those have had the lock since. It may wake none: hand_over() then looks again.
// alone: no thread sleeps and no VBlank can be raised, so audio frames are all that is left to
// wake a thread (A302): the run stops, as it did before audio frames had a clock, when this
// one wakes none, or when the last one ran only the threads it woke.
void idle_audio(uint64_t at, bool alone) {
  if (alone && g_audio_woken != 0 && !any_polling())
    hle_stop("no guest thread can run: every one is waiting, and the last audio frame ran only "
             "the threads it woke");
  if (at > g_ticks) g_ticks = at;
  ++g_audio_k;
  ++g_audio_frames;
  KObject* audio = dsp_audio_frame();
  if (audio != nullptr) {
    g_idle = true;
    audio->b = 1;
    wake_waiters(audio);
    g_idle = false;
  }
  for (GuestThread* t : g_threads)   // none was ready before: every ready one was woken now
    if (t != nullptr && t->ready) {
      g_audio_woken |= 1u << t->slot;
      if (g_vblank_woken != 0) g_vblank_woken |= 1u << t->slot;
    }
  if (alone && g_audio_woken == 0 && !any_polling()) hle_stop("%s", kStuck);
  ready_pollers();
  g_owner = best_ready();
}

// The owner gives the lock away: to the best ready thread. When none is ready, the clock moves on
// to the earliest event in clock order (A301, ROADMAP D33): the next VBlank pair on its grid
// point (idle_vblank; pending GX completions at once), the next audio frame (idle_audio), or the
// earliest wake time of a sleeper or of a timed wait (D30): the clock jumps to it and the threads
// due then wake. What is due there is raised, and the loop looks again: a sleep across k grid
// points raises k pairs, each on its own grid point, and the threads a pair wakes run before the
// clock moves on; a sleeper still wakes at its own time, never earlier. Until round 154 a sleeper
// held the VBlanks back and the grid points its wake-up jump passed went without a pair (A79,
// A303: invalidated): the game saw fewer VBlanks per audio frame than 60 / 204.55.
// With none sleeping and no timed wait, the untimed rules apply: GX completions, then the VBlank
// or an earlier audio frame; with no VBlank possible, a started DSP's audio frames are the only
// events left (A302), and the stuck stops of idle_vblank and idle_audio apply.
// The ties, choices no page orders (t_wait_order, t_clock_sleep_grid): the VBlank before a wake
// time and before an audio frame, a wake time before an audio frame. Grid points the clock passes
// while no VBlank can be raised (no relay event, or "skip PDC" set) go without a pair and are not
// owed later (t_wait_timeout_skip).
// ASSUMPTION: at equal ticks the order is GX completions, VBlank, wake time or timeout, audio
// frame (the code's "audio < wake" is strict; t_wait_order (2) pins timeout before audio frame);
// flips if a trace of the game's own sleeps and the DSP shows a wake time and an audio frame due
// at one tick running the other way round.
void hand_over_rest();
void hand_over() {
  g_owner = best_ready();
  hand_over_rest();
}

// hand_over from its loop on: also where a loaded savestate goes on after idle_vblank_rest
// (threads_state_resume), as the loop does after idle_vblank returns.
void hand_over_rest() {
  while (g_owner == nullptr) {
    uint64_t sleep = UINT64_MAX;
    for (const GuestThread* t : g_threads)
      if (t != nullptr && t->sleeping && t->wake_at < sleep) sleep = t->wake_at;
    const uint64_t audio = audio_due();
    const uint64_t timeout = first_timeout();
    const uint64_t wake = sleep < timeout ? sleep : timeout;
    if (wake == UINT64_MAX) {
      const bool vblank = gsp_idle_possible();
      if (audio == UINT64_MAX && !vblank && any_polling()) {
        // No event can come: a poller just goes on (on the 3DS it would spin on), the clock
        // unmoved; what it polls for can only come from itself.
        ready_pollers();
        g_owner = best_ready();
        continue;
      }
      if (audio != UINT64_MAX && !vblank) idle_audio(audio, true);
      else if (!gsp_completions_pending() && audio < vblank_at(g_vblank_k)) idle_audio(audio, false);
      else idle_vblank();
      continue;
    }
    // A wake time is pending: it will wake a thread whatever a VBlank or an audio frame does, so
    // neither one's stuck stops apply (idle_vblank(true), idle_audio(.., false)).
    const bool vblank = gsp_idle_possible();
    const bool completions = gsp_completions_pending();
    const uint64_t v = completions ? g_ticks : vblank_at(g_vblank_k);
    // D9's order: pending GX completions go at once, before an audio frame even when that one
    // is overdue (round 140); a pair whose grid point steps have passed goes at once (A303).
    if (vblank && v <= wake && (completions || v <= audio)) {
      idle_vblank(true);
    } else if (audio < wake) {
      idle_audio(audio, false);
    } else {
      const uint64_t from = g_ticks;
      if (wake > g_ticks) g_ticks = wake;
      // Only when no VBlank can be raised can the jump pass a grid point: it goes without a
      // pair; one passed before by steps stays due.
      if (vblank_at(g_vblank_k) > from && vblank_at(g_vblank_k) <= g_ticks)
        g_vblank_k = next_vblank_index(g_ticks);
      g_idle = true;   // make_ready() leaves the choice to the line below
      wake_sleepers();
      g_idle = false;
      ready_pollers();
      g_owner = best_ready();
    }
  }
  if (g_owner != nullptr) {
    g_owner->ready = false;
    if ((g_vblank_woken >> g_owner->slot & 1) == 0) g_vblank_woken = 0;
    if ((g_audio_woken >> g_owner->slot & 1) == 0) g_audio_woken = 0;
  }
  // g_owner is not null here: the loop above ends only with an owner (or the run's end). Only
  // a thread that holds g_lock as the owner changes g_owner, and the new owner holds it until it
  // gives the lock away again, so the owner signalled here is still the owner when it wakes.
  pthread_cond_signal(&g_owner->turn);
}

void make_ready(GuestThread* t) {
  t->ready = true;
  t->seq = ++g_seq;
  if (g_owner == nullptr && !g_idle) hand_over();
}

void wait_for_turn(GuestThread* t) {
  while (g_owner != t) {
    pthread_cond_wait(&t->turn, &g_lock);
    // Only the new owner is signalled (hand_over), so this is a spurious wake-up (on bionic a
    // signal that interrupts the futex wait returns 0) or a hand-over that signalled the wrong
    // thread. Either way the loop waits again and the run is unchanged, so it is no failure: it
    // is noted once, without FAIL, and tests/tools runs tests/guest/t_threads_handover.c and
    // wants no such line, which a wrong signal on every hand-over cannot avoid.
    if (g_owner != t && !g_woke_other) {
      g_woke_other = true;
      fprintf(stderr, "guest: hand-over: slot %u woke while slot %u owns the lock; it waits again\n",
              unsigned(t->slot), unsigned(g_owner->slot));
    }
  }
}

bool try_acquire(KObject* o, GuestThread* by) {   // a signalled object satisfies one waiter
  // A mutex is free while KObject::b is 0; a wait locks it for the waiter, which becomes its
  // owner (KObject::p, its thread object). docs/reference/Multi-threading - 3dbrew.html,
  // Synchronization: "KMutex: Acquires a lock on the mutex (blocks until this succeeds)".
  // The owner's own wait locks it once more and returns at once: KObject::b counts the locks
  // (ledger A45, from the game's nested lock at 0x00423AF0 inside the one at 0x00418274).
  if (o->kind == ObjKind::mutex) {
    if (o->b != 0 && o->p == by->object) {
      ++o->b;
      return true;
    }
    if (o->b != 0) return false;
    o->b = 1;
    o->p = by->object;
    ++by->mutexes;
    return true;
  }
  if (o->b == 0) return false;
  if (o->kind == ObjKind::event && o->a == kResetOneshot) o->b = 0;
  // A semaphore's count is KObject::b, and a wait consumes one of it (docs/reference/
  // Multi-threading - 3dbrew.html, Synchronization: "KSemaphore: This consumes a value from
  // the semaphore count, if possible, otherwise continues to wait").
  if (o->kind == ObjKind::semaphore) --o->b;
  return true;
}

void wake_waiters(KObject* o) {
  for (;;) {
    GuestThread* best = nullptr;
    uint32_t index = 0;
    for (GuestThread* t : g_threads) {
      if (t == nullptr || t->wait_count == 0 || !before(t, best)) continue;
      for (uint32_t i = 0; i < t->wait_count; ++i) {
        if (t->wait[i] != o) continue;
        best = t;
        index = i;
        break;
      }
    }
    if (best == nullptr || !try_acquire(o, best)) return;
    best->timed = false;   // signalled before its timeout (D30)
    // The references go now, not when it runs: o itself stays alive here, by the reference of
    // whoever signals it (a handle, GSP's, DSP's or HID's own, a thread's own until it exits).
    finish_wait(best, int32_t(index));
    make_ready(best);
  }
}

void* thread_start(void* raw) {
  GuestThread* t = static_cast<GuestThread*>(raw);
  // sigaltstack is per thread; trap.cpp's handler runs SA_ONSTACK, never on the guest stack.
  stack_t ss{};
  ss.ss_sp = malloc(kSignalStack);
  ss.ss_size = kSignalStack;
  if (ss.ss_sp == nullptr || sigaltstack(&ss, nullptr) != 0) hle_stop("CreateThread: no signal stack");
  t->sigstack = ss.ss_sp;
  g_cpu.guest_tls = kTlsBase + t->slot * kTlsSize;
  pthread_mutex_lock(&g_lock);
  t->cpu = &g_cpu;   // under the lock: a waker reads it (it cannot block before it has run)
  wait_for_turn(t);
  t->cont = Cont::running;
  pthread_mutex_unlock(&g_lock);
  guest_enter(t->entry, t->stack_top, t->arg);
}

}  // namespace

KObject* thread_current() {
  return g_owner->object;
}

uint32_t thread_current_slot() {
  return g_owner->slot;
}

int thread_current_slot_or_none() {
  const GuestThread* owner = g_owner;
  return owner != nullptr ? int(owner->slot) : -1;
}

bool thread_created_and_running(const KObject* thread) {
  const GuestThread* t = static_cast<const GuestThread*>(thread->p);   // null once it exited
  return t != nullptr && t->slot != 0;
}

void threads_init() {
  GuestThread* t = new GuestThread{};
  pthread_cond_init(&t->turn, nullptr);
  t->object = object_new(ObjKind::thread);
  t->object->p = t;
  t->priority = kMainPriority;
  t->cpu = &g_cpu;   // hle_init() runs on the main thread
  t->cont = Cont::running;
  // A running thread holds one reference to its own object, dropped by ExitThread: the
  // object lives while the thread runs or a handle to it is open (review 037 N5/N6).
  object_retain(t->object);
  g_threads[0] = t;
  g_owner = t;
}

bool threads_frames_set(const char* text, const char** why) {
  uint32_t n = 0, digits = 0;
  for (; text[digits] >= '0' && text[digits] <= '9' && digits < 10; ++digits)
    n = n * 10 + uint32_t(text[digits] - '0');
  if (digits == 0 || digits > 9 || text[digits] != '\0' || n == 0) {
    *why = "not a whole number from 1 to 999999999";
    return false;
  }
  g_frames_max = n;
  return true;
}

bool threads_stop_at_set(const char* text, const char** why) {
  uint32_t n = 0, digits = 0;
  for (; text[digits] >= '0' && text[digits] <= '9' && digits < 10; ++digits)
    n = n * 10 + uint32_t(text[digits] - '0');
  if (digits == 0 || digits > 9 || text[digits] != '\0' || n == 0) {
    *why = "not a whole number from 1 to 999999999";
    return false;
  }
  g_stop_at = n;
  return true;
}

bool lever_set(const char* text, const char** why) {
  uint32_t n = 0, digits = 0;
  for (; text[digits] >= '0' && text[digits] <= '9' && digits < 10; ++digits)
    n = n * 10 + uint32_t(text[digits] - '0');
  if (digits == 0 || digits > 9 || text[digits] != '\0') {
    *why = "not a whole number from 0 to 999999999";
    return false;
  }
  if ((n & ~kLeversKnown) != 0) {
    *why = "a bit no lever has";
    return false;
  }
  g_lever = n;
  return true;
}

uint32_t lever_mask() { return g_lever; }

void threads_clock_step() {
  pthread_mutex_lock(&g_lock);
  g_ticks += kTicksPerCall;
  // The caller keeps the lock: its handler runs next, and the woken threads are in the choice
  // of whatever gives the lock away (a yield, a wait, a sleep) or of threads_preempt() after it.
  wake_sleepers();
  pthread_mutex_unlock(&g_lock);
}

uint64_t threads_system_tick() {
  pthread_mutex_lock(&g_lock);
  const uint64_t now = g_ticks;
  pthread_mutex_unlock(&g_lock);
  return now;
}

void threads_preempt() {
  pthread_mutex_lock(&g_lock);
  GuestThread* me = g_owner;
  const GuestThread* best = best_ready();
  if (best != nullptr && best->priority < me->priority) {
    me->cont = Cont::preempted;
    make_ready(me);
    hand_over();
    wait_for_turn(me);
    me->cont = Cont::running;
  }
  pthread_mutex_unlock(&g_lock);
}

void threads_wait_any(KObject* const* objects, uint32_t count, int64_t timeout_ns) {
  pthread_mutex_lock(&g_lock);
  GuestThread* me = g_owner;
  for (uint32_t i = 0; i < count; ++i) {
    if (try_acquire(objects[i], me)) {
      me->cpu->r[1] = i;
      me->cpu->r[0] = kResultSuccess;
      pthread_mutex_unlock(&g_lock);
      return;
    }
  }
  if (timeout_ns == 0) {   // nothing signalled and no time to wait: the timeout at once (D30)
    me->cpu->r[0] = kResultWaitTimeout;
    pthread_mutex_unlock(&g_lock);
    return;
  }
  for (uint32_t i = 0; i < count; ++i) {   // alive until the wait ends (finish_wait)
    object_retain(objects[i]);
    me->wait[i] = objects[i];
  }
  me->wait_count = count;
  me->seq = ++g_seq;
  if (timeout_ns > 0) {   // on the virtual clock, from now (after this call's step), as a sleep
    me->timed = true;
    me->wake_at = g_ticks + ticks_from_ns(uint64_t(timeout_ns));
  }
  me->cont = Cont::wait;
  hand_over();
  wait_for_turn(me);   // the waker or the timeout has written r0, r1 and released the list
  me->cont = Cont::running;
  pthread_mutex_unlock(&g_lock);
}

bool threads_release_mutex(KObject* mutex) {
  pthread_mutex_lock(&g_lock);
  GuestThread* me = g_owner;
  const bool held = mutex->b != 0 && mutex->p == me->object;
  if (held && --mutex->b == 0) {
    mutex->p = nullptr;
    --me->mutexes;
    wake_waiters(mutex);   // the best waiter locks it; threads_preempt() lets it run first
  }
  pthread_mutex_unlock(&g_lock);
  return held;
}

void threads_signal(KObject* event) {
  pthread_mutex_lock(&g_lock);
  event->b = 1;
  wake_waiters(event);
  pthread_mutex_unlock(&g_lock);
}

void threads_arbitrate_wait(KObject* arbiter, uint32_t address) {
  pthread_mutex_lock(&g_lock);
  GuestThread* me = g_owner;
  object_retain(arbiter);   // alive until the wait ends, as for threads_wait_any
  me->arbiter = arbiter;
  me->address = address;
  me->seq = ++g_seq;
  me->cont = Cont::arbiter;
  hand_over();
  wait_for_turn(me);   // the SIGNAL has written r0 and released the arbiter
  me->cont = Cont::running;
  pthread_mutex_unlock(&g_lock);
}

void threads_arbitrate_signal(KObject* arbiter, uint32_t address, int32_t count) {
  pthread_mutex_lock(&g_lock);
  for (int32_t woken = 0; count < 0 || woken < count; ++woken) {
    GuestThread* best = nullptr;
    for (GuestThread* t : g_threads)
      if (t != nullptr && t->arbiter == arbiter && t->address == address && before(t, best)) best = t;
    if (best == nullptr) break;
    best->arbiter = nullptr;
    best->cpu->r[0] = kResultSuccess;   // ArbitrateAddress's answer to the waiter (ledger A49)
    object_release(arbiter);   // the waiter's; the caller's handle keeps the arbiter alive
    make_ready(best);   // threads_preempt() lets it run first if it outranks the caller
  }
  pthread_mutex_unlock(&g_lock);
}

// svc 0x08 CreateThread. In: r0 priority, r1 entry, r2 argument, r3 stack top, r4 processor
// id. Out: r0 result, r1 thread handle (docs/reference/Multi-threading - 3dbrew.html).
void svc_create_thread(GuestCpu* cpu) {
  const uint32_t priority = cpu->r[0], entry = cpu->r[1], arg = cpu->r[2];
  const uint32_t stack_top = cpu->r[3] & ~7u;   // the kernel clears the low three bits
  const int32_t processor = int32_t(cpu->r[4]);
  if (priority > 0x3F) {
    cpu->r[0] = kResultBadPriority;
    return;
  }
  if (priority < 0x18) hle_stop("CreateThread priority 0x%x (applications use 0x18-0x3F)", unsigned(priority));
  // docs/reference/Multi-threading - 3dbrew.html: processor 0 is the application core, 1 the
  // system core, -2 the process's default. The game passes -2 at most sites, 1 for its sound
  // thread (set at 0x0041AD84, created at 0x004660A0) and 0 for that thread's helper
  // (created at 0x0046624C). Each one runs as an ordinary guest thread under the one guest
  // lock and the one priority rule, never alongside another (PLAN.md section 4.3, ledger
  // A62). Any other id (-1 all cores, 2 and 3 New 3DS cores) stops.
  if (processor != -2 && processor != 0 && processor != 1)
    hle_stop("CreateThread on processor %d", int(processor));
  if (!guest_range_ok(entry, 4) || stack_top < 8 || !guest_range_ok(stack_top - 8, 8))
    hle_stop("CreateThread entry 0x%08x stack 0x%08x outside guest memory", unsigned(entry),
             unsigned(stack_top));
  // guest_enter stores the entry at stack_top - 4 before the first guest instruction: a stack
  // top in read-only memory would fault there (review 044; card 071).
  if (!guest_range_writable(stack_top - 8, 8))
    hle_stop("CreateThread stack top 0x%08x: read-only memory", unsigned(stack_top));
  // Join the host threads that have exited since the last call, then free their signal
  // stacks: only now is no host thread left that could still be running on one.
  pthread_mutex_lock(&g_lock);
  Exited exited[kMaxThreads];
  const uint32_t exited_count = g_exited_count;
  memcpy(exited, g_exited, sizeof(Exited) * exited_count);
  g_exited_count = 0;
  pthread_mutex_unlock(&g_lock);
  for (uint32_t i = 0; i < exited_count; ++i) {
    if (pthread_join(exited[i].host, nullptr) != 0) hle_stop("CreateThread: cannot join an exited thread");
    free(exited[i].sigstack);
  }
  uint32_t slot = 1;
  while (slot < kMaxThreads && g_threads[slot] != nullptr) ++slot;
  if (slot == kMaxThreads) hle_stop("CreateThread: all %u thread-local blocks are in use", unsigned(kMaxThreads));
  memset(reinterpret_cast<void*>(kTlsBase + slot * kTlsSize), 0, kTlsSize);

  GuestThread* t = new GuestThread{};
  pthread_cond_init(&t->turn, nullptr);   // before its host thread can wait on it
  t->object = object_new(ObjKind::thread);
  t->object->p = t;
  t->slot = slot;
  t->priority = priority;
  t->processor = processor;
  t->entry = entry;
  t->stack_top = stack_top;
  t->arg = arg;
  t->cont = Cont::start;
  object_retain(t->object);   // the running thread's own reference, as for the main thread
  pthread_mutex_lock(&g_lock);
  g_threads[slot] = t;
  // Joinable: CreateThread joins it after it has exited, before its signal stack is freed.
  if (pthread_create(&t->host, nullptr, thread_start, t) != 0) hle_stop("CreateThread: no host thread");
  make_ready(t);   // it runs when the caller next gives up the lock: threads_preempt() or a wait
  pthread_mutex_unlock(&g_lock);
  cpu->r[1] = handle_open(t->object);
  cpu->r[0] = kResultSuccess;
}

// svc 0x09 ExitThread. No arguments; does not return. The thread's object becomes signalled,
// which wakes whoever waits for the thread to end. The thread drops its own reference: the
// object goes with the last handle (or at once, if none is open). Its host thread and signal
// stack are reclaimed by the next CreateThread.
void svc_exit_thread(GuestCpu*) {
  pthread_mutex_lock(&g_lock);
  GuestThread* me = g_owner;
  // The kernel releases every mutex the thread holds (Multi-threading, ExitThread); that
  // release is not implemented, so the exit stops instead of leaving the mutex locked, with
  // its owner (KObject::p) naming this thread's object, which object_release() below may free.
  if (me->mutexes != 0) hle_stop("ExitThread while holding %u mutex(es)", unsigned(me->mutexes));
  g_threads[me->slot] = nullptr;
  // The slot may be reused by a thread created later, which the VBlank did not wake (review 096
  // N1): the exited thread leaves the set of woken ones.
  g_vblank_woken &= ~(1u << me->slot);
  g_audio_woken &= ~(1u << me->slot);
  me->object->b = 1;
  me->object->p = nullptr;   // KObject::p of a thread is null once it has exited
  wake_waiters(me->object);
  object_release(me->object);
  if (me->slot != 0) g_exited[g_exited_count++] = Exited{me->host, me->sigstack};
  hand_over();
  pthread_mutex_unlock(&g_lock);
  pthread_cond_destroy(&me->turn);   // nobody waits on it: only its own thread ever does
  delete me;
  pthread_exit(nullptr);
}

// svc 0x0A SleepThread. In: r0 nanoseconds low, r1 high (signed). Out: nothing.
// The time is on the virtual clock (ledger A79): the thread wakes when GetSystemTick's count
// reaches its count now plus the time asked, rounded up to whole ticks.
// 0 or less only gives the lock to a ready thread of the same or higher priority. That
// meaning is from memory, not from docs/reference/ (docs/assumptions.md A41).
void svc_sleep_thread(GuestCpu* cpu) {
  const int64_t ns = int64_t((uint64_t(cpu->r[1]) << 32) | cpu->r[0]);
  pthread_mutex_lock(&g_lock);
  GuestThread* me = g_owner;
  if (ns > 0) {
    me->wake_at = g_ticks + ticks_from_ns(uint64_t(ns));
    me->sleeping = true;
    me->seq = ++g_seq;
    me->cont = Cont::sleep;
    hand_over();
  } else {
    me->cont = Cont::preempted;   // a yield: ready at once, nothing left to write
    make_ready(me);
    hand_over();
  }
  wait_for_turn(me);
  me->cont = Cont::running;
  pthread_mutex_unlock(&g_lock);
}

// A poll yield: the calling thread spins on memory without a service call (a site patched in the
// loader, runtime/guest/main.cpp poll_patch). On the 3DS it holds the CPU until an interrupt lets
// a better thread in; here it gives the lock to the best ready thread of any priority, and with
// none ready the clock moves on to the next event as at any idle (hand_over: a VBlank pair, an
// audio frame, a wake time or timeout). After that event the poller is ready again
// (ready_pollers) and the best of the ready threads runs. Runs stay deterministic: nothing here
// depends on host time. This is ROADMAP D30's flip, decided by the owner on 2026-12-04 (round
// 200): a timeout must end while another thread can still run, the poller.
// ASSUMPTION: a poller lets lower-priority ready threads run before the clock moves (on the 3DS
// one on the same core would wait for the poller to block); flips if a game thread is seen to
// rely on a poller of higher priority holding it off.
void threads_poll_yield() {
  pthread_mutex_lock(&g_lock);
  GuestThread* me = g_owner;
  me->polling = true;
  me->seq = ++g_seq;
  me->cont = Cont::poll;
  hand_over();
  wait_for_turn(me);
  me->cont = Cont::running;
  pthread_mutex_unlock(&g_lock);
}

// --- savestates (state.h, docs/savestate.md) ------------------------------------------------
// At the save point no thread holds the lock (g_owner is null), every one is parked in one of
// the three calls that block - WaitSynchronizationN, ArbitrateAddress, SleepThread with time
// left - or has been made ready by this VBlank with its results written (finish_wait), and its
// GuestCpu is final: that is all a new host thread needs to continue it (guest_resume). A
// thread that never ran (start) or gave the lock to a better one (preempted) is ready, and a
// ready thread gets the lock before the clock may move, so neither is ever parked at a VBlank
// pair; they are refused by name all the same.
static_assert(sizeof(StateThread::wait) / sizeof(uint32_t) == kMaxWaitObjects);
static_assert(sizeof(StateThread) % 8 == 0 && sizeof(StateSched) % 8 == 0);

namespace {
const char* cont_name(Cont c) {
  static const char* const kNames[] = {"running", "start", "wait", "arbiter", "sleep", "preempted", "poll"};
  return unsigned(c) < 7 ? kNames[unsigned(c)] : "unknown";
}
// A poller (Cont::poll) is parked like a sleeper: nothing left to write, it goes on after its
// yield, at the word the yield's stub resumes at.
bool cont_saved(uint32_t c) {
  return c == uint32_t(Cont::wait) || c == uint32_t(Cont::arbiter) || c == uint32_t(Cont::sleep) ||
         c == uint32_t(Cont::poll);
}

pthread_cond_t g_resumed = PTHREAD_COND_INITIALIZER;   // a loaded thread's host thread is ready
uint32_t g_resume_pending = 0;
GuestCpu g_resume_cpu[kMaxThreads];   // a loaded thread's registers until its host thread has them
bool g_resume_timeout = false;        // idle_vblank_rest's timeout at the save point

// A loaded thread's host thread, as thread_start, but it continues inside its service call.
void* thread_resume_start(void* raw) {
  GuestThread* t = static_cast<GuestThread*>(raw);
  stack_t ss{};
  ss.ss_sp = malloc(kSignalStack);
  ss.ss_size = kSignalStack;
  if (ss.ss_sp == nullptr || sigaltstack(&ss, nullptr) != 0) hle_stop("state: no signal stack");
  t->sigstack = ss.ss_sp;
  g_cpu = g_resume_cpu[t->slot];
  g_cpu.guest_tls = kTlsBase + t->slot * kTlsSize;
  pthread_mutex_lock(&g_lock);
  t->cpu = &g_cpu;   // a waker writes here from now on
  if (--g_resume_pending == 0) pthread_cond_signal(&g_resumed);
  wait_for_turn(t);
  t->cont = Cont::running;
  pthread_mutex_unlock(&g_lock);
  guest_resume(t->entry);
}
}  // namespace

const char* threads_state_refusal() {
  static char why[96];
  if (g_threads[0] == nullptr) return "the main thread has exited";
  for (const GuestThread* t : g_threads) {
    if (t == nullptr || cont_saved(uint32_t(t->cont))) continue;
    snprintf(why, sizeof why, "thread slot %u is in continuation %s, which a state cannot hold",
             unsigned(t->slot), cont_name(t->cont));
    return why;
  }
  return nullptr;
}

void threads_state_account() {
  for (GuestThread* t : g_threads) {
    if (t == nullptr) continue;
    object_account(t->object);   // its own reference while it runs (threads_init, CreateThread)
    for (uint32_t i = 0; i < t->wait_count; ++i) object_account(t->wait[i]);
    object_account(t->arbiter);
  }
}

uint32_t threads_state_save(StateSched* sched, StateThread* out, bool timeout) {
  *sched = StateSched{};
  sched->ticks = g_ticks;
  sched->seq = g_seq;
  sched->vblank_k = g_vblank_k;
  sched->audio_k = g_audio_k;
  sched->vblank_woken = g_vblank_woken;
  sched->audio_woken = g_audio_woken;
  sched->frames = g_frames;
  sched->audio_frames = g_audio_frames;
  sched->audio_on = g_audio_on;
  sched->woke_other = g_woke_other;
  sched->timeout = timeout;
  uint32_t n = 0;
  for (const GuestThread* t : g_threads) {
    if (t == nullptr) continue;
    StateThread& s = out[n++];
    memset(&s, 0, sizeof s);
    s.slot = t->slot;
    s.object = state_index(t->object);
    s.priority = t->priority;
    s.processor = t->processor;
    s.seq = t->seq;
    s.wake_at = t->wake_at;
    s.ready = t->ready;
    s.sleeping = t->sleeping;
    s.timed = t->timed;
    s.polling = t->polling;
    s.cont = uint32_t(t->cont);
    s.wait_count = t->wait_count;
    for (uint32_t i = 0; i < t->wait_count; ++i) s.wait[i] = state_index(t->wait[i]);
    s.arbiter = state_index(t->arbiter);
    s.address = t->address;
    s.mutexes = t->mutexes;
    s.entry = t->entry;
    s.stack_top = t->stack_top;
    s.arg = t->arg;
    s.cpu = *t->cpu;     // final: whoever ends the block writes the results here (finish_wait)
    s.cpu.host_sp = 0;   // the new host thread's, set by guest_resume
  }
  return n;
}

const char* threads_state_check(const StateThread* threads, uint32_t n, const StateObject* objects,
                                uint32_t objects_n, const StateRange* ranges, uint32_t ranges_n,
                                StateExec exec) {
  static char why[128];
  uint32_t slots = 0;
  for (uint32_t k = 0; k < n; ++k) {
    const StateThread& s = threads[k];
    if (s.slot >= kMaxThreads || (slots >> s.slot & 1) != 0 || !cont_saved(s.cont) ||
        s.object == kStateNone || !state_index_ok(s.object, objects, objects_n, ObjKind::thread) ||
        s.wait_count > kMaxWaitObjects || s.ready > 1 || s.sleeping > 1 || s.timed > 1 ||
        s.polling > 1 || (s.polling == 1) != (s.cont == uint32_t(Cont::poll)) ||
        !state_index_ok(s.arbiter, objects, objects_n, ObjKind::arbiter))
      return "a thread record is malformed";
    for (uint32_t j = 0; j < k; ++j)
      if (threads[j].object == s.object) return "two thread records name one thread object";
    for (uint32_t i = 0; i < s.wait_count; ++i)
      if (s.wait[i] >= objects_n) return "a thread record is malformed";
    // The addresses, against what the code that stored them could have stored (the ranges are
    // the state's, already checked). guest_resume (entry.s) pushes pc onto the guest stack at
    // sp - 4, then pops it into the host's pc: unchecked, either runs or writes outside guest
    // memory. A saved thread is parked in an svc (cont_saved), so svc_common stored pc as the
    // word after that svc - in the image's executable segment - and svc_site as pc - 4.
    const GuestCpu& c = s.cpu;
    const char* field = nullptr;
    uint32_t value = 0;
    if (c.pc % 4 != 0 || c.pc <= exec.addr || c.pc - exec.addr >= exec.size || c.svc_site != c.pc - 4) {
      field = "pc";
      value = c.pc;
    } else if (c.sp % 4 != 0 || c.sp < 4 || !state_range_ok(ranges, ranges_n, c.sp - 4, 4, true)) {
      field = "sp";
      value = c.sp;
    } else if (c.guest_tls != kTlsBase + s.slot * kTlsSize) {
      // threads_state_resume and thread_resume_start set these two anew; the save wrote what
      // they set (threads_state_save).
      field = "thread-local block";
      value = c.guest_tls;
    } else if (c.host_sp != 0) {
      field = "host stack";
      value = c.host_sp;
    } else if (s.slot == 0 ? s.entry != 0 || s.stack_top != 0 || s.arg != 0
                           : !state_range_ok(ranges, ranges_n, s.entry, 4, false)) {
      // CreateThread's checks (entry readable; stack top 8-aligned with 8 writable bytes below);
      // the main thread has none of the three (threads_init).
      field = "entry";
      value = s.entry;
    } else if (s.slot != 0 && (s.stack_top % 8 != 0 || s.stack_top < 8 ||
                               !state_range_ok(ranges, ranges_n, s.stack_top - 8, 8, true))) {
      field = "stack top";
      value = s.stack_top;
    }
    if (field != nullptr) {
      snprintf(why, sizeof why, "thread slot %u: its %s 0x%08x is not one the run could have stored",
               unsigned(s.slot), field, unsigned(value));
      return why;
    }
    slots |= 1u << s.slot;
  }
  if ((slots & 1) == 0) return "the state has no main thread";
  return nullptr;
}

void threads_state_load(const StateSched& sched, const StateThread* threads, uint32_t n,
                        KObject* const* objects) {
  pthread_mutex_lock(&g_lock);
  g_ticks = sched.ticks;
  g_seq = sched.seq;
  g_vblank_k = sched.vblank_k;
  g_audio_k = sched.audio_k;
  g_vblank_woken = sched.vblank_woken;
  g_audio_woken = sched.audio_woken;
  g_frames = sched.frames;
  g_audio_frames = sched.audio_frames;
  g_audio_on = sched.audio_on != 0;
  g_woke_other = sched.woke_other != 0;
  g_resume_timeout = sched.timeout != 0;
  // The main thread hle_init made goes (its object went with objects_clear): slot 0 is the
  // saved one.
  GuestThread* first = g_threads[0];
  pthread_cond_destroy(&first->turn);
  delete first;
  for (GuestThread*& t : g_threads) t = nullptr;
  for (uint32_t k = 0; k < n; ++k) {
    const StateThread& s = threads[k];
    GuestThread* t = new GuestThread{};
    pthread_cond_init(&t->turn, nullptr);
    t->object = objects[s.object];
    t->object->p = t;
    t->slot = s.slot;
    t->priority = s.priority;
    t->processor = s.processor;
    t->seq = s.seq;
    t->wake_at = s.wake_at;
    t->ready = s.ready != 0;
    t->sleeping = s.sleeping != 0;
    t->timed = s.timed != 0;
    t->polling = s.polling != 0;
    t->cont = Cont(s.cont);
    t->wait_count = s.wait_count;
    for (uint32_t i = 0; i < s.wait_count; ++i) t->wait[i] = objects[s.wait[i]];
    t->arbiter = state_object(s.arbiter, objects);
    t->address = s.address;
    t->mutexes = s.mutexes;
    t->entry = s.entry;
    t->stack_top = s.stack_top;
    t->arg = s.arg;
    g_resume_cpu[s.slot] = s.cpu;
    g_threads[s.slot] = t;
  }
  g_owner = nullptr;
  pthread_mutex_unlock(&g_lock);
}

// The main host thread continues slot 0; every other slot gets a host thread of its own. Once
// each of them points its GuestThread::cpu at its g_cpu (a waker may write there), the save
// point goes on exactly where the saving run went on: idle_vblank_rest, then hand_over's loop.
void threads_state_resume(uint32_t main_entry) {
  pthread_mutex_lock(&g_lock);
  GuestThread* main_thread = g_threads[0];
  g_cpu = g_resume_cpu[0];
  g_cpu.guest_tls = kTlsBase;
  main_thread->cpu = &g_cpu;
  for (GuestThread* t : g_threads) {
    if (t == nullptr || t == main_thread) continue;
    ++g_resume_pending;
    if (pthread_create(&t->host, nullptr, thread_resume_start, t) != 0) hle_stop("state: no host thread");
  }
  while (g_resume_pending != 0) pthread_cond_wait(&g_resumed, &g_lock);
  g_idle = true;   // as idle_vblank leaves it at the save point
  idle_vblank_rest(true, g_resume_timeout);
  hand_over_rest();
  wait_for_turn(main_thread);
  main_thread->cont = Cont::running;
  pthread_mutex_unlock(&g_lock);
  guest_resume(main_entry);
}
