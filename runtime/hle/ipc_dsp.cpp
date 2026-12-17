// The audio service "dsp::DSP" (docs/overnight/040-dsp-load.md, 041-dsp-pipe.md). Command
// headers: docs/reference/DSP Services - 3dbrew.html; request and reply of each command: its
// own saved page, DSP_<command> - 3dbrew.html. The DSP's firmware is never run (PLAN.md §6.1,
// risk R4): its work on the shared memory is done here, once per audio frame - the voice
// protocol (round 097) and the mixer (round 098, spike S15 round C).
// HLE-STATUS [dsp::DSP] partial: audio frame on the virtual clock (D23); mix 0 and, round 121, the aux buses 1, 2 through structure 8; no DSP effects, no front bypass, stereo only; round 142: the simple and biquad filters; round 135: sleep (pipe state 3, RecvData 1) and wake-up (state 2); FlushDataCache and InvalidateDCache answered 0, nothing to flush (no cache modelled); savestate: stored
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "handles.h"
#include "ipc.h"
#include "state.h"

#include "svc_handlers.h"
#include "threads.h"

namespace {

// LoadComponent was answered: the component counts as loaded (it is answered once).
bool g_loaded = false;

// RegisterInterruptEvents: the game's event for interrupt 2 (pipes), channel 2 (audio). DSP
// keeps one reference, as GSP does to its relay event. SetSemaphore signals it once (A59), the
// scheduler once per audio frame (dsp_audio_frame, A78).
KObject* g_pipe_event = nullptr;

// GetSemaphoreEventHandle: the event of the DSP semaphore, made by the first request. DSP keeps
// one reference; the game gets a handle (ledger A57).
KObject* g_semaphore_event = nullptr;

// DSP memory: 0x80000 bytes at 0x1FF00000, read-write for the application
// (docs/reference/Memory layout - 3dbrew.html). Mapped, zero-filled, when LoadComponent succeeds.
constexpr uint32_t kDspMemory = 0x1FF00000, kDspMemorySize = 0x80000;

// What a started DSP puts on pipe 2: the number of structures, then the DSP address of each, in
// the order of docs/reference/DSP Memory Region - 3dbrew.html. The layout is ours (ledger A58):
// that order inside the first 0x8000-byte area (DSP 0x8000 is 0x1FF50000), each structure as
// large as the bigger of the page's size and what the game's code touches; the table is in
// docs/overnight/041-dsp-pipe.md. The game adds 0x10000 for the second area (0x1FF70000).
constexpr uint16_t kPipeAnswer[16] = {15,     0x8000, 0x8002, 0x8902, 0x8992, 0x8B12,
                                      0x8B70, 0x93B0, 0x94F0, 0x9EF0, 0xA6D0, 0xA800,
                                      0xACCC, 0xB198, 0xB664, 0xBB30};
uint32_t g_pipe_left = 0;      // bytes of kPipeAnswer not read yet (its tail)
bool g_pipe_written = false;   // WriteProcessPipe was answered (it is answered once)
bool g_signal_due = false;     // the next SetSemaphore 0x4000 signals the pipe event (A59)
// Round 135 (D30): the game put the DSP to sleep (pipe state 3) and has not woken it (state 2)
// yet: no audio frame is raised meanwhile (dsp_started). g_reply: the DSP's reply register 0
// holds a value not read yet (RecvDataIsReady, RecvData); the only one is the 1 that answers the
// sleep request.
bool g_asleep = false;
bool g_reply = false;
bool g_memory = false;   // DSP memory is mapped (dsp_memory_map): from the first LoadComponent on

void dsp_memory_map() {
  if (!guest_range_free(kDspMemory, kDspMemorySize)) hle_stop("DSP memory is mapped already");
  void* mapped = mmap(reinterpret_cast<void*>(kDspMemory), kDspMemorySize,
                      PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  if (reinterpret_cast<uintptr_t>(mapped) != kDspMemory) hle_stop("DSP memory mmap failed");
  guest_range_add(kDspMemory, kDspMemorySize, true);
  g_memory = true;
}

// ---- The voice protocol (round 097, spike S15 round A) ----------------------------------------
// docs/reference/DSP Memory Region - 3dbrew.html: two 0x8000-byte areas the DSP alternates
// between, "The frame with the higher count is the current region"; 24 inputs, each with a
// 192-byte input configuration (application → DSP) and a 12-byte input status ("set by the
// DSP"). Offsets of the structures inside an area are our layout (kPipeAnswer, ledger A58):
// DSP address a lies at area + (a - 0x8000) * 2. No samples are made here (the mixer is a later
// round): the DSP keeps each input's state, follows its buffers in time and reports them.
constexpr uint32_t kArea[2] = {0x1FF50000, 0x1FF70000};
constexpr uint32_t kConfigs = (0x8002 - 0x8000) * 2, kConfigSize = 0xC0;
constexpr uint32_t kStatuses = (0x8902 - 0x8000) * 2, kStatusSize = 0xC;
constexpr uint32_t kCoefficients = (0x8992 - 0x8000) * 2, kCoefficientSize = 0x20;
constexpr uint32_t kDspStatus = (0x8B70 - 0x8000) * 2;
constexpr uint32_t kInputs = 24;
constexpr uint32_t kFrameSamples = 160;   // the page: "160 samples per audio frame"

// The dirty flags at configuration +0: a plain 32-bit word the game ORs one mask per setter into
// (ledgers A261-A270, each mask with its setter in build/import/code.elf). Not halfword-swapped:
// the setters load, OR and store it whole, unlike the address fields (A261; A246 invalidated).
constexpr uint32_t kDirtyCoefficients = 1u << 2;    // structure 4 of the input, 0x004A0148
constexpr uint32_t kDirtyActive = 1u << 16;         // +160, 0x004A392C (1) and 0x002BF48C (0)
constexpr uint32_t kDirtyInterpolation = 1u << 17;  // +56, +57, 0x0047DB18
constexpr uint32_t kDirtyRate = 1u << 18;           // +52, 0x0047DB80
constexpr uint32_t kDirtyQueue = 1u << 19;          // +74 and +76 + 20 i, 0x004BACC4
constexpr uint32_t kDirtyFilterEnable = 1u << 22;   // +58, 0x0047DBE0
constexpr uint32_t kDirtySimpleFilter = 1u << 23;   // +60, 0x0047DC38
constexpr uint32_t kDirtyBiquadFilter = 1u << 24;   // +64, 0x0047DC98
constexpr uint32_t kDirtyGains = 7u << 25;          // +4, all three set together, 0x00485994
constexpr uint32_t kDirtySync = 1u << 28;           // +162, 0x004A3980
constexpr uint32_t kDirtyReset = 1u << 29;          // no field: the stop path, 0x004A01BC
constexpr uint32_t kDirtyEmbedded = (1u << 21) | (1u << 30);   // +164-+190, both, 0x004BAE24
constexpr uint32_t kDirtyKnown = kDirtyCoefficients | kDirtyActive | kDirtyInterpolation |
                                 kDirtyRate | kDirtyQueue | kDirtyFilterEnable |
                                 kDirtySimpleFilter | kDirtyBiquadFilter | kDirtyGains |
                                 kDirtySync | kDirtyReset | kDirtyEmbedded;

struct DspBuffer {
  uint32_t address, samples;   // physical address (A247), sample count
  uint8_t adpcm[6];            // the page's AdpcmData
  bool adpcm_given;            // embedded +188 bit 0 "ADPCM updated?", queued +14 (ledger A275)
  bool looping;
  uint16_t id;
  bool pending;                // queued, not yet played
};

struct DspInput {
  // As the game last wrote them. Kept for the mixer round; not read here except rate/active.
  uint8_t active = 0;
  uint16_t sync = 0;
  float rate = 0;
  uint8_t interpolation = 0, polyphase = 0;
  uint16_t filter_enable = 0, format = 0, embedded_flags = 0;
  uint8_t simple_filter[4] = {}, biquad_filter[10] = {}, coefficients[kCoefficientSize] = {};
  float gains[12] = {};
  DspBuffer queue[4] = {};
  // What the DSP plays: the buffer, the position in it (16 fraction bits), what it reports.
  DspBuffer playing = {};
  bool has_buffer = false;
  uint64_t position = 0;
  uint16_t buffer_id = 0;
  bool buffer_id_dirty = false;
  // The mixer's decoder (round 098): the samples of the playing buffer are decoded in order;
  // cur is sample `decoded` of it, prev the one before it (across a buffer's end the last of the
  // previous buffer; 0 at a voice's start); data is the buffer's virtual address once checked.
  int64_t decoded = -1;
  int32_t cur = 0, prev = 0;
  int32_t hist1 = 0, hist2 = 0;   // the ADPCM decoder's y[n-1], y[n-2]
  const uint8_t* data = nullptr;
  // The filters' histories (round 142, dsp_filter): the simple filter's y[n-1]; the biquad's
  // x[n-1], x[n-2], y[n-1], y[n-2].
  int32_t simple_y1 = 0;
  int32_t biquad_x1 = 0, biquad_x2 = 0, biquad_y1 = 0, biquad_y2 = 0;
};
DspInput g_inputs[kInputs];
// OKARINA_DSP_TRACE in the environment (any value): a line on stderr for each input whose
// configuration starts, stops, queues or (de)activates it ("dsptrace"), its gains after they or
// its buffer changed ("dspgain"), and once every 205 audio frames, about a second, the inputs
// playing ("dspbusy"). For finding which sounds the game starts and how loud; off, it changes
// nothing (docs/architecture/07-audio.md, "Tracing the voices").
uint32_t g_trace_frame = 0;   // audio frames run by dsp_voices_frame
int g_trace = -1;
bool dsp_trace() {
  if (g_trace < 0) g_trace = getenv("OKARINA_DSP_TRACE") != nullptr;
  return g_trace == 1;
}

// The game stores each u32 of the configuration's buffer fields with its halfwords swapped
// (`ror #16` before the store: 0x004BAF10, 0x004BAF20 embedded, 0x004BADBC, 0x004BADC8 queue)
// and reads the status position the same way (0x004A05C8); ledger A266, which corrects A246.
uint32_t dsp_swapped(const uint8_t* p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return (v >> 16) | (v << 16);
}

void dsp_buffer_read(DspBuffer* b, const uint8_t* p) {   // the page's Buffer, 20 bytes
  b->address = dsp_swapped(p);
  b->samples = dsp_swapped(p + 4);
  memcpy(b->adpcm, p + 8, 6);
  b->adpcm_given = p[14] != 0;   // the page: +14 "ADPCM data dirty?"
  b->looping = p[15] != 0;
  memcpy(&b->id, p + 16, 2);
  b->pending = true;
}

// ---- The mixer (round 098, spike S15 round C) ----------------------------------------------
// Each audio frame every enabled input is decoded, resampled by its rate, weighted by its mix-0
// gains and summed into one stereo frame of 160 samples, which the master volume scales and
// which is saturated to s16 (docs/reviews/191-round-098-dsp-mixer.md).
//
// The buffer format (docs/reference/DSP Memory Region - 3dbrew.html, "Format"): bits 0-1 the
// channels "0,1,3 = mono; 2 = stereo", bits 2-3 the codec "0:PCM8; 1:PCM16; 2:ADPCM", bit 5
// "Fade". Mono PCM8, PCM16 and ADPCM are mixed; everything else stops by name (ledger A248).
constexpr uint16_t kCodecPcm8 = 0, kCodecPcm16 = 1, kCodecAdpcm = 2;
uint16_t dsp_codec(const DspInput& in) { return (in.format >> 2) & 3; }

// The physical FCRAM range the game's buffer addresses lie in, and its virtual address: FCRAM
// physical 0x20000000 is the linear heap's virtual 0x14000000 (ledger A247).
constexpr uint32_t kFcram = 0x20000000, kFcramSize = 0x08000000, kFcramToVirtual = 0x0C000000;

// The bytes a buffer of n samples takes: PCM8 one per sample, PCM16 two; DSP ADPCM frames of 8
// bytes, "a one-byte header, then has 7 bytes (or 14 samples) of audio data" (docs/reference/
// DSP (File Format) - Retro Modding Wiki.html, "ADPCM Data"; ledger A271).
uint64_t dsp_buffer_bytes(uint16_t codec, uint32_t samples) {
  if (codec == kCodecPcm8) return samples;
  if (codec == kCodecPcm16) return uint64_t(samples) * 2;
  return (uint64_t(samples) + 13) / 14 * 8;
}

// A buffer starts playing at its sample 0: nothing of it is decoded yet. With its ADPCM data
// given (+188 bit 0 for the embedded buffer, +14 for a queued one) the ADPCM history is that
// data's y[n-1] and y[n-2] (the page's AdpcmData +2, +4); without it the history runs on from
// the samples before (ledger A275).
void dsp_buffer_begin(DspInput& in) {
  in.decoded = -1;
  in.data = nullptr;
  if (dsp_codec(in) == kCodecAdpcm && in.playing.adpcm_given) {
    int16_t y1, y2;
    memcpy(&y1, in.playing.adpcm + 2, 2);
    memcpy(&y2, in.playing.adpcm + 4, 2);
    in.hist1 = y1;
    in.hist2 = y2;
  }
}

// The next sample of the playing buffer, in order (sample decoded + 1).
int32_t dsp_decode_next(DspInput& in, uint32_t i) {
  const uint16_t codec = dsp_codec(in);
  if (in.data == nullptr) {   // checked once per buffer start: the whole buffer is guest memory
    const uint32_t a = in.playing.address;
    const uint64_t bytes = dsp_buffer_bytes(codec, in.playing.samples);
    if (a < kFcram || bytes > kFcram + kFcramSize - uint64_t(a) ||
        !guest_range_ok(a - kFcramToVirtual, uint32_t(bytes)))
      hle_stop("DSP input %u: buffer at physical 0x%08x of %u samples is not in guest memory",
               unsigned(i), unsigned(a), unsigned(in.playing.samples));
    in.data = reinterpret_cast<const uint8_t*>(a - kFcramToVirtual);
  }
  const uint32_t n = uint32_t(in.decoded + 1);
  if (codec == kCodecPcm8) return int32_t(int8_t(in.data[n])) * 256;   // ledger A272
  if (codec == kCodecPcm16) {
    int16_t v;
    memcpy(&v, in.data + 2 * n, 2);   // little-endian like the CPU (AGENTS.md §1)
    return v;
  }
  // DSP ADPCM is the GameCube's (docs/reference/channel.h - libctru documentation.html: codec 2
  // "DSPADPCM (GameCube format)"), whose rule is docs/reference/DSP (File Format) - Retro
  // Modding Wiki.html ("ADPCM Data" and its example decoding function): per 8-byte frame, the
  // header's "bottom 4 bits are the scale value, and the top 4 bits are the coefficient index";
  // scale = 1 << (header & 0xF); the
  // coefficients are "8 pairs of signed 16-bit values" (here the input's structure 4, the page
  // DSP Memory Region's "s5.11[16]"); per byte the high nibble first, each a signed 4-bit value;
  // sample = clamp((nibble * scale << 11) + 1024 + coef1 * hist1 + coef2 * hist2) >> 11), then
  // hist2 = hist1, hist1 = sample (ledger A271). 64-bit sums: two s16 products can pass 2^31.
  const uint8_t* frame = in.data + (n / 14) * 8;
  const uint32_t k = n % 14;
  const uint32_t header = frame[0], index = header >> 4;
  if (index >= 8)
    hle_stop("DSP input %u: ADPCM frame header 0x%02x names coefficient pair %u", unsigned(i),
             unsigned(header), unsigned(index));
  const uint32_t byte = frame[1 + k / 2];
  const int32_t nibble = int32_t((k % 2 == 0 ? byte >> 4 : byte) & 0xF);
  const int32_t signed_nibble = nibble >= 8 ? nibble - 16 : nibble;
  int16_t c1, c2;
  memcpy(&c1, in.coefficients + index * 4, 2);
  memcpy(&c2, in.coefficients + index * 4 + 2, 2);
  int64_t v = (int64_t(signed_nibble) * (int64_t(1) << (header & 0xF)) * 2048 + 1024 +
               int64_t(c1) * in.hist1 + int64_t(c2) * in.hist2) >> 11;
  if (v < -32768) v = -32768;
  if (v > 32767) v = 32767;
  in.hist2 = in.hist1;
  in.hist1 = int32_t(v);
  return int32_t(v);
}

// Decode on to sample n of the playing buffer (n < its sample count).
void dsp_decode_to(DspInput& in, uint32_t i, uint32_t n) {
  while (in.decoded < int64_t(n)) {
    in.prev = in.cur;
    in.cur = dsp_decode_next(in, i);
    ++in.decoded;
  }
}

// ---- The filters (round 142) ------------------------------------------------------------------
// docs/reference/DSP Memory Region - 3dbrew.html: input configuration +58 "bit[0]: Simple Filter
// enabled, bit[1]: Biquadratic Filter enabled"; +60 the Simple Filter, "One pole normalized
// recursive linear filter", "a standard single-pole filter", two s1.15: +0 b0, +2 "a1
// (negated)"; +64 the Biquad Filter, "Two poles two zeros normalized recursive linear filter",
// five s2.14: +0 "a2 (negated)", +2 "a1 (negated)", +4 b2, +6 b1, +8 b0. Normalized means a0 = 1,
// and the normalized biquad's difference equation is y[n] = b0 x[n] + b1 x[n-1] + b2 x[n-2]
// - a1 y[n-1] - a2 y[n-2] (docs/reference/Digital biquad filter - Wikipedia.txt, "Direct form
// 1"); the one pole is its first-order case y[n] = b0 x[n] - a1 y[n-1] (the RC low-pass of
// docs/reference/Low-pass filter - Wikipedia.txt, y[i] = alpha x[i] + (1 - alpha) y[i-1], is
// b0 = alpha, a1 = alpha - 1). The DSP holds -a1 and -a2, so it adds those terms. The game's own
// values agree with that reading: in the water (owner's save, round 142, docs/input/swim.input)
// it enables the simple filter alone with b0 near 0.15 and -a1 summing with it to 32767, so a
// low-pass of gain b0 / (1 - (-a1)) = 1.0 at 0 Hz; read with the opposite sign the gain would be
// below 0.1.
// ASSUMPTION: the filters run on the input's resampled samples (the rate of the output, after
// the interpolation, before the gains), in integer arithmetic: the products summed exactly,
// shifted right arithmetically by the fraction bits (15, 14; rounds toward minus infinity) and
// saturated to s16, which is also the history kept; flips if a recording of Azahar's sound at
// the same moment (D29) differs by more than that rounding.
// ASSUMPTION: with both enabled the simple filter runs first, then the biquad (the page's
// order); flips if such a recording shows the other order (only rounding tells them apart).
// ASSUMPTION: the histories are zero when a voice starts (a new embedded buffer, the stop
// path's reset flag) and are kept otherwise, also while a filter is disabled or its
// coefficients change; flips if such a recording shows a click or decay the rule does not make.
void dsp_filter_clear(DspInput& in) {
  in.simple_y1 = in.biquad_x1 = in.biquad_x2 = in.biquad_y1 = in.biquad_y2 = 0;
}

int32_t dsp_sat16(int64_t v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : int32_t(v); }

int32_t dsp_filter(DspInput& in, int32_t x) {
  if (in.filter_enable & 1) {
    int16_t b0, a1n;
    memcpy(&b0, in.simple_filter, 2);
    memcpy(&a1n, in.simple_filter + 2, 2);
    x = dsp_sat16((int64_t(b0) * x + int64_t(a1n) * in.simple_y1) >> 15);
    in.simple_y1 = x;
  }
  if (in.filter_enable & 2) {
    int16_t a2n, a1n, b2, b1, b0;
    memcpy(&a2n, in.biquad_filter, 2);
    memcpy(&a1n, in.biquad_filter + 2, 2);
    memcpy(&b2, in.biquad_filter + 4, 2);
    memcpy(&b1, in.biquad_filter + 6, 2);
    memcpy(&b0, in.biquad_filter + 8, 2);
    const int32_t y = dsp_sat16((int64_t(b0) * x + int64_t(b1) * in.biquad_x1 +
                                 int64_t(b2) * in.biquad_x2 + int64_t(a1n) * in.biquad_y1 +
                                 int64_t(a2n) * in.biquad_y2) >> 14);
    in.biquad_x2 = in.biquad_x1;
    in.biquad_x1 = x;
    in.biquad_y2 = in.biquad_y1;
    in.biquad_y1 = y;
    x = y;
  }
  return x;
}

// Apply the fields one input's dirty flags name, then clear the flags and the queue's dirty
// bitmap: the game only ORs into both and never clears them (ledger A261; with them left set,
// every start reappears two frames later, A250 invalidated).
void dsp_input_apply(uint32_t i, uint8_t* c, const uint8_t* coefficients) {
  DspInput& in = g_inputs[i];
  uint32_t dirty;
  memcpy(&dirty, c, 4);
  if (dirty == 0) return;
  if ((dirty & ~kDirtyKnown) != 0)
    hle_stop("DSP input %u: dirty flags 0x%08x name no field the game's setters write",
             unsigned(i), unsigned(dirty & ~kDirtyKnown));
  if ((dirty & kDirtyEmbedded) != 0 && (dirty & kDirtyEmbedded) != kDirtyEmbedded)
    hle_stop("DSP input %u: embedded-buffer dirty flags 0x%08x, not both", unsigned(i),
             unsigned(dirty & kDirtyEmbedded));
  if ((dirty & kDirtyGains) != 0 && (dirty & kDirtyGains) != kDirtyGains)
    hle_stop("DSP input %u: gain dirty flags 0x%08x, not all three", unsigned(i),
             unsigned(dirty & kDirtyGains));
  if (dsp_trace() && (dirty & (kDirtyReset | kDirtyEmbedded | kDirtyActive | kDirtyQueue)))
    fprintf(stderr,
            "dsptrace %u in %u dirty %08x active %u->%u had %u reset %u emb %08x n %u fmt %04x "
            "q %u\n",
            unsigned(g_trace_frame), unsigned(i), unsigned(dirty), unsigned(in.active),
            unsigned(c[160]), unsigned(in.has_buffer), unsigned((dirty & kDirtyReset) != 0),
            (dirty & kDirtyEmbedded) ? unsigned(dsp_swapped(c + 172)) : 0u,
            (dirty & kDirtyEmbedded) ? unsigned(dsp_swapped(c + 176)) : 0u,
            unsigned(c[180] | c[181] << 8), unsigned((dirty & kDirtyQueue) ? c[74] : 0));
  // The stop path's flag (0x002C01E8-0x002C0210: active 0, then this bit; the pause path sets
  // active 0 alone): the input's buffers are forgotten (ledger A270).
  if (dirty & kDirtyReset) {
    in.has_buffer = false;
    in.position = 0;
    for (DspBuffer& q : in.queue) q.pending = false;
    dsp_filter_clear(in);
  }
  if (dirty & kDirtyCoefficients) memcpy(in.coefficients, coefficients, kCoefficientSize);
  if (dirty & kDirtyEmbedded) {   // +164 position, +172 address, +176 count, +180-+190
    const uint32_t start = dsp_swapped(c + 164);
    if (start != 0)   // 0x004BAF84 stores 0; any other start is not seen
      hle_stop("DSP input %u: embedded buffer starts at sample %u", unsigned(i),
               unsigned(start));
    in.playing.address = dsp_swapped(c + 172);
    in.playing.samples = dsp_swapped(c + 176);
    memcpy(&in.format, c + 180, 2);
    memcpy(in.playing.adpcm, c + 182, 6);
    memcpy(&in.embedded_flags, c + 188, 2);
    in.playing.looping = (in.embedded_flags & 2) != 0;   // the page: bit[1] "Is looping?"
    in.playing.adpcm_given = (in.embedded_flags & 1) != 0;   // bit[0] "ADPCM updated?"
    memcpy(&in.playing.id, c + 190, 2);
    in.playing.pending = false;
    if (in.playing.samples == 0)
      hle_stop("DSP input %u: embedded buffer of 0 samples", unsigned(i));
    in.has_buffer = true;
    in.position = 0;
    in.cur = in.prev = in.hist1 = in.hist2 = 0;   // a new list: no history (ledger A275)
    dsp_filter_clear(in);                         // nor of its filters (round 142)
    dsp_buffer_begin(in);
    in.buffer_id = in.playing.id;   // the first buffer: no buffer-id flag (the page)
    for (DspBuffer& q : in.queue) q.pending = false;   // a new embedded buffer starts a new list
  }
  if (dirty & kDirtyQueue) {      // +74 the bitmap of new entries, +76 + 20 j the entries
    uint16_t bitmap;
    memcpy(&bitmap, c + 74, 2);
    if (bitmap == 0 || bitmap > 0xF)
      hle_stop("DSP input %u: buffer queue bitmap 0x%x", unsigned(i), unsigned(bitmap));
    for (uint32_t j = 0; j < 4; ++j)
      if (bitmap & (1u << j)) {
        dsp_buffer_read(&in.queue[j], c + 76 + 20 * j);
        if (in.queue[j].samples == 0)
          hle_stop("DSP input %u: queued buffer of 0 samples", unsigned(i));
      }
    memset(c + 74, 0, 2);
  }
  if (dirty & kDirtyRate) memcpy(&in.rate, c + 52, 4);
  if (dirty & kDirtyInterpolation) {
    in.interpolation = c[56];
    in.polyphase = c[57];
  }
  if (dirty & kDirtyFilterEnable) memcpy(&in.filter_enable, c + 58, 2);
  if (dirty & kDirtySimpleFilter) memcpy(in.simple_filter, c + 60, 4);
  if (dirty & kDirtyBiquadFilter) memcpy(in.biquad_filter, c + 64, 10);
  if (dirty & kDirtyGains) memcpy(in.gains, c + 4, 48);
  if (dirty & kDirtySync) memcpy(&in.sync, c + 162, 2);
  if (dirty & kDirtyActive) in.active = c[160];   // the game writes the low byte (0x004A3968)
  if (dsp_trace() && (dirty & (kDirtyGains | kDirtyEmbedded)))
    fprintf(stderr, "dspgain %u in %u addr %08x gain %.4f %.4f %.4f %.4f aux %.4f %.4f\n",
            unsigned(g_trace_frame), unsigned(i), unsigned(in.playing.address),
            double(in.gains[0]), double(in.gains[1]), double(in.gains[2]), double(in.gains[3]),
            double(in.gains[4]), double(in.gains[8]));
  memset(c, 0, 4);
}

// Past the playing buffer's end, move on: round again if it loops, else to the queued buffer
// with the next id, else the input ends (ledgers A263-A265). The buffer left is decoded to its
// end first, so that the next one's history follows on from it (A275). False once it ended.
bool dsp_input_next(DspInput& in, uint32_t i, uint32_t* turns) {
  while ((in.position >> 16) >= in.playing.samples) {
    if (*turns == 64) hle_stop("DSP input %u: 64 buffer ends in one audio frame", unsigned(i));
    ++*turns;
    dsp_decode_to(in, i, in.playing.samples - 1);
    in.position -= uint64_t(in.playing.samples) << 16;
    if (in.playing.looping) {
      dsp_buffer_begin(in);
      continue;
    }
    DspBuffer* next = nullptr;
    for (DspBuffer& q : in.queue)   // the lowest id after the one playing, modulo 2^16
      if (q.pending && (next == nullptr || uint16_t(q.id - in.playing.id) <
                                               uint16_t(next->id - in.playing.id)))
        next = &q;
    if (next == nullptr) {
      // The last buffer ended: id 0, flagged. The game takes a buffer off its list only when the
      // flag is set and the id reported is another one (0x004A05D4, 0x004A3C8C-0x004A3D20), and
      // its own ids skip 0 (0x004A0704), so 0 ends them all. Without it a sound that waits for
      // its sample's end never ended: two of them filled the voice player (at most 2 sounds) and
      // Link fell silent (open point 20, recording 20261217-173622, L at frame 34514).
      // ASSUMPTION: the DSP reports 0 with the flag here; flips if a 3DS is seen to report the
      // last buffer's id, or no flag, after its end.
      in.has_buffer = false;
      in.position = 0;
      in.buffer_id = 0;
      in.buffer_id_dirty = true;
      return false;
    }
    next->pending = false;
    in.playing = *next;
    in.buffer_id = next->id;
    in.buffer_id_dirty = true;   // "set to 1 when buffer (after the first) starts playing"
    dsp_buffer_begin(in);
  }
  return true;
}

// What the mixer does not do stops by name when an enabled input asks for it (S15, ledgers
// A248, A280): a stereo buffer, IMA or an unnamed codec, fade (bit 5), any format bit above 5,
// a filter-enable bit the page does not name (round 142: bits 0 and 1 are the filters), an
// interpolation mode other than 0, a mix-0 gain that is not a finite number.
// Format bit 4 is mixed as if it were clear: docs/reference/channel.h - libctru
// documentation.html names it "Front bypass" (NDSP_FRONT_BYPASS = BIT(4)) without saying what
// it does; the game sets it on voices from the new game on (ledger A279).
void dsp_input_check(const DspInput& in, uint32_t i) {
  const uint16_t channels = in.format & 3, codec = dsp_codec(in);
  if (channels == 2 || codec == 3 || (in.format & ~0x1Fu) != 0)
    hle_stop("DSP input %u: buffer format 0x%04x (only mono PCM8, PCM16 and ADPCM are mixed)",
             unsigned(i), unsigned(in.format));
  if ((in.filter_enable & ~3u) != 0)
    hle_stop("DSP input %u: filter enable 0x%x (the page names bits 0 and 1 only)", unsigned(i),
             unsigned(in.filter_enable));
  // The page names the mode and the polyphase select without their filters; the game uses mode
  // 0 with polyphase 1 or 2 (A248). Both are mixed with linear interpolation (ledger A274).
  if (in.interpolation != 0)
    hle_stop("DSP input %u: interpolation mode %u", unsigned(i), unsigned(in.interpolation));
  for (uint32_t k = 0; k < 4; ++k)
    if (!(in.gains[k] >= -1e30f && in.gains[k] <= 1e30f))   // NaN fails both
      hle_stop("DSP input %u: mix-0 gain %u is %g", unsigned(i), unsigned(k),
               double(in.gains[k]));
}

// One audio frame of an enabled input: 160 output samples. The input moves through its buffer
// by d = 160 × rate samples (16 fraction bits, truncated: ledger A264, as in round 097); output
// sample k is taken at the frame's start + d × k / 160, so that the frame ends exactly where
// A264's status position says. At a position of n + f (f the fraction) the sample is the linear
// interpolation from sample n - 1 to sample n by f (ledger A274), weighted by the mix-0 gains:
// the page's input gain f32[3][2][2] holds "three sets of 4 audio channels (two left, two
// right)", its intermediate sample orders them Left A, Right A, Left B, Right B; left = A + B
// (ledger A273). Round 121: mixes 1 and 2 (gains 4-7, 8-11, in the same channel order) feed the
// aux buses 0 and 1 while the game has the bus enabled (g_aux_on, dsp_aux_frame), planar: bus
// k's channel c is aux[k][c][0..159].
constexpr uint32_t kAuxChannels = 4;
bool g_aux_on[2] = {};
void dsp_input_play(uint32_t i, double* mix, double (*aux)[kAuxChannels][kFrameSamples]) {
  DspInput& in = g_inputs[i];
  in.buffer_id_dirty = false;
  if (!in.active || !in.has_buffer) return;
  if (!(in.rate >= 0.0f && in.rate <= 64.0f))   // NaN fails both
    hle_stop("DSP input %u: rate multiplier %g", unsigned(i), double(in.rate));
  dsp_input_check(in, i);
  const uint64_t d = uint64_t(double(in.rate) * kFrameSamples * 65536.0);
  const double left = double(in.gains[0]) + double(in.gains[2]);
  const double right = double(in.gains[1]) + double(in.gains[3]);
  double send[2][kAuxChannels] = {};
  for (uint32_t k = 0; k < 2; ++k) {
    if (!g_aux_on[k]) continue;
    for (uint32_t c = 0; c < kAuxChannels; ++c) {
      const float g = in.gains[4 + 4 * k + c];
      if (!(g >= -1e30f && g <= 1e30f))   // NaN fails both
        hle_stop("DSP input %u: mix-%u gain %u is %g", unsigned(i), unsigned(k + 1), unsigned(c),
                 double(g));
      send[k][c] = double(g);
    }
  }
  uint32_t turns = 0;
  uint64_t moved = 0;
  for (uint32_t k = 0; k <= kFrameSamples; ++k) {
    const uint64_t to = d * k / kFrameSamples;
    in.position += to - moved;
    moved = to;
    if (!dsp_input_next(in, i, &turns)) return;   // ended: the rest of the frame is silent
    if (k == kFrameSamples) return;
    dsp_decode_to(in, i, uint32_t(in.position >> 16));
    const int64_t f = int64_t(in.position & 0xFFFF);
    const int32_t s = dsp_filter(in, in.prev + int32_t((int64_t(in.cur - in.prev) * f) >> 16));
    mix[2 * k] += double(s) * left;
    mix[2 * k + 1] += double(s) * right;
    for (uint32_t b = 0; b < 2; ++b)
      if (g_aux_on[b])
        for (uint32_t c = 0; c < kAuxChannels; ++c) aux[b][c][k] += double(s) * send[b][c];
  }
}

// The input status the page gives, written into both areas, a design choice: the game reads it
// from one of them, chosen by a flag of its own (0x002C336C-0x002C337C: the current region if the
// byte at 0x005B76DD is 0, the other area if not; it was 1 in the S15 runs), and nothing of the
// game reads or writes the input status of the other area.
void dsp_status_write() {
  for (uint32_t i = 0; i < kInputs; ++i) {
    const DspInput& in = g_inputs[i];
    uint8_t s[kStatusSize] = {};
    s[0] = in.active && in.has_buffer ? 1 : 0;               // "Input Enabled?"
    s[1] = in.buffer_id_dirty ? 1 : 0;                       // "Dirty flag for buffer id"
    memcpy(s + 2, &in.sync, 2);                              // "Sync count"
    const uint32_t pos = in.has_buffer ? uint32_t(in.position >> 16) : 0;
    const uint32_t swapped = (pos >> 16) | (pos << 16);      // read with ror #16, 0x004A05C8
    memcpy(s + 4, &swapped, 4);                              // "Position (number of samples)"
    memcpy(s + 8, &in.buffer_id, 2);                         // "Buffer id"
    for (uint32_t a : kArea)
      memcpy(reinterpret_cast<void*>(a + kStatuses + i * kStatusSize), s, kStatusSize);
  }
  // DSP status +2, "Number of dropped frames": none are. The game adds it up each frame
  // (0x004A010C, from 0x00497910); its other fields are "?" on the page and are not written.
  for (uint32_t a : kArea) memset(reinterpret_cast<void*>(a + kDspStatus + 2), 0, 2);
}

// The DSP configuration (structure 5): the page gives no layout. Its dirty word at +0 is a plain
// u32 the game's setters OR their masks into, as the input configuration's (setters 0x002D37C0,
// 0x002E1DF4-0x002E2330, 0x00453E2C-0x00453ED0, each `ldr`/`orr`/`str`). Two fields are read:
// - bit 16, the f32 at +4 (0x002D37C0, its bit 0 stored `ror #16`): the master volume (A277);
// - bit 26, the u16 at +22 (0x002E1DF4): the sound output mode cfg gives the game (A61); only
//   stereo, 1, is mixed.
// The DSP clears those two bits once applied (like A261); the game's other bits are left alone.
constexpr uint32_t kDspConfig = (0x8B12 - 0x8000) * 2;
constexpr uint32_t kConfigDirtyMasterVolume = 1u << 16, kConfigDirtyOutputMode = 1u << 26;
float g_master_volume = 0;
bool g_master_volume_set = false;
// Round 121, the aux buses (ledger A362), from the game's setters of structure 5:
// - bits 24, 25, the f32 at +8, +12: aux 0's and 1's volume, through 0x002D37C0's mask bits 8, 9
//   (`tst r4, #256` / `#512`, `vstrne s0, [r1, #4]` / `#8` with r1 = structure + 4; the mask is
//   ORed `ror #16`), sent by 0x002E2134 with the bus number. docs/reference/ndsp.h - libctru
//   documentation.html names the call "Sets the volume of an auxiliary output".
// - bits 8, 9, the u16 at +40, +42: the bus enabled, by 0x002E1E3C (`strh r6, [r1, #36]` with
//   r1 = structure + 4 + 2 × bus; `orr #256` / `#512`), which 0x002E2010 sends with 1 when it
//   stores a callback for the bus (the page above: ndspAuxSetEnable, ndspAuxSetCallback).
// - bits 6, 7, the u16 at +36, +38, by 0x002E1FA4 (`strh r6, [r1, #32]`, `orr #64` / `#128`):
//   the page's "front bypass" of an aux output (ndspAuxSetFrontBypass) by its place among these
//   setters; what it does is on no page, so anything but 0 stops by name.
// - bits 12, 13, a 52-byte block per bus at +84, by 0x002E21EC: the DSP's own effects (the page
//   DSP Memory Region names a delay and a reverb in this structure without a layout). Its u16 at
//   +0 is ORed with the caller's mask of the fields it sends (`orr r2, r2, r3`, `strh r2, [r0,
//   #80]`): bit 0 the u16 at +2, bit 1 five words at +8, bit 2 the u16 at +6 and twelve at +28.
//   The game sends only the u16 at +2, as 0; any byte after the mask that is not 0 stops by
//   name.
float g_aux_volume[2] = {};
constexpr uint32_t kConfigDirtyAux = (3u << 6) | (3u << 8) | (3u << 12) | (3u << 24);

void dsp_config_apply(uint8_t* c) {
  uint32_t dirty;
  memcpy(&dirty, c, 4);
  if (dirty & kConfigDirtyMasterVolume) {
    memcpy(&g_master_volume, c + 4, 4);
    if (!(g_master_volume >= 0.0f && g_master_volume <= 64.0f))   // NaN fails both
      hle_stop("DSP master volume %g", double(g_master_volume));
    g_master_volume_set = true;
  }
  if (dirty & kConfigDirtyOutputMode) {
    uint16_t mode;
    memcpy(&mode, c + 22, 2);
    if (mode != 1)   // cfg's "mono=0, stereo=1, surround=2" (A61)
      hle_stop("DSP output mode %u (only stereo is mixed)", unsigned(mode));
  }
  for (uint32_t k = 0; k < 2; ++k) {
    if (dirty & (1u << (24 + k))) {
      memcpy(&g_aux_volume[k], c + 8 + 4 * k, 4);
      if (!(g_aux_volume[k] >= 0.0f && g_aux_volume[k] <= 64.0f))   // NaN fails both
        hle_stop("DSP aux %u volume %g", unsigned(k), double(g_aux_volume[k]));
    }
    if (dirty & (1u << (8 + k))) {
      uint16_t on;
      memcpy(&on, c + 40 + 2 * k, 2);
      if (on > 1) hle_stop("DSP aux %u enable %u", unsigned(k), unsigned(on));
      g_aux_on[k] = on == 1;
    }
    if (dirty & (1u << (6 + k))) {
      uint16_t bypass;
      memcpy(&bypass, c + 36 + 2 * k, 2);
      if (bypass != 0)
        hle_stop("DSP aux %u front bypass %u (no page says what it does)", unsigned(k),
                 unsigned(bypass));
    }
    if (dirty & (1u << (12 + k))) {
      for (uint32_t b = 2; b < 52; ++b)
        if (c[84 + 52 * k + b] != 0)
          hle_stop("DSP aux %u effect block byte %u is 0x%02x (the DSP's effects are not made)",
                   unsigned(k), unsigned(b), unsigned(c[84 + 52 * k + b]));
    }
  }
  dirty &= ~(kConfigDirtyMasterVolume | kConfigDirtyOutputMode | kConfigDirtyAux);
  memcpy(c, &dirty, 4);
}

// The audio frame the mixer made: 160 stereo s16 samples, interleaved left, right.
int16_t g_frame_out[2 * kFrameSamples];

// Round 121, the aux buses (ledger A362). Structure 8, "Intermediate mix samples", is "Read/
// Write. PCM32. Also serves an aux function, allowing the ARM11 to apply custom effects to audio"
// (docs/reference/DSP Memory Region - 3dbrew.html), 5120 bytes: two buses of 4 channels of 160
// s32. The layout is the game's, not the page's interleaved IntermediateSample: an impulse put
// into one word comes back from the game's effect spread along the adjacent words (round 119's
// probe; round 121's: word 10 of bus 0 returns at words 10-20, 13 and more frames later), so a
// channel's 160 samples are adjacent; and the page ndsp.h hands an aux callback "nsamples" and
// "void *samples[4]". The game rewrites, in place, structure 8 of the area that is current at
// the next audio frame (round 121's probe: markers in both areas, only that one rewritten, words
// 0-319 of bus 0; the impulse is taken from there). So each frame, for each enabled bus, the
// samples there now (the game's effect output) are mixed into the output by the bus's volume,
// left = channel 0 + channel 2, right = 1 + 3 (as mix 0, A273), and this frame's bus goes into
// structure 8 of the other area, for the game to work on before that area is current: a frame
// of latency on the effects. ASSUMPTION: the returned bus is added to mix 0 before the master
// volume, its samples in the s16 scale of mix 0 (the game's effects are linear: an impulse 100
// times larger came back 100 times larger, unclamped); flips if the owner hears the effects too
// loud or too soft against the dry sound, or a page gives the DSP's order.
constexpr uint32_t kIntermediate = (0x94F0 - 0x8000) * 2;
void dsp_aux_frame(uint32_t cur, const double (*aux)[kAuxChannels][kFrameSamples], double* mix) {
  const uint32_t next = cur == kArea[0] ? kArea[1] : kArea[0];
  for (uint32_t k = 0; k < 2; ++k) {
    if (!g_aux_on[k]) continue;
    const uint32_t at = k * kAuxChannels * kFrameSamples * 4;
    const uint8_t* back = reinterpret_cast<const uint8_t*>(cur + kIntermediate + at);
    uint8_t* out = reinterpret_cast<uint8_t*>(next + kIntermediate + at);
    for (uint32_t c = 0; c < kAuxChannels; ++c)
      for (uint32_t j = 0; j < kFrameSamples; ++j) {
        int32_t r;
        memcpy(&r, back + 4 * (c * kFrameSamples + j), 4);
        mix[2 * j + (c & 1)] += double(r) * double(g_aux_volume[k]);
        const double v = aux[k][c][j];
        const int32_t w = v >= 2147483647.0 ? INT32_MAX : v <= -2147483648.0 ? INT32_MIN : int32_t(v);
        memcpy(out + 4 * (c * kFrameSamples + j), &w, 4);
      }
  }
}

// The sum of every input, scaled by the master volume and saturated to s16: past 32767 or
// -32768 the sample stays there (ledger A278); inside, it is truncated toward zero.
void dsp_output(const double* mix) {
  for (uint32_t j = 0; j < 2 * kFrameSamples; ++j) {
    const double v = mix[j] * double(g_master_volume);
    g_frame_out[j] = v >= 32767.0 ? int16_t(32767) : v <= -32768.0 ? int16_t(-32768) : int16_t(v);
  }
}

void dsp_voices_frame() {
  ++g_trace_frame;
  double mix[2 * kFrameSamples] = {};
  uint16_t count[2];
  for (uint32_t k = 0; k < 2; ++k) memcpy(&count[k], reinterpret_cast<void*>(kArea[k]), 2);
  if (count[0] == count[1]) {   // neither area written yet: no current region, silence
    dsp_output(mix);
    return;
  }
  // "The frame with the higher count is the current region"; the game's u16 count wraps
  // (0x002C3354-0x002C3368), so higher is taken modulo 2^16.
  const uint32_t cur = int16_t(uint16_t(count[0] - count[1])) > 0 ? kArea[0] : kArea[1];
  dsp_config_apply(reinterpret_cast<uint8_t*>(cur + kDspConfig));
  static double aux[2][kAuxChannels][kFrameSamples];
  memset(aux, 0, sizeof aux);
  for (uint32_t i = 0; i < kInputs; ++i) {
    dsp_input_apply(i, reinterpret_cast<uint8_t*>(cur + kConfigs + i * kConfigSize),
                    reinterpret_cast<const uint8_t*>(cur + kCoefficients + i * kCoefficientSize));
    DspInput& in = g_inputs[i];
    if (in.active && in.has_buffer && !g_master_volume_set)
      hle_stop("DSP input %u plays before the master volume is set", unsigned(i));
    dsp_input_play(i, mix, aux);
  }
  dsp_aux_frame(cur, aux, mix);
  dsp_output(mix);
  dsp_status_write();
  if (dsp_trace() && g_trace_frame % 205 == 0) {
    uint32_t on = 0, loop = 0, act = 0;
    char ids[24 * 12] = {};
    size_t o = 0;
    for (uint32_t i = 0; i < kInputs; ++i) {
      const DspInput& in = g_inputs[i];
      act += in.active;
      if (in.active && in.has_buffer) {
        ++on;
        loop += in.playing.looping;
        o += snprintf(ids + o, sizeof ids - o, " %u:%08x%s", unsigned(i),
                      unsigned(in.playing.address), in.playing.looping ? "L" : "");
      }
    }
    fprintf(stderr, "dspbusy %u active %u playing %u looping %u%s\n", unsigned(g_trace_frame),
            unsigned(act), unsigned(on), unsigned(loop), ids);
  }
}

// --audio-out: a WAV file (RIFF, "fmt " PCM, 2 channels, 32728 Hz, 16 bits; then "data"),
// each audio frame appended as it is made. The two sizes in the header are rewritten after each
// frame, so the file is whole whenever the process ends (STOP, END, ExitProcess, a kill).
// 32728 Hz: docs/reference/Hardware - 3dbrew.html, "24ch 32728Hz sampling rates".
constexpr uint32_t kSampleRate = 32728;
int g_audio_fd = -1;
uint32_t g_audio_bytes = 0;

void dsp_audio_out_frame() {
  if (g_audio_fd < 0) return;
  constexpr uint32_t n = sizeof g_frame_out;
  if (g_audio_bytes > 0x7FFFFFFFu - n) hle_stop("--audio-out: the WAV file is full (2 GB)");
  g_audio_bytes += n;
  const uint32_t riff = 36 + g_audio_bytes;
  if (write(g_audio_fd, g_frame_out, n) != ssize_t(n) ||
      pwrite(g_audio_fd, &riff, 4, 4) != 4 || pwrite(g_audio_fd, &g_audio_bytes, 4, 40) != 4)
    hle_stop("--audio-out: writing the WAV file failed");
}


}  // namespace

// The audio frame (the owner's rule D9, ledger A78). docs/reference/DSP_RegisterInterruptEvents
// - 3dbrew.html: an interrupt-2 event "is signalled when data is available on the related pipe
// or when a related event occurs"; DSP Memory Region - 3dbrew.html: the DSP works in audio
// frames ("160 samples per audio frame"); DSP_GetSemaphoreEventHandle - 3dbrew.html: the
// application finishes its writes "this audio frame". No pipe data is queued. A DSP not yet
// started by the start-up pipe write runs no frames. The scheduler signals the event
// (threads.cpp idle_audio) at an idle, every 160/32728 s of the virtual clock (the owner's
// decision D23, ledger A299; until round 101 once per VBlank pair, A78); no guest thread runs
// then, so the game's sound thread has finished writing its area. Since round 097 the frame also
// runs the voice protocol (dsp_voices_frame): input configurations in, input status out; since
// round 098 the mixer too: one frame of 160 stereo samples, appended to the --audio-out file if
// one is given; since round 103 also to the boundary's audio ring when the app reads it (the
// guest may wait there, D24).
bool dsp_started() { return g_pipe_written && !g_asleep; }

KObject* dsp_audio_frame() {
  if (!g_pipe_written) return nullptr;
  capture_dsp_begin();                   // round 151: --measure's dsp time
  dsp_voices_frame();
  dsp_audio_out_frame();
  capture_boundary_audio(g_frame_out);   // round 103: the same frame into the boundary's ring
  capture_dsp_end();
  return g_pipe_event;
}

bool dsp_audio_out_set(const char* path, const char** why) {
  if (g_audio_fd >= 0) {
    *why = "given twice";
    return false;
  }
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (fd < 0) {
    *why = "cannot create the file";
    return false;
  }
  // RIFF header, the sizes 0 until the first frame (WAVE "fmt " chunk: PCM = 1, channels,
  // sample rate, byte rate, block align, bits per sample).
  uint8_t h[44] = {'R', 'I', 'F', 'F', 36, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ',
                   16, 0, 0, 0, 1, 0, 2, 0};
  const uint32_t rate = kSampleRate, byte_rate = kSampleRate * 4;
  memcpy(h + 24, &rate, 4);
  memcpy(h + 28, &byte_rate, 4);
  h[32] = 4;    // block align: 2 channels × 2 bytes
  h[34] = 16;   // bits per sample
  memcpy(h + 36, "data", 4);
  if (write(fd, h, sizeof h) != ssize_t(sizeof h)) {
    close(fd);
    *why = "cannot write the file";
    return false;
  }
  g_audio_fd = fd;
  return true;
}

// --- savestates (state.h, docs/savestate.md) -------------------------------------------------
// Every global the audio frames and the commands carry from one call to the next: the flags, the
// pipe's tail, the two events (DSP's own references) as indices, the master and aux volumes,
// and the 24 inputs as the game last configured them, with what each plays and decodes. DSP
// memory itself is a writable range, stored with the memory; its being mapped is a flag here. Not
// stored: the frame just mixed (rewritten by every frame before it is read), a decoded buffer's
// address (found again from the playing buffer at its next sample, as at a buffer's start), and
// --audio-out's file (a loaded run writes its own from the load on).
namespace {
uint32_t f32_bits(float f) {
  uint32_t v;
  memcpy(&v, &f, 4);
  return v;
}
float bits_f32(uint32_t v) {
  float f;
  memcpy(&f, &v, 4);
  return f;
}
void buffer_save(const DspBuffer& b, uint32_t* w) {
  w[0] = b.address;
  w[1] = b.samples;
  uint8_t bytes[8];
  memcpy(bytes, b.adpcm, 6);
  bytes[6] = b.adpcm_given;
  bytes[7] = b.looping;
  memcpy(&w[2], bytes, 8);
  w[4] = b.id | uint32_t(b.pending) << 16;
}
void buffer_load(DspBuffer* b, const uint32_t* w) {
  b->address = w[0];
  b->samples = w[1];
  uint8_t bytes[8];
  memcpy(bytes, &w[2], 8);
  memcpy(b->adpcm, bytes, 6);
  b->adpcm_given = bytes[6] != 0;
  b->looping = bytes[7] != 0;
  b->id = uint16_t(w[4]);
  b->pending = (w[4] >> 16) != 0;
}
bool buffer_ok(const uint32_t* w) {   // flags 0/1; a buffer pending has samples (dsp_input_apply)
  uint8_t bytes[8];
  memcpy(bytes, &w[2], 8);
  return bytes[6] <= 1 && bytes[7] <= 1 && (w[4] >> 16) <= 1 && ((w[4] >> 16) == 0 || w[1] != 0);
}
bool volume_ok(uint32_t bits) {   // as dsp_config_apply admits: 0 to 64 (NaN fails)
  const float f = bits_f32(bits);
  return f >= 0.0f && f <= 64.0f;
}
}  // namespace

void dsp_state_account() {
  object_account(g_pipe_event);
  object_account(g_semaphore_event);
}

void dsp_state_save(StateDsp* s, StateDspInput* inputs) {
  *s = StateDsp{};
  s->loaded = g_loaded;
  s->memory = g_memory;
  s->pipe_event = state_index(g_pipe_event);
  s->semaphore_event = state_index(g_semaphore_event);
  s->pipe_left = g_pipe_left;
  s->pipe_written = g_pipe_written;
  s->signal_due = g_signal_due;
  s->asleep = g_asleep;
  s->reply = g_reply;
  s->master_volume = f32_bits(g_master_volume);
  s->master_volume_set = g_master_volume_set;
  for (uint32_t k = 0; k < 2; ++k) {
    s->aux_volume[k] = f32_bits(g_aux_volume[k]);
    s->aux_on[k] = g_aux_on[k];
  }
  for (uint32_t i = 0; i < kInputs; ++i) {
    const DspInput& in = g_inputs[i];
    StateDspInput& o = inputs[i];
    o = StateDspInput{};
    o.active = in.active;
    o.sync = in.sync;
    o.rate = f32_bits(in.rate);
    o.interpolation = in.interpolation;
    o.polyphase = in.polyphase;
    o.filter_enable = in.filter_enable;
    o.format = in.format;
    o.embedded_flags = in.embedded_flags;
    memcpy(o.simple_filter, in.simple_filter, 4);
    memcpy(o.biquad_filter, in.biquad_filter, 10);
    memcpy(o.coefficients, in.coefficients, kCoefficientSize);
    for (uint32_t k = 0; k < 12; ++k) o.gains[k] = f32_bits(in.gains[k]);
    for (uint32_t q = 0; q < 4; ++q) buffer_save(in.queue[q], o.buffers[q]);
    buffer_save(in.playing, o.buffers[4]);
    o.has_buffer = in.has_buffer;
    o.position_lo = uint32_t(in.position);
    o.position_hi = uint32_t(in.position >> 32);
    o.buffer_id = in.buffer_id;
    o.buffer_id_dirty = in.buffer_id_dirty;
    o.decoded_lo = uint32_t(uint64_t(in.decoded));
    o.decoded_hi = uint32_t(uint64_t(in.decoded) >> 32);
    const int32_t h[9] = {in.cur, in.prev, in.hist1, in.hist2, in.simple_y1,
                          in.biquad_x1, in.biquad_x2, in.biquad_y1, in.biquad_y2};
    memcpy(o.history, h, sizeof h);
  }
}

const char* dsp_state_check(const StateDsp& s, const StateDspInput* inputs, const StateObject* objects,
                            uint32_t n) {
  // The flags are bools; the pipe's tail at most kPipeAnswer; the semaphore event ONESHOT
  // (GetSemaphoreEventHandle); the volumes as dsp_config_apply admits them. An audio frame
  // reads DSP memory once the pipe is written, a load or the sleep needs it mapped: so any of
  // them needs the memory flag (and memory_state_made_check the range with it).
  bool ok = s.loaded <= 1 && s.memory <= 1 && s.pipe_written <= 1 && s.signal_due <= 1 &&
            s.asleep <= 1 && s.reply <= 1 && s.master_volume_set <= 1 && s.aux_on[0] <= 1 &&
            s.aux_on[1] <= 1 && s.pad == 0 && s.pipe_left <= sizeof kPipeAnswer &&
            (s.memory == 1 || (s.loaded == 0 && s.pipe_written == 0 && s.asleep == 0)) &&
            state_index_ok(s.pipe_event, objects, n, ObjKind::event) &&
            state_index_ok(s.semaphore_event, objects, n, ObjKind::event) &&
            (s.semaphore_event == kStateNone || objects[s.semaphore_event].a == kResetOneshot) &&
            volume_ok(s.master_volume) && volume_ok(s.aux_volume[0]) && volume_ok(s.aux_volume[1]);
  if (!ok) return "the dsp::DSP record is malformed";
  for (uint32_t i = 0; i < kInputs; ++i) {
    const StateDspInput& o = inputs[i];
    // The game's fields as dsp_input_apply copies them (u8, u16); bools; every buffer well
    // formed; one playing has samples and a decoder inside it (dsp_decode_to: decoded < samples).
    const int64_t decoded = int64_t(uint64_t(o.decoded_lo) | uint64_t(o.decoded_hi) << 32);
    ok = o.active <= 0xFF && o.sync <= 0xFFFF && o.interpolation <= 0xFF && o.polyphase <= 0xFF &&
         o.filter_enable <= 0xFFFF && o.format <= 0xFFFF && o.embedded_flags <= 0xFFFF &&
         o.has_buffer <= 1 && o.buffer_id <= 0xFFFF && o.buffer_id_dirty <= 1 && o.pad[0] == 0 &&
         o.pad[1] == 0 && o.pad[2] == 0;
    for (uint32_t q = 0; ok && q < 5; ++q) ok = buffer_ok(o.buffers[q]);
    if (ok && o.has_buffer)
      ok = o.buffers[4][1] != 0 && decoded >= -1 && decoded < int64_t(o.buffers[4][1]);
    if (!ok) {
      static char why[64];
      snprintf(why, sizeof why, "the dsp::DSP input %u is malformed", unsigned(i));
      return why;
    }
  }
  return nullptr;
}

void dsp_state_load(const StateDsp& s, const StateDspInput* inputs, KObject* const* objects) {
  g_loaded = s.loaded != 0;
  g_memory = s.memory != 0;
  g_pipe_event = state_object(s.pipe_event, objects);
  g_semaphore_event = state_object(s.semaphore_event, objects);
  g_pipe_left = s.pipe_left;
  g_pipe_written = s.pipe_written != 0;
  g_signal_due = s.signal_due != 0;
  g_asleep = s.asleep != 0;
  g_reply = s.reply != 0;
  g_master_volume = bits_f32(s.master_volume);
  g_master_volume_set = s.master_volume_set != 0;
  for (uint32_t k = 0; k < 2; ++k) {
    g_aux_volume[k] = bits_f32(s.aux_volume[k]);
    g_aux_on[k] = s.aux_on[k] != 0;
  }
  for (uint32_t i = 0; i < kInputs; ++i) {
    const StateDspInput& o = inputs[i];
    DspInput& in = g_inputs[i];
    in = DspInput{};
    in.active = uint8_t(o.active);
    in.sync = uint16_t(o.sync);
    in.rate = bits_f32(o.rate);
    in.interpolation = uint8_t(o.interpolation);
    in.polyphase = uint8_t(o.polyphase);
    in.filter_enable = uint16_t(o.filter_enable);
    in.format = uint16_t(o.format);
    in.embedded_flags = uint16_t(o.embedded_flags);
    memcpy(in.simple_filter, o.simple_filter, 4);
    memcpy(in.biquad_filter, o.biquad_filter, 10);
    memcpy(in.coefficients, o.coefficients, kCoefficientSize);
    for (uint32_t k = 0; k < 12; ++k) in.gains[k] = bits_f32(o.gains[k]);
    for (uint32_t q = 0; q < 4; ++q) buffer_load(&in.queue[q], o.buffers[q]);
    buffer_load(&in.playing, o.buffers[4]);
    in.has_buffer = o.has_buffer != 0;
    in.position = uint64_t(o.position_lo) | uint64_t(o.position_hi) << 32;
    in.buffer_id = uint16_t(o.buffer_id);
    in.buffer_id_dirty = o.buffer_id_dirty != 0;
    in.decoded = int64_t(uint64_t(o.decoded_lo) | uint64_t(o.decoded_hi) << 32);
    int32_t h[9];
    memcpy(h, o.history, sizeof h);
    in.cur = h[0], in.prev = h[1], in.hist1 = h[2], in.hist2 = h[3], in.simple_y1 = h[4];
    in.biquad_x1 = h[5], in.biquad_x2 = h[6], in.biquad_y1 = h[7], in.biquad_y2 = h[8];
    in.data = nullptr;   // dsp_decode_next finds it again, and checks it, at the next sample
  }
}

bool dsp_state_memory(const StateDsp& s, uint32_t* addr, uint32_t* len) {
  *addr = kDspMemory;
  *len = kDspMemorySize;
  return s.memory != 0;
}

void dsp_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x001100C2: {  // LoadComponent (docs/reference/DSP_LoadComponent - 3dbrew.html)
      // Word 1 the size, 2 the program mask, 3 the data mask (both "observed 0x00FF", u16: the
      // game writes only the low half, 0x002FA7F0 and 0x002FA7F8), 4 (size << 4) | 0xA, a
      // mapped buffer the DSP reads (IPC, Buffer Mapping Translation), 5 the component. The
      // game sends its component from its own data, site 0x002FA810 (caller 0x00422E54).
      const uint32_t size = cmd[1], desc = cmd[4], addr = cmd[5];
      if (g_loaded || (g_pipe_written && !g_asleep)) hle_stop("LoadComponent twice");
      if ((cmd[2] & 0xFFFF) != 0xFF || (cmd[3] & 0xFFFF) != 0xFF || size == 0 ||
          size > 0x0FFFFFFF || desc != ((size << 4) | 0xA))
        hle_stop("LoadComponent size 0x%x masks 0x%x 0x%x descriptor 0x%08x", unsigned(size),
                 unsigned(cmd[2] & 0xFFFF), unsigned(cmd[3] & 0xFFFF), unsigned(desc));
      if (!guest_range_ok(addr, size))
        hle_stop("LoadComponent buffer 0x%08x+0x%x", unsigned(addr), unsigned(size));
      // The component is RSA-signed DSP firmware; it is not read or run here. "Loaded" = 1:
      // with 0 the game's next step fails and ends in its fatal path (0x002FA290, ledger A56).
      g_loaded = true;
      if (!g_asleep) dsp_memory_map();   // round 135: a reload after the sleep's unload keeps it
      cmd[0] = ipc_header(0x11, 2, 2);
      cmd[1] = 0;               // result
      cmd[2] = 1;               // component loaded
      cmd[3] = desc;            // the buffer descriptor and address come back (the page)
      cmd[4] = addr;
      return;
    }
    case 0x00120000:  // UnloadComponent (docs/reference/DSP_UnloadComponent - 3dbrew.html)
      // No words; reply word 1 the result. Round 135: the game unloads the component after it
      // has put the DSP to sleep (sub_002CE818: its eight sleep callbacks, then UnloadComponent
      // through 0x0030E3DC from 0x002CE864 while its own "loaded" byte is set) and marks the DSP
      // asleep. Only that unload is answered: the component counts as not loaded, the DSP stays
      // asleep (no audio frames) and its memory stays mapped with what it holds.
      // ASSUMPTION: DSP memory stays mapped and keeps its bytes across UnloadComponent and the
      // next LoadComponent; flips if a page or the game shows it unmapped or cleared (the game
      // copies 0x1080 bytes of its area away before and back after, 0x0044AD24, 0x0044AA34,
      // and so does not rely on it).
      if (!g_loaded || !g_asleep) hle_stop("UnloadComponent while the DSP is not asleep");
      g_loaded = false;
      cmd[0] = ipc_header(0x12, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00150082: {  // RegisterInterruptEvents
                        // (docs/reference/DSP_RegisterInterruptEvents - 3dbrew.html)
      // Word 1 the interrupt, 2 the channel, 3 the descriptor 0x0, 4 the event (0 unregisters).
      // "Interrupts with interupt=2 are related to pipes", channel 2 is AUDIO (the page
      // DSP_WriteProcessPipe). The game sends 2, 2 and a STICKY event it has just made (site
      // 0x002DCECC, caller 0x002FA308). Every other interrupt or channel stops.
      // Round 135: handle 0 is "unregister the event that was previous registered" (the page).
      // The game unregisters after the DSP's sleep, once it holds the DSP lock (from 0x002E1DD4)
      // and has closed its handle to the event (0x0044ADB8); waking, it registers a new one.
      if (cmd[1] == 2 && cmd[2] == 2 && cmd[3] == 0 && cmd[4] == 0) {
        if (g_pipe_event == nullptr) hle_stop("RegisterInterruptEvents: unregister with none registered");
        object_release(g_pipe_event);
        g_pipe_event = nullptr;
        cmd[0] = ipc_header(0x15, 1, 0);
        cmd[1] = 0;             // result
        return;
      }
      KObject* event = handle_get(cmd[4], ObjKind::event);
      if (cmd[1] != 2 || cmd[2] != 2 || cmd[3] != 0 || event == nullptr)
        hle_stop("RegisterInterruptEvents interrupt %u channel %u handle 0x%08x",
                 unsigned(cmd[1]), unsigned(cmd[2]), unsigned(cmd[4]));
      if (g_pipe_event != nullptr) hle_stop("RegisterInterruptEvents twice");
      object_retain(event);
      g_pipe_event = event;
      cmd[0] = ipc_header(0x15, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x00160000: {  // GetSemaphoreEventHandle
                        // (docs/reference/DSP_GetSemaphoreEventHandle - 3dbrew.html)
      // The game asks once (site 0x0045386C, caller 0x002FA340) and keeps the handle.
      // Round 135: on its wake-up from the Home Menu or sleep, after the reload, the game asks
      // again (it closed its handle at the sleep, 0x0044ADD8). ASSUMPTION: the DSP keeps its
      // semaphore event across the sleep's unload and reload and answers a new handle to it;
      // flips if a DSP is seen to make a new one (the game cannot tell: it only signals it).
      if (g_semaphore_event != nullptr && !g_asleep) hle_stop("GetSemaphoreEventHandle twice");
      if (g_semaphore_event == nullptr) {
        g_semaphore_event = object_new(ObjKind::event);
        g_semaphore_event->a = kResetOneshot;   // clear, ONESHOT: a choice, ledger A57
        object_retain(g_semaphore_event);
      }
      cmd[0] = ipc_header(0x16, 1, 2);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // "Zero": descriptor 0x0, one handle, copied (IPC)
      cmd[3] = handle_open(g_semaphore_event);
      return;
    }
    case 0x00170040: {  // SetSemaphoreMask (docs/reference/DSP_SetSemaphoreMask - 3dbrew.html)
      // Word 1 the mask, a halfword: the game writes only the low half (0x00453830). It sends
      // 0x2000 (caller 0x002FA35C) and does not read the result. No DSP reads the mask.
      if ((cmd[1] & 0xFFFF) != 0x2000)
        hle_stop("SetSemaphoreMask 0x%x", unsigned(cmd[1] & 0xFFFF));
      cmd[0] = ipc_header(0x17, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x000D0082: {  // WriteProcessPipe (docs/reference/DSP_WriteProcessPipe - 3dbrew.html)
      // Word 1 the channel, 2 the size, 3 (size << 14) | 0x402, 4 the buffer. The game sends
      // channel 2 (AUDIO), 4 bytes, first halfword 0 at start-up and 2 when it wakes up
      // (0x0044AA18, 0x0044AA24; site 0x00465E64); it does not write the second halfword. Only
      // the start-up write is answered: the DSP's structure addresses go on pipe 2
      // (DSP_ReadPipeIfPossible, Channel 2), and the next SetSemaphore 0x4000 signals the event.
      const uint32_t channel = cmd[1], size = cmd[2], desc = cmd[3], addr = cmd[4];
      if (channel != 2 || size != 4 || desc != ((4u << 14) | 0x402))
        hle_stop("WriteProcessPipe channel %u size %u descriptor 0x%08x", unsigned(channel),
                 unsigned(size), unsigned(desc));
      if (!guest_range_ok(addr, 4)) hle_stop("WriteProcessPipe buffer 0x%08x", unsigned(addr));
      uint16_t first;
      memcpy(&first, reinterpret_cast<const void*>(addr), 2);   // may be unaligned
      // Round 135: after a HOME or SLEEP notification the game writes 3 to put the started DSP
      // to sleep (0x0044ACB4-0x0044ACCC: 1 when its argument is 0, 3 otherwise) and polls
      // RecvDataIsReady and RecvData of register 0, sleeping 1 ms between tries, until the value
      // is 1 (0x0044ACDC-0x0044AD54); then it takes the DSP lock (0x0044AD28-0x0044AD98) and
      // copies 0x1080 bytes of its DSP area away (0x0044AD24). Its sound thread holds that lock
      // while it waits for the pipe event (0x002E1BA0, from 0x00489B3C): only that event lets
      // it go. Waking, the game writes 2 and waits for the pipe event and reads the structure
      // addresses as at start-up (0x0044AA18-0x0044AA90). The page (DSP_WriteProcessPipe -
      // 3dbrew.html) names the second halfword "Change DSP state" and gives no values: 3 and 2
      // are the game's.
      // The sleep (D30): the DSP raises its interrupt once, here, and no audio frame until it is
      // woken. Its reply register 0 holds 1 at once: the game reads nothing after the sleep but
      // that 1, and a DSP that never answered 1 would hold it in that loop for ever.
      // ASSUMPTION: a DSP answers a sleep request with 1 in reply register 0, readable at once;
      // flips if a DSP is seen to answer later or with another value.
      // ASSUMPTION: a sleeping DSP answers its wake-up as it answers its start (the same
      // structure addresses on pipe 2, the pipe event at the next SetSemaphore 0x4000) and keeps
      // its memory; flips if a DSP is seen to answer a wake-up otherwise.
      if (first == 3 && g_pipe_written && !g_asleep && !g_reply) {
        if (g_pipe_event == nullptr) hle_stop("WriteProcessPipe sleep with no pipe event registered");
        g_asleep = true;
        g_reply = true;
        threads_signal(g_pipe_event);
      } else if (first == 2 && g_asleep && !g_reply) {
        g_asleep = false;
        g_pipe_left = sizeof kPipeAnswer;
        g_signal_due = true;
      } else {
        if (first != 0) hle_stop("WriteProcessPipe first halfword 0x%x", unsigned(first));
        if (!g_loaded) hle_stop("WriteProcessPipe before LoadComponent");
        if (g_pipe_written) hle_stop("WriteProcessPipe twice");
        g_pipe_written = true;
        g_pipe_left = sizeof kPipeAnswer;
        g_signal_due = true;
      }
      cmd[0] = ipc_header(0xD, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x00070040: {  // SetSemaphore (docs/reference/DSP_SetSemaphore - 3dbrew.html)
      // Word 1 the value, a halfword: the game writes only the low half (0x00465DC8). It sends
      // 0x4000 after its pipe write and again before its first frame (0x0044AA54, 0x0044AC18;
      // site 0x00465DD4) and does not read the result. The first one after the pipe write
      // signals the pipe event; later ones signal nothing (ledger A59). The audio frames
      // signal it too, from the scheduler (dsp_audio_frame, ledger A78).
      if ((cmd[1] & 0xFFFF) != 0x4000) hle_stop("SetSemaphore 0x%x", unsigned(cmd[1] & 0xFFFF));
      if (g_signal_due) {
        if (g_pipe_event == nullptr) hle_stop("SetSemaphore with no pipe event registered");
        g_signal_due = false;
        threads_signal(g_pipe_event);
      }
      cmd[0] = ipc_header(0x7, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x001000C0: {  // ReadPipeIfPossible (docs/reference/DSP_ReadPipeIfPossible - 3dbrew.html)
      // Word 1 the channel, 2 the peer (0 = from DSP), 3 the size, a halfword: the game writes
      // only the low half (0x00465E9C). At +0x100 the static buffer descriptor (size << 14) | 2
      // and its address. The game reads channel 2, peer 0, 2 bytes and then (count << 1) bytes
      // (0x0044AA74, 0x0044AA90; site 0x00465EC4). What is queued is copied, at most the size.
      const uint32_t* buffer = cmd + 0x100 / 4;
      const uint32_t size = cmd[3] & 0xFFFF, addr = buffer[1];
      if (cmd[1] != 2 || cmd[2] != 0 || buffer[0] != ((size << 14) | 2))
        hle_stop("ReadPipeIfPossible channel %u peer %u size 0x%x descriptor 0x%08x",
                 unsigned(cmd[1]), unsigned(cmd[2]), unsigned(size), unsigned(buffer[0]));
      if (!guest_range_ok(addr, size))
        hle_stop("ReadPipeIfPossible buffer 0x%08x+0x%x", unsigned(addr), unsigned(size));
      if (!guest_range_writable(addr, size))   // card 071: the copy below would fault
        hle_stop("ReadPipeIfPossible buffer 0x%08x+0x%x: read-only memory", unsigned(addr),
                 unsigned(size));
      const uint32_t n = size < g_pipe_left ? size : g_pipe_left;
      const uint8_t* queued = reinterpret_cast<const uint8_t*>(kPipeAnswer);
      memcpy(reinterpret_cast<void*>(addr), queued + (sizeof kPipeAnswer - g_pipe_left), n);
      g_pipe_left -= n;
      cmd[0] = ipc_header(0x10, 2, 2);
      cmd[1] = 0;               // result
      cmd[2] = n;               // the actual read size
      cmd[3] = (n << 14) | 2;   // the static buffer descriptor and address (IPC)
      cmd[4] = addr;
      return;
    }
    case 0x00130082:    // FlushDataCache (docs/reference/DSP_FlushDataCache - 3dbrew.html)
    case 0x00140082: {  // InvalidateDCache (docs/reference/DSP_InvalidateDCache - 3dbrew.html)
      // Word 1 the address, 2 the size, 3 "Value zero", 4 the KProcess handle; reply word 1 the
      // result. They call svcFlushProcessDataCache and svcInvalidateProcessDataCache on that
      // process. No data cache is modelled: the DSP here reads guest memory as it is, so there is
      // nothing to flush or invalidate (as GSP's FlushDataCache, ledger A64). The game's wrappers
      // (0x00493528 for FlushDataCache, 0x00400B78 for InvalidateDCache) send the current process
      // and return the result, and every caller discards it: 0x0030A96C, 0x0030AB00, 0x00406C80
      // (FlushDataCache) and 0x00406BCC (InvalidateDCache) overwrite r0 or never read it. Flush:
      // "The address must be within the application GSP heap" (the linear heap, 0x14000000 to
      // 0x1C000000, Memory layout); a buffer elsewhere stops. Invalidate: "within the application
      // GSP heap, or the DSP region", but the game's call at 0x00406BC8 names a 0x4000-byte buffer
      // in its own image (0x005B9940, the literal at 0x00406D10) before it reads a file into it;
      // what the module answers to that is on no page. ASSUMPTION: the result of either call does
      // not change what the game does (every caller above discards it), so it is answered 0 for
      // any range of guest memory; flips if a caller that reads the result is found.
      const bool flush = cmd[0] == 0x00130082;
      const uint32_t addr = cmd[1], size = cmd[2];
      // guest_range_ok holds only inside one region we mapped, and the linear heap ends at
      // 0x1C000000, so a buffer that starts in it also ends in it.
      if (cmd[3] != 0 || cmd[4] != kHandleCurrentProcess || size == 0 ||
          !guest_range_ok(addr, size) || (flush && (addr < 0x14000000 || addr >= 0x1C000000)))
        hle_stop("DSP %s 0x%08x+0x%x word 3 0x%x process 0x%08x",
                 flush ? "FlushDataCache" : "InvalidateDCache", unsigned(addr), unsigned(size),
                 unsigned(cmd[3]), unsigned(cmd[4]));
      cmd[0] = ipc_header(flush ? 0x13 : 0x14, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x000C0040: {  // ConvertProcessAddressFromDspDram
                        // (docs/reference/DSP_ConvertProcessAddressFromDspDram - 3dbrew.html)
      // Word 1 a DSP address; reply word 2 "Typically (inaddr<<1)+0x1FF40000". The game converts
      // each pipe address and the same address | 0x10000 (loop 0x0044AB44-0x0044AB74, site
      // 0x00465F08). Only the two 0x8000-byte areas of DSP Memory Region - 3dbrew.html are
      // answered: DSP 0x8000-0xBFFF (0x1FF50000) and 0x18000-0x1BFFF (0x1FF70000).
      const uint32_t a = cmd[1];
      if (!g_loaded || !((a >= 0x8000 && a < 0xC000) || (a >= 0x18000 && a < 0x1C000)))
        hle_stop("ConvertProcessAddressFromDspDram 0x%08x", unsigned(a));
      cmd[0] = ipc_header(0xC, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = (a << 1) + 0x1FF40000;
      return;
    }
    case 0x00020040:  // RecvDataIsReady (docs/reference/DSP_RecvDataIsReady - 3dbrew.html)
      // Word 1 the register number; reply word 2 "Reply Register Update Flag (0 = not ready, 1 =
      // ready)". The game asks for register 0 after putting the DSP to sleep (wrapper
      // 0x004537E4, from 0x0044ACE8) and reads the low byte (0x0044ACEC). Round 135.
      if (cmd[1] != 0) hle_stop("RecvDataIsReady register %u", unsigned(cmd[1]));
      if (!g_reply) hle_stop("RecvDataIsReady with no reply of the DSP to come");
      cmd[0] = ipc_header(2, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = 1;               // ready
      return;
    case 0x00010040:  // RecvData (docs/reference/DSP_RecvData - 3dbrew.html)
      // Word 1 the register number; reply word 2 "u16, Register value". The game reads register
      // 0 once it is ready (wrapper 0x00453884, from 0x0044ACFC) and waits for 1 (see
      // WriteProcessPipe). Round 135.
      if (cmd[1] != 0 || !g_reply) hle_stop("RecvData register %u", unsigned(cmd[1]));
      g_reply = false;
      cmd[0] = ipc_header(1, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = 1;               // the sleep's answer
      return;
    case 0x001F0000:  // GetHeadphoneStatus (docs/reference/DSP_GetHeadphoneStatus - 3dbrew.html)
      // Reply word 2, u8: 0 = not inserted. The game asks through 0x0044A200 (site 0x0044A21C)
      // at start-up, on wake-up and later (0x004234E0, 0x004372E4, 0x00489BBC). Headphones are
      // not modelled: "not inserted" (ledger A60).
      cmd[0] = ipc_header(0x1F, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // not inserted
      return;
    default:
      hle_stop("service dsp::DSP command 0x%08x", unsigned(cmd[0]));
  }
}
