// The audio service "dsp::DSP" (docs/overnight/040-dsp-load.md, 041-dsp-pipe.md). Command
// headers: docs/reference/DSP Services - 3dbrew.html; request and reply of each command: its
// own saved page, DSP_<command> - 3dbrew.html. Audio is not built (PLAN.md §6.1, risk R4): the
// DSP runs nothing. Only the commands of the game's audio start-up are answered.
#include <string.h>
#include <sys/mman.h>

#include "handles.h"
#include "ipc.h"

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

void dsp_memory_map() {
  if (!guest_range_free(kDspMemory, kDspMemorySize)) hle_stop("DSP memory is mapped already");
  void* mapped = mmap(reinterpret_cast<void*>(kDspMemory), kDspMemorySize,
                      PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  if (reinterpret_cast<uint32_t>(mapped) != kDspMemory) hle_stop("DSP memory mmap failed");
  guest_range_add(kDspMemory, kDspMemorySize, true);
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
};
DspInput g_inputs[kInputs];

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
  b->looping = p[15] != 0;
  memcpy(&b->id, p + 16, 2);
  b->pending = true;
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
  // The stop path's flag (0x002C01E8-0x002C0210: active 0, then this bit; the pause path sets
  // active 0 alone): the input's buffers are forgotten (ledger A270).
  if (dirty & kDirtyReset) {
    in.has_buffer = false;
    in.position = 0;
    for (DspBuffer& q : in.queue) q.pending = false;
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
    memcpy(&in.playing.id, c + 190, 2);
    in.playing.pending = false;
    if (in.playing.samples == 0)
      hle_stop("DSP input %u: embedded buffer of 0 samples", unsigned(i));
    in.has_buffer = true;
    in.position = 0;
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
  memset(c, 0, 4);
}

// One audio frame of playback without samples: an enabled input consumes 160 output samples'
// worth of its buffer at its rate ("1.0x == native DSP rate", the page), then moves on at the
// buffer's end — round again if it loops, else to the queued buffer with the next id, else it
// ends (ledgers A263-A265).
void dsp_input_play(uint32_t i) {
  DspInput& in = g_inputs[i];
  in.buffer_id_dirty = false;
  if (!in.active || !in.has_buffer) return;
  if (!(in.rate >= 0.0f && in.rate <= 64.0f))   // NaN fails both
    hle_stop("DSP input %u: rate multiplier %g", unsigned(i), double(in.rate));
  in.position += uint64_t(double(in.rate) * kFrameSamples * 65536.0);
  for (uint32_t turns = 0; (in.position >> 16) >= in.playing.samples; ++turns) {
    if (turns == 64) hle_stop("DSP input %u: 64 buffer ends in one audio frame", unsigned(i));
    in.position -= uint64_t(in.playing.samples) << 16;
    if (in.playing.looping) continue;
    DspBuffer* next = nullptr;
    for (DspBuffer& q : in.queue)   // the lowest id after the one playing, modulo 2^16
      if (q.pending && (next == nullptr || uint16_t(q.id - in.playing.id) <
                                               uint16_t(next->id - in.playing.id)))
        next = &q;
    if (next == nullptr) {
      in.has_buffer = false;
      in.position = 0;
      return;
    }
    next->pending = false;
    in.playing = *next;
    in.buffer_id = next->id;
    in.buffer_id_dirty = true;   // "set to 1 when buffer (after the first) starts playing"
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

void dsp_voices_frame() {
  uint16_t count[2];
  for (uint32_t k = 0; k < 2; ++k) memcpy(&count[k], reinterpret_cast<void*>(kArea[k]), 2);
  if (count[0] == count[1]) return;   // neither area written yet: no current region
  // "The frame with the higher count is the current region"; the game's u16 count wraps
  // (0x002C3354-0x002C3368), so higher is taken modulo 2^16.
  const uint32_t cur = int16_t(uint16_t(count[0] - count[1])) > 0 ? kArea[0] : kArea[1];
  for (uint32_t i = 0; i < kInputs; ++i) {
    dsp_input_apply(i, reinterpret_cast<uint8_t*>(cur + kConfigs + i * kConfigSize),
                    reinterpret_cast<const uint8_t*>(cur + kCoefficients + i * kCoefficientSize));
    dsp_input_play(i);
  }
  dsp_status_write();
}

}  // namespace

// The audio frame (the owner's rule D9, ledger A78). docs/reference/DSP_RegisterInterruptEvents
// - 3dbrew.html: an interrupt-2 event "is signalled when data is available on the related pipe
// or when a related event occurs"; DSP Memory Region - 3dbrew.html: the DSP works in audio
// frames ("160 samples per audio frame"); DSP_GetSemaphoreEventHandle - 3dbrew.html: the
// application finishes its writes "this audio frame". No pipe data is queued. A DSP not yet
// started by the start-up pipe write runs no frames. The scheduler signals the event
// (threads.cpp idle_vblank), after the VBlank pair; no guest thread runs then, so the game's
// sound thread has finished writing its area. Since round 097 the frame also runs the voice
// protocol (dsp_voices_frame): input configurations in, input status out; no samples.
KObject* dsp_audio_frame() {
  if (!g_pipe_written) return nullptr;
  dsp_voices_frame();
  return g_pipe_event;
}

void dsp_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x001100C2: {  // LoadComponent (docs/reference/DSP_LoadComponent - 3dbrew.html)
      // Word 1 the size, 2 the program mask, 3 the data mask (both "observed 0x00FF", u16: the
      // game writes only the low half, 0x002FA7F0 and 0x002FA7F8), 4 (size << 4) | 0xA, a
      // mapped buffer the DSP reads (IPC, Buffer Mapping Translation), 5 the component. The
      // game sends its component from its own data, site 0x002FA810 (caller 0x00422E54).
      const uint32_t size = cmd[1], desc = cmd[4], addr = cmd[5];
      if (g_loaded) hle_stop("LoadComponent twice");
      if ((cmd[2] & 0xFFFF) != 0xFF || (cmd[3] & 0xFFFF) != 0xFF || size == 0 ||
          size > 0x0FFFFFFF || desc != ((size << 4) | 0xA))
        hle_stop("LoadComponent size 0x%x masks 0x%x 0x%x descriptor 0x%08x", unsigned(size),
                 unsigned(cmd[2] & 0xFFFF), unsigned(cmd[3] & 0xFFFF), unsigned(desc));
      if (!guest_range_ok(addr, size))
        hle_stop("LoadComponent buffer 0x%08x+0x%x", unsigned(addr), unsigned(size));
      // The component is RSA-signed DSP firmware; it is not read or run here. "Loaded" = 1:
      // with 0 the game's next step fails and ends in its fatal path (0x002FA290, ledger A56).
      g_loaded = true;
      dsp_memory_map();
      cmd[0] = ipc_header(0x11, 2, 2);
      cmd[1] = 0;               // result
      cmd[2] = 1;               // component loaded
      cmd[3] = desc;            // the buffer descriptor and address come back (the page)
      cmd[4] = addr;
      return;
    }
    case 0x00150082: {  // RegisterInterruptEvents
                        // (docs/reference/DSP_RegisterInterruptEvents - 3dbrew.html)
      // Word 1 the interrupt, 2 the channel, 3 the descriptor 0x0, 4 the event (0 unregisters).
      // "Interrupts with interupt=2 are related to pipes", channel 2 is AUDIO (the page
      // DSP_WriteProcessPipe). The game sends 2, 2 and a STICKY event it has just made (site
      // 0x002DCECC, caller 0x002FA308). Unregistering and every other interrupt or channel stop.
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
      if (g_semaphore_event != nullptr) hle_stop("GetSemaphoreEventHandle twice");
      g_semaphore_event = object_new(ObjKind::event);
      g_semaphore_event->a = kResetOneshot;   // clear, ONESHOT: a choice, ledger A57
      object_retain(g_semaphore_event);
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
      if (first != 0) hle_stop("WriteProcessPipe first halfword 0x%x", unsigned(first));
      if (!g_loaded) hle_stop("WriteProcessPipe before LoadComponent");
      if (g_pipe_written) hle_stop("WriteProcessPipe twice");
      g_pipe_written = true;
      g_pipe_left = sizeof kPipeAnswer;
      g_signal_due = true;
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
