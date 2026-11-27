// frames: 60
#include "dsp_test.h"
#include "vblank_test.h"

// Round 101 (the owner's decision D23, ledger A299-A301; until then round 055's one audio frame
// per VBlank pair, A78): once the start-up pipe write has started the DSP, its audio frame k is
// raised at an idle at ceil(k x 268111856 x 160 / 32728) ticks of the virtual clock, in clock
// order with the VBlank pairs at ceil(j x 268111856 / 60). A sound thread like the game's
// (priority 0x18, waits for the event, clears it, 0x00489A0C-0x00489B48) counts the frames and
// reads the clock after its wait and ClearEvent (2 calls, 536 ticks); the reader signals main
// after each pair. The program never ends by itself: --frames 60 ends it where the 61st pair
// would be raised, after the 207 audio frames due before it (tests/run.sh checks the
// "dsp: 207 audio frames" line). The tables are the two formulas, computed by
//   python3 -c "A=lambda k:-(-k*268111856*20//4091); V=lambda j:-(-j*268111856//60);
//     print([A(k) for k in range(1,9)], [sum(A(k)<V(j) for k in range(1,300)) for j in range(1,61)])"
static const uint32_t kAudioAt[8] = {1310740u, 2621480u, 3932220u, 5242960u,
                                     6553700u, 7864440u, 9175180u, 10485920u};
// The audio frames due strictly before VBlank pair j (a tie goes to the pair: f_dsp_frame_count).
static const uint8_t kBefore[60] = {
    3,   6,   10,  13,  17,  20,  23,  27,  30,  34,  37,  40,  44,  47,  51,
    54,  57,  61,  64,  68,  71,  75,  78,  81,  85,  88,  92,  95,  98,  102,
    105, 109, 112, 115, 119, 122, 126, 129, 132, 136, 139, 143, 146, 150, 153,
    156, 160, 163, 167, 170, 173, 177, 180, 184, 187, 190, 194, 197, 201, 204};
static uint32_t snd_event;
static volatile uint32_t snd_frames, snd_tick[8];
static uint64_t snd_stack[256];

static uint64_t tick(void) {                           // svc 0x28 GetSystemTick
  struct Regs t = {{0, 0, 0, 0, 0, 0}};
  svc_call(0x28, &t);
  return ((uint64_t)t.r[1] << 32) | t.r[0];
}
static void snd_thread(uint32_t arg) {
  (void)arg;
  for (;;) {
    vb_wait(snd_event);
    struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
    svc_call(0x19, &c);                               // ClearEvent: STICKY
    const uint64_t now = tick();
    if (snd_frames < 8) snd_tick[snd_frames] = (uint32_t)now;
    snd_frames = snd_frames + 1;
  }
}

void test_main(void) {
  vb_setup(1);
  vb_done = gsp_new_event();
  CHECK(vb_start_reader() == 0);
  const uint32_t dsp = dsp_ready(&snd_event);
  dsp_write_pipe(dsp, 2, 0);                          // the start-up write starts the DSP
  dsp_set_semaphore(dsp, 0x4000);                     // signals the event once (A59)
  CHECK(vb_wait(snd_event) == 0);
  struct Regs c = {{snd_event, 0, 0, 0, 0, 0}};
  svc_call(0x19, &c);                                 // ClearEvent
  struct Regs t = {{0x18, (uint32_t)snd_thread, 0, (uint32_t)(snd_stack + 256), 0xFFFFFFFEu, 0}};
  svc_call(0x08, &t);                                 // CreateThread, priority 0x18
  CHECK(t.r[0] == 0);
  CHECK(snd_frames == 0 && vb_count == 0);            // nothing is raised while a thread runs
  CHECK(tick() < kAudioAt[0]);                        // the DSP starts before frame 1 is due
  for (uint32_t j = 1; j <= 60; ++j) {
    CHECK(vb_wait(vb_done) == 0);                     // pair j
    CHECK(vb_count == 2 * j);
    CHECK(snd_frames == kBefore[j - 1]);              // the audio frames due before it, no more
  }
  for (uint32_t k = 0; k < 8; ++k) CHECK(snd_tick[k] == kAudioAt[k] + 2u * 268u);   // on time
  PASS("dsp_frame");
  for (;;) vb_wait(vb_done);                          // the frames due before pair 61, then END
}
