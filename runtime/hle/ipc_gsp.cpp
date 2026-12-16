// The graphics service "gsp::Gpu" (docs/overnight/035-gsp-acquire-relay.md). Command headers:
// docs/reference/GSP Services - 3dbrew.html; request and reply of each command: its own saved
// page. Only the commands the game's own run has asked for are answered.
// HLE-STATUS [gsp::Gpu] partial: GX commands acknowledged (A55, A71), TextureCopy (4) with bit 3 only, MemoryFill (2) stops; VBlank at idle (D9); HOME: SaveVramSysArea, ImportDisplayCaptureInfo (round 132), ReleaseRight, RestoreVramSysArea (round 135); savestate: stored, VRAM's bytes with the memory (state_memory.cpp)
#include <string.h>
#include <sys/mman.h>

#include "handles.h"
#include "ipc.h"
#include "state.h"

#include "svc_handlers.h"
#include "threads.h"

namespace {

// AcquireRight was answered: this process holds the rendering rights (it is answered once).
bool g_right = false;

// RegisterInterruptRelayQueue: the game's event, which GSP signals when it has written an
// interrupt into the shared memory, and that shared memory block. GSP keeps one reference to
// each, as APT does to its events. gsp_raise_interrupt signals it. The block gets its memory
// when the game maps it (svc_map_memory_block); g_shared->b is then that address.
KObject* g_interrupt_event = nullptr;
KObject* g_shared = nullptr;

// VRAM: 0x600000 bytes at 0x1F000000 of the application's address space (docs/reference/Memory
// layout - 3dbrew.html, ARM11 User-land memory regions: "VRAM, access to this is specified by
// the exheader"). The game's exheader maps all of it read-only (one Map IO/static address range,
// bit 20 set on its first descriptor: "map read-only"; NCCH_Extended Header - 3dbrew.html), so
// the game reads VRAM directly and never writes it; GSP writes it (RequestDMA: "When the
// destination address is within VRAM, GSP places itself as the destination process", GSP
// Shared Memory). Mapped at start, zero-filled ("These VRAM framebuffers are cleared when
// launching regular applications", Memory layout). Nothing is rendered into it (D10), ledger A76.
constexpr uint32_t kVramEnd = kVram + kVramSize;   // kVram, kVramSize: ipc.h

// The block holds the areas of up to four clients; the last command queue ends at
// 0x800 + 4 * 0x200 (docs/reference/GSP Shared Memory - 3dbrew.html, GSP Services: "a maximum
// of 4 processes"). The game maps 0x1000 bytes (0x00401AB0).
constexpr uint32_t kSharedSize = 0x1000;

// The GX command queue of client 0 (the thread index RegisterInterruptRelayQueue answers):
// at +0x800, a 0x20-byte header, then 15 entries of 8 words (GSP Shared Memory). The game
// writes a command into entry (index + count) % 15 (0x002C18A4-0x002C18EC).
constexpr uint32_t kQueue = 0x800, kQueueEntries = 15;

// GX command 5, FlushCacheRegions: up to three buffers, each an address and a size; a size of
// 0 ends the list (GSP Shared Memory). Our GPU reads nothing from guest memory yet, so there
// is nothing to flush; a buffer outside guest memory stops. No interrupt (ledger A54).
void gx_flush_cache_regions(const uint32_t* entry) {
  // Without the rendering rights GSP answers GSP_NO_RIGHT (GSP Shared Memory); not modelled.
  if (!g_right) hle_stop("FlushCacheRegions without the rendering rights");
  for (uint32_t i = 0; i < 3; ++i) {
    const uint32_t addr = entry[1 + 2 * i], size = entry[2 + 2 * i];
    if (size == 0) return;
    if (!guest_range_ok(addr, size))
      hle_stop("FlushCacheRegions buffer 0x%08x+0x%x", unsigned(addr), unsigned(size));
    capture_memory(addr, size);   // what the GPU sees there from now on (ledger A111)
  }
}

// A buffer of a transfer: "Addresses should be aligned to 8 bytes and should be in linear,
// QTM or VRAM memory" (GSP Shared Memory). A VRAM buffer only has to lie inside VRAM, which
// nothing here reads or writes for a transfer (D10). A linear buffer must be guest memory in
// the linear heap (0x14000000-0x1C000000), as for FlushDataCache. QTM is not modelled: false.
bool gx_buffer_ok(uint32_t addr, uint64_t size) {
  if ((addr & 7) != 0) return false;
  if (addr >= kVram && addr < kVramEnd) return size <= kVramEnd - addr;
  return addr >= 0x14000000 && addr < 0x1C000000 && size <= 0x1C000000 - addr &&
         guest_range_ok(addr, uint32_t(size));
}

// The interrupt queue of client 0, at +0 (GSP Shared Memory, Interrupt Queue): byte 0 the
// index of the oldest unread entry, byte 1 the count, the list of interrupt ids at +0xC, 0x34
// entries. The game reads the id at 0xC + index, then sets the index to (index + 1) % 0x34
// and takes 1 from the count (0x00401CB0-0x00401D34), so a new id goes after the unread ones.
constexpr uint32_t kInterruptList = 0xC, kInterruptEntries = 0x34;
constexpr uint8_t kInterruptP3D = 5;   // 0=PSC0, 1=PSC1, 2=PDC0, 3=PDC1, 4=PPF, 5=P3D, 6=DMA
constexpr uint8_t kInterruptPDC0 = 2, kInterruptPDC1 = 3;   // VBlank of the top, bottom screen
constexpr uint8_t kInterruptPPF = 4;   // the transfer engine (DisplayTransfer)
constexpr uint8_t kInterruptDMA = 6;   // RequestDMA (ledger A77)

// The completion interrupts of GX commands, in the order the commands finished. They are not
// written at once: by the owner's rule D10 each is queued by rule D9, when no guest thread can
// run (gsp_vblank), before any VBlank (ledger A72). Command 1's P3D still goes at once (A55).
uint8_t g_done[kInterruptEntries];
uint32_t g_done_count = 0;
void gsp_complete(uint8_t id) {
  if (g_done_count == kInterruptEntries) hle_stop("GSP: 0x34 completion interrupts pending");
  g_done[g_done_count++] = id;
}
constexpr uint8_t kPdcCountMax = 0x20;   // "Count (max 0x20 for PDC, 0x34 for others)"

// "GSP fills the interrupt list, then triggers the event set with RegisterInterruptRelayQueue"
// (GSP Shared Memory). A full list (count 0x34) is not modelled: it stops.
void gsp_raise_interrupt(uint8_t id) {
  uint8_t* list = reinterpret_cast<uint8_t*>(g_shared->b);
  if (list[0] >= kInterruptEntries || list[1] >= kInterruptEntries)
    hle_stop("GSP interrupt queue index %u count %u", unsigned(list[0]), unsigned(list[1]));
  list[kInterruptList + (list[0] + list[1]) % kInterruptEntries] = id;
  list[1] = uint8_t(list[1] + 1);
  threads_signal(g_interrupt_event);
}

// GX command 0, RequestDMA: word 1 the source, 2 the destination, 3 the size, 7 "flush source
// (0 = don't flush, 1 = flush)" (GSP Shared Memory). A DMA is a plain copy, so it is done (the
// owner's rule D10: documented copies are performed). Only a destination inside VRAM is
// answered, the one the game uses: there GSP is the destination process, so the game's
// read-only mapping does not matter. "The source buffer must be mapped as readable in the
// source process ... otherwise GSP calls svcBreak": a source outside guest memory stops. A
// size of 0 and a flush other than 0 or 1 are on no page: they stop. A flush has nothing to
// flush (ledger A54). Its end queues DMA, interrupt 6, by rule D9 like PPF (ledger A77).
void gx_request_dma(const uint32_t* entry) {
  // "Any process must have acquired rendering rights, otherwise the command does nothing."
  if (!g_right) hle_stop("RequestDMA without the rendering rights");
  const uint32_t src = entry[1], dst = entry[2], size = entry[3];
  if (size == 0 || entry[7] > 1 || dst < kVram || dst >= kVramEnd || size > kVramEnd - dst ||
      !guest_range_ok(src, size))
    hle_stop("RequestDMA 0x%08x to 0x%08x size 0x%x flush %u", unsigned(src), unsigned(dst),
             unsigned(size), unsigned(entry[7]));
  // Only the thread that holds the guest lock runs, so no game code sees VRAM writable.
  void* vram = reinterpret_cast<void*>(kVram);
  if (mprotect(vram, kVramSize, PROT_READ | PROT_WRITE) != 0) hle_stop("RequestDMA: mprotect");
  memmove(reinterpret_cast<void*>(dst), reinterpret_cast<const void*>(src), size);
  if (mprotect(vram, kVramSize, PROT_READ) != 0) hle_stop("RequestDMA: mprotect");
  capture_memory(dst, size);   // VRAM's new bytes: the copy, read where it landed
  gsp_complete(kInterruptDMA);
}

// GX command 1, ProcessCommandList: word 1 the buffer address, 2 its size, 3 "update gas
// additive blend results", 7 "flush buffer" (GSP Shared Memory). For M2 the list is
// acknowledged and not run (the integrator's decision): it counts as finished at once, and a
// finished list raises P3D, which its last command GPUREG_FINALIZE triggers (GPU_Internal
// Registers; the command list unit is "P3D", GPU_External Registers). Ledger A55.
void gx_process_command_list(const uint32_t* entry) {
  // "Any process must have acquired rendering rights, otherwise the command does nothing."
  if (!g_right) hle_stop("ProcessCommandList without the rendering rights");
  const uint32_t addr = entry[1], size = entry[2];
  // "Address and size should be both aligned to 8 bytes" (GSP Shared Memory).
  if (((addr | size) & 7) != 0 || size == 0 || !guest_range_ok(addr, size))
    hle_stop("ProcessCommandList buffer 0x%08x+0x%x", unsigned(addr), unsigned(size));
  if (entry[3] != 0 || entry[7] > 1)   // a flush has nothing to flush, as in ledger A54
    hle_stop("ProcessCommandList gas 0x%x flush 0x%x", unsigned(entry[3]), unsigned(entry[7]));
  capture_list(addr, size);
  hid_input_gx_list(reinterpret_cast<const void*>(uintptr_t(addr)), size);   // round 150
  gsp_raise_interrupt(kInterruptP3D);
}

// GX command 3, DisplayTransfer: word 1 the source, 2 the destination, 3 the source and 4 the
// output dimensions (width in bits 0-15, height in 16-31), 5 the flags (GSP Shared Memory;
// GPU_External Registers, Transfer Engine). For M2 the transfer is acknowledged and not done,
// as command 1's list is not run (owner's rule D10, ledger A71): neither buffer is read or
// written, it counts as finished at once, and its end queues PPF (gsp_complete). Only the documented tiled->linear transfers
// that "Has interrupt" are accepted; every other mode or pair of formats stops.
void gx_display_transfer(const uint32_t* entry) {
  // PPF is not PDC: "other interrupts are only sent to the process with rendering rights".
  if (!g_right) hle_stop("DisplayTransfer without the rendering rights");
  const uint32_t src = entry[1], dst = entry[2], flags = entry[5];
  const uint32_t in_w = entry[3] & 0xFFFF, in_h = entry[3] >> 16;
  const uint32_t out_w = entry[4] & 0xFFFF, out_h = entry[4] >> 16;
  const uint32_t in_fmt = flags >> 8 & 7, out_fmt = flags >> 12 & 7;
  // Transfer flags: bit 0 flip, bit 2 crop, bits 8-10 and 12-14 the formats, bits 24-25 the
  // downscale (1 2x1, 2 2x2, "3 = invalid"); every other bit is another mode (linear->tiled,
  // TextureCopy, tiled->tiled, 32x32 blocks) or "Not writable". Formats 0-4: RGBA8, RGB8, RGB565, RGB5A1, RGBA4 (Framebuffer color
  // formats). "Has interrupt": RGBA8 to any, RGB8 to RGB8, a 16-bit format to a 16-bit one.
  const bool pair = in_fmt == 0 || (in_fmt == 1 && out_fmt == 1) || (in_fmt >= 2 && out_fmt >= 2);
  // Tiled to linear: "Output dimensions must not be bigger than input ones", "Width
  // dimensions must be >= 64", "Height dimensions must be >= 16"; widths aligned to 16 in an
  // RGB8 transfer, else to 8 (read as pixels, the stricter reading); bit 2 "is required when
  // the output width is less than the input width".
  // With a downscale "input and output dimensions should be the same ... and width/2 must
  // also follow alignment constraints" (ledger A75).
  const uint32_t align = in_fmt == 1 || out_fmt == 1 ? 16 : 8;
  const uint32_t scale = flags >> 24 & 3;
  if (scale == 3 || (scale != 0 && (in_w != out_w || in_h != out_h || in_w / 2 % align != 0)) ||
      (flags & ~0x03007705u) != 0 || in_fmt > 4 || out_fmt > 4 || !pair || out_w > in_w ||
      out_h > in_h || out_w < 64 || out_h < 16 || in_w % align != 0 || out_w % align != 0 ||
      (out_w < in_w && (flags & 4) == 0))
    hle_stop("DisplayTransfer %ux%u to %ux%u flags 0x%08x", unsigned(in_w), unsigned(in_h),
             unsigned(out_w), unsigned(out_h), unsigned(flags));
  static constexpr uint64_t kBytes[5] = {4, 3, 2, 2, 2};   // per pixel, by format
  if (!gx_buffer_ok(src, in_w * in_h * kBytes[in_fmt]) ||
      !gx_buffer_ok(dst, out_w * out_h * kBytes[out_fmt]))
    hle_stop("DisplayTransfer 0x%08x to 0x%08x", unsigned(src), unsigned(dst));
  // GSP loads the framebuffer info "once the GPU finishes processing GX commands 3 or 4"
  // (GSP Shared Memory, Framebuffer Info): what it would load now.
  capture_framebuffer_info();
  gsp_complete(kInterruptPPF);
}

// The bytes one side of a TextureCopy spans: `size` bytes in lines of `width` bytes, `gap` bytes
// skipped after each line; "Gaps do not count towards the total size of the transfer"
// (GPU_External Registers, TextureCopy), so no gap follows the last line.
uint64_t gx_copy_span(uint32_t size, uint32_t width, uint32_t gap) {
  if (gap == 0) return size;
  const uint64_t lines = size / width, rest = size % width, line = uint64_t(width) + gap;
  return rest != 0 ? lines * line + rest : lines * line - gap;
}

// GX command 4, TextureCopy: word 1 the source, 2 the destination, 3 the size, 4 "Line width |
// (gap << 16)", 5 "Same as above, for the destination", 6 the flags (GSP Shared Memory). It "sets
// the Texture Copy registers": the size "in bytes" (bits 0-3 unused: 3DS GPU - gbatek.html,
// GPU_MEMCOPY_TEX_SIZE), the line widths and gaps "in 16 byte units" (GPU_External Registers).
// As DisplayTransfer (command 3), the copy is acknowledged here and not done (D10, ledger A71):
// the renderer does it from the recording (runtime/pica/transfer.h, texture_copy), so neither
// buffer is read or written here. Its end queues PPF, the transfer engine's interrupt ("Ready
// IRQ ... PPF", gbatek GPU_MEMCOPY_CNT), and GSP loads the framebuffer info "once the GPU
// finishes processing GX commands 3 or 4" (GSP Shared Memory, Framebuffer Info).
// Flags: bit 3 "TextureCopy mode"; "All bits of the control register are ignored, except ... bit
// 2, which must be set when gaps are used" (GPU_External Registers); "GSP doesn't enforce bit3",
// and without it the engine runs a DisplayTransfer. Accepted: bit 3 set and no other bit but 2;
// with bit 2 clear both gaps 0 (a contiguous copy), with it set both widths not 0. "When in
// contiguous mode the size must be at least 16; when in gap mode, the size must be at least 192"
// (else the GPU may hang), and the size register counts 16-byte units: a smaller size or one not
// a multiple of 16 stops, as does every other combination, a buffer outside linear memory and
// VRAM, and a source and destination that share a byte (no page says what the engine does then).
// The game's own copy (the final courtyard, every frame) is size 0xBB800, source width 0x3C0 gap
// 0, destination width 0x3C0 gap 0x40, flags 0xC, from VRAM 0x1F2447C0 (the top screen's 480x400
// RGBA8 colour buffer, ledger A293) to VRAM 0x1F3E3300: in 16-byte units 0x3C0 is one row of 8x8
// tiles of 480 RGBA8 pixels and 0x400 one of 512, and 0xBB800 bytes are 50 such rows, 400 lines.
void gx_texture_copy(const uint32_t* entry) {
  // PPF is not PDC: "other interrupts are only sent to the process with rendering rights".
  if (!g_right) hle_stop("TextureCopy without the rendering rights");
  const uint32_t src = entry[1], dst = entry[2], size = entry[3], flags = entry[6];
  const uint32_t in_w = (entry[4] & 0xFFFF) * 16, in_gap = (entry[4] >> 16) * 16;
  const uint32_t out_w = (entry[5] & 0xFFFF) * 16, out_gap = (entry[5] >> 16) * 16;
  const bool gaps = (flags & 4) != 0;
  if ((flags & ~0xCu) != 0 || (flags & 8) == 0 || size % 16 != 0 ||
      (gaps ? in_w == 0 || out_w == 0 || size < 192 : in_gap != 0 || out_gap != 0 || size < 16))
    hle_stop("TextureCopy size 0x%x in 0x%08x out 0x%08x flags 0x%08x", unsigned(size),
             unsigned(entry[4]), unsigned(entry[5]), unsigned(flags));
  const uint64_t in_span = gx_copy_span(size, in_w, in_gap);
  const uint64_t out_span = gx_copy_span(size, out_w, out_gap);
  if (!gx_buffer_ok(src, in_span) || !gx_buffer_ok(dst, out_span) ||
      (src < dst + out_span && dst < src + in_span))
    hle_stop("TextureCopy 0x%08x+0x%llx to 0x%08x+0x%llx", unsigned(src),
             static_cast<unsigned long long>(in_span), unsigned(dst),
             static_cast<unsigned long long>(out_span));
  capture_framebuffer_info();
  gsp_complete(kInterruptPPF);
}

}  // namespace

// "The framebuffer info structure for the top LCD is located at sharedMemBase + 0x200 +
// (clientID * 0x80)", the bottom's at + 0x240 (GSP Shared Memory, Framebuffer Info); client 0.
const uint8_t* gsp_framebuffer_info() {
  if (g_shared == nullptr || g_shared->b == 0) return nullptr;
  return reinterpret_cast<const uint8_t*>(g_shared->b + 0x200);
}

void gsp_vram_map() {
  if (!guest_range_free(kVram, kVramSize)) hle_stop("VRAM is mapped already");
  void* mapped = mmap(reinterpret_cast<void*>(kVram), kVramSize, PROT_READ,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  if (reinterpret_cast<uintptr_t>(mapped) != kVram) hle_stop("VRAM mmap failed");
  guest_range_add(kVram, kVramSize, false);   // RequestDMA makes it writable around its copy
}

// The scheduler calls this when no guest thread can run and the VBlank is the next event (threads.cpp
// idle_vblank; the owner's decision of 2026-11-25, ledger A69). If the game has registered its
// relay event and mapped the shared memory, PDC0 and then PDC1 (the VBlank of the top and the
// bottom screen) go after the unread entries of client 0's interrupt queue, as P3D does in
// gsp_raise_interrupt, and the event is returned for the scheduler to signal: "GSP fills the
// interrupt list, then triggers the event"; "PDC interrupts are sent to all processes", with
// or without the rendering rights (GSP Shared Memory, Interrupt Queue). Flags bit 0 "skip PDC":
// nothing is queued and nothing signalled. At a count of 0x20 GSP would add to the missed-PDC
// counters at +4 and +8 instead; that is not modelled: it stops. The game's reader takes every
// entry before it waits again (0x00401CB0-0x00401DDC), so its queue does not fill from here.
// The GX commands' completions come first (ledger A72): when any is pending, they, and no
// VBlank, are written after the unread entries, in the order the commands finished, and the
// event is returned; "skip PDC" does not hold them back. A full list (0x34) stops. *pair says
// whether the VBlank pair was queued: only then does the scheduler count a frame (the DSP's
// audio frames have their own grid since round 101, D23).
KObject* gsp_vblank(bool* pair) {
  *pair = false;
  if (g_interrupt_event == nullptr || g_shared->b == 0) return nullptr;
  uint8_t* list = reinterpret_cast<uint8_t*>(g_shared->b);
  if (g_done_count != 0) {   // a transfer ends long before the next VBlank
    for (uint32_t i = 0; i < g_done_count; ++i) {
      if (list[0] >= kInterruptEntries || list[1] >= kInterruptEntries)
        hle_stop("GSP interrupt queue index %u count %u", unsigned(list[0]), unsigned(list[1]));
      list[kInterruptList + (list[0] + list[1]) % kInterruptEntries] = g_done[i];
      list[1] = uint8_t(list[1] + 1);
    }
    g_done_count = 0;
    return g_interrupt_event;
  }
  if ((list[3] & 1) != 0) return nullptr;
  const uint8_t ids[2] = {kInterruptPDC0, kInterruptPDC1};
  for (const uint8_t id : ids) {
    if (list[0] >= kInterruptEntries || list[1] >= kPdcCountMax)
      hle_stop("GSP VBlank: interrupt queue index %u count %u", unsigned(list[0]),
               unsigned(list[1]));
    list[kInterruptList + (list[0] + list[1]) % kInterruptEntries] = id;
    list[1] = uint8_t(list[1] + 1);
  }
  *pair = true;
  return g_interrupt_event;
}

bool gsp_completions_pending() { return g_done_count != 0; }

// --- savestates (state.h, docs/savestate.md) ------------------------------------------------
void gsp_state_account() {   // GSP's own references (RegisterInterruptRelayQueue)
  object_account(g_interrupt_event);
  object_account(g_shared);
}

// GX completions pending at a VBlank pair cannot be: gsp_vblank queues them first and raises no
// pair while any is pending. So they are not stored, and a save that finds one is refused.
const char* gsp_state_refusal() {
  return g_done_count != 0 ? "gsp::Gpu: GX completions pending at a VBlank pair" : nullptr;
}

void gsp_state_save(StateGsp* s) {
  *s = StateGsp{};
  s->right = g_right;
  s->interrupt_event = state_index(g_interrupt_event);
  s->shared = state_index(g_shared);
}

const char* gsp_state_check(const StateGsp& s, const StateObject* objects, uint32_t n) {
  if (s.right > 1 ||
      !state_index_ok(s.interrupt_event, objects, n, ObjKind::event) ||
      !state_index_ok(s.shared, objects, n, ObjKind::memory_block) ||
      (s.interrupt_event == kStateNone) != (s.shared == kStateNone))
    return "the gsp::Gpu record is malformed";
  // gsp_vblank and the command queue write the block with no mprotect of their own, so it must
  // be read-write: RegisterInterruptRelayQueue makes it with c 3 and nothing changes that. Mapped,
  // its stored range is then writable (memory_state_made_check: writable == (c == 3)).
  if (s.shared != kStateNone && objects[s.shared].c != 3)
    return "the gsp::Gpu shared block is not read-write (its permission is not 3)";
  return nullptr;
}

void gsp_state_load(const StateGsp& s, KObject* const* objects) {
  g_right = s.right != 0;
  g_interrupt_event = state_object(s.interrupt_event, objects);
  g_shared = state_object(s.shared, objects);
}

bool gsp_idle_possible() {   // gsp_vblank would return the event: the same conditions, no writes
  if (g_interrupt_event == nullptr || g_shared->b == 0) return false;
  return g_done_count != 0 || (reinterpret_cast<const uint8_t*>(g_shared->b)[3] & 1) == 0;
}

void gsp_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x00160042: {  // AcquireRight (docs/reference/GSPGPU_AcquireRight - 3dbrew.html)
      // Word 1 the flag ("normally zero"; non-zero asks for more hardware initialization),
      // 2 the descriptor 0x0, 3 the process handle. The game sends 0 and the current process
      // (site 0x0030DDD0). Only one process exists here, so nobody else holds the rights.
      // Round 135: on its wake-up from the Home Menu the game acquires the rights twice with no
      // release between: sub_0030D69C calls 0x002DC008(1) at 0x0030D85C and again at 0x0030D9C0
      // for the wake-up commands 10 and 11, and takes a failed AcquireRight as fatal (0x002DC024,
      // 0x002DC060). So a holder's AcquireRight succeeds and changes nothing (one ReleaseRight
      // frees the rights, as the game releases once, 0x002DC044). ASSUMPTION: GSP answers the
      // holder's AcquireRight with success; flips if a 3DS is seen to fail it (then the game
      // would not survive HOME there).
      if (cmd[1] != 0 || cmd[2] != 0 || cmd[3] != kHandleCurrentProcess)
        hle_stop("AcquireRight flag 0x%x process 0x%08x", unsigned(cmd[1]), unsigned(cmd[3]));
      g_right = true;
      cmd[0] = ipc_header(0x16, 1, 0);
      cmd[1] = 0;               // result; the game does not read it (0x004017A8)
      return;
    }
    case 0x00170000:  // ReleaseRight (docs/reference/GSPGPU_ReleaseRight - 3dbrew.html)
      // No request words; the reply is the result. "Releases rights to the GPU. Only one process
      // can have rendering rights at a time." The game releases them after a HOME notification,
      // once the DSP sleeps (from 0x002DC048, site 0x00489E9C), so that the Home Menu can take
      // them; a GX command or SaveVramSysArea without them stops, as before AcquireRight, and
      // AcquireRight may come again. VBlanks go on: "PDC interrupts are sent to all processes",
      // with or without the rights (GSP Shared Memory - 3dbrew.html, Interrupt Queue). Round 135.
      if (!g_right) hle_stop("ReleaseRight without the rendering rights");
      g_right = false;
      cmd[0] = ipc_header(0x17, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00190000:  // SaveVramSysArea (docs/reference/GSPGPU_SaveVramSysArea - 3dbrew.html)
      // No request words; the reply is the result. "This saves the contents of VRAM. This also
      // DMAs the current framebuffers' data into VRAM." The game sends it after a HOME
      // notification, before JumpToHomeMenu (round 132). Only this process writes VRAM here
      // (through GSP), and while the Home Menu would run nothing does, so there is nothing to
      // save. ASSUMPTION: the framebuffers' copy into VRAM is for the Home Menu, which is
      // absent, and the game does not read it; flips if the game is seen to read VRAM for it.
      if (!g_right) hle_stop("SaveVramSysArea without the rendering rights");
      cmd[0] = ipc_header(0x19, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x001A0000:  // RestoreVramSysArea (docs/reference/GSPGPU_RestoreVramSysArea - 3dbrew.html)
      // No request words; the reply is the result. "This restores the contents of VRAM. This
      // also restores the LCD hw registers values ... using the saved state from
      // GSPGPU:SaveVramSysArea." The game sends it on its wake-up from the Home Menu, after
      // AcquireRight (site 0x00493E48 from 0x0030D868). No Home Menu ran here, so neither VRAM
      // nor the LCD registers were touched since SaveVramSysArea (which saved nothing): there is
      // nothing to restore, and nothing is done. Round 135.
      if (!g_right) hle_stop("RestoreVramSysArea without the rendering rights");
      cmd[0] = ipc_header(0x1A, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00180000: {  // ImportDisplayCaptureInfo
                        // (docs/reference/GSPGPU_ImportDisplayCaptureInfo - 3dbrew.html)
      // No request words. Reply header 0x00180240, the result, then the capture info of the top
      // screen (words 2-5) and of the bottom screen (6-9): left framebuffer VA, right VA "(top
      // screen only)", format, stride: "the new framebuffers (the ones that will be displayed
      // next frame, after VBlank) for the process with GPU rights". GSP takes them from the
      // framebuffer info the game writes (GSP Shared Memory, Framebuffer Info: the header's
      // byte 0 the entry index, then entries of 7 words: active framebuffer, left VA, right
      // VA, stride, format, ...); here that is the entry at the index, the one GSP loads after
      // GX command 3 or 4. The game sends it after a HOME notification (0x00493DCC) and keeps
      // the bottom screen's right VA only after overwriting it with its left VA (0x00493E28),
      // so that word is 0 (not on the page).
      if (!g_right) hle_stop("ImportDisplayCaptureInfo without the rendering rights");
      const uint8_t* info = gsp_framebuffer_info();
      if (info == nullptr) hle_stop("ImportDisplayCaptureInfo before the shared memory is mapped");
      cmd[0] = 0x00180240;      // as on the page
      cmd[1] = 0;               // result
      for (uint32_t screen = 0; screen < 2; ++screen) {
        const uint8_t* header = info + 0x40 * screen;
        if (header[0] > 1) hle_stop("ImportDisplayCaptureInfo entry index %u", unsigned(header[0]));
        uint32_t entry[7];
        memcpy(entry, header + 4 + 0x1C * header[0], sizeof entry);
        uint32_t* out = cmd + 2 + 4 * screen;
        out[0] = entry[1];                         // left framebuffer VA
        out[1] = screen == 0 ? entry[2] : 0;       // right framebuffer VA, top screen only
        out[2] = entry[4];                         // format
        out[3] = entry[3];                         // stride
      }
      return;
    }
    case 0x00130042: {  // RegisterInterruptRelayQueue
                        // (docs/reference/GSPGPU_RegisterInterruptRelayQueue - 3dbrew.html)
      // Word 1 the flags, 2 the descriptor 0x0, 3 the event handle. The game sends flags 1
      // and an event it has just made (sites 0x0040211C, 0x00401A00).
      if (g_interrupt_event != nullptr) hle_stop("RegisterInterruptRelayQueue twice");
      KObject* event = handle_get(cmd[3], ObjKind::event);
      if (cmd[1] != 1 || cmd[2] != 0 || event == nullptr)
        hle_stop("RegisterInterruptRelayQueue flags 0x%x handle 0x%08x", unsigned(cmd[1]),
                 unsigned(cmd[3]));
      object_retain(event);
      g_interrupt_event = event;
      g_shared = object_new(ObjKind::memory_block);
      g_shared->a = kSharedSize;   // a memory block's KObject::a is its size
      g_shared->c = 3;             // read-write, as the game maps it (0x0030DD24)
      object_retain(g_shared);
      // Result 0 and thread index 0, the first and only client (ledger A52). The game takes
      // the index as its client id in the shared memory and maps the block next.
      cmd[0] = ipc_header(0x13, 2, 2);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // GSP module thread index
      cmd[3] = 0;               // translate descriptor 0x0: one handle, copied (reference, IPC)
      cmd[4] = handle_open(g_shared);
      return;
    }
    case 0x000C0000: {  // TriggerCmdReqQueue
                        // (docs/reference/GSPGPU_TriggerCmdReqQueue - 3dbrew.html)
      // Runs the queue on the calling thread until it is empty (GSP Shared Memory, GX Command
      // Queue): GSP adds 1 to the index and takes 1 from the count before each command. The
      // game sends this when its count goes from 0 to 1 (0x002C1958), site 0x004A0810.
      if (g_shared == nullptr || g_shared->b == 0)
        hle_stop("TriggerCmdReqQueue before the shared memory is mapped");
      uint8_t* queue = reinterpret_cast<uint8_t*>(g_shared->b + kQueue);
      if (queue[2] != 0 || queue[3] != 0)
        hle_stop("TriggerCmdReqQueue status 0x%x flags 0x%x", unsigned(queue[2]),
                 unsigned(queue[3]));
      while (queue[1] != 0) {
        const uint32_t index = queue[0];
        if (index >= kQueueEntries || queue[1] > kQueueEntries)
          hle_stop("TriggerCmdReqQueue index %u count %u", unsigned(index), unsigned(queue[1]));
        const uint32_t* entry = reinterpret_cast<const uint32_t*>(queue + 0x20 + 0x20 * index);
        // Header byte 0 is the command, byte 2 bit 0 "stop processing further commands". Byte
        // 3 "fail if GSP is busy": nothing is ever busy, every command ends before the reply.
        const uint32_t id = entry[0] & 0xFF;
        if (id == 2 || id > 5 || (entry[0] & 0x10000) != 0)   // 2 MemoryFill: not yet
          hle_stop("TriggerCmdReqQueue GX command 0x%08x", unsigned(entry[0]));
        queue[0] = uint8_t((index + 1) % kQueueEntries);
        queue[1] = uint8_t(queue[1] - 1);
        capture_gx(entry);
        if (id == 0)
          gx_request_dma(entry);
        else if (id == 1)
          gx_process_command_list(entry);
        else if (id == 3)
          gx_display_transfer(entry);
        else if (id == 4)
          gx_texture_copy(entry);
        else
          gx_flush_cache_regions(entry);
      }
      cmd[0] = ipc_header(0xC, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x00080082: {  // FlushDataCache (docs/reference/GSPGPU_FlushDataCache - 3dbrew.html)
      // Word 1 the address, 2 the size, 3 zero, 4 the process handle; "the address must be
      // within the linearmem region" (0x14000000, 0x08000000 bytes: Memory layout). The game
      // sends a buffer of its own and the current process (0x00453F48, request at 0x004663A8;
      // callers 0x002BAD50, 0x002C165C, 0x002D158C, 0x002D15B8, none of which reads the
      // result). Our GPU reads nothing from guest memory yet, so there is nothing to flush
      // (ledger A64, as A54 for FlushCacheRegions); a buffer elsewhere stops.
      const uint32_t addr = cmd[1], size = cmd[2];
      // guest_range_ok holds only inside one region we mapped, and the linear heap ends at
      // 0x1C000000, so a buffer that starts in it also ends in it.
      if (cmd[3] != 0 || cmd[4] != kHandleCurrentProcess || addr < 0x14000000 ||
          addr >= 0x1C000000 || !guest_range_ok(addr, size))
        hle_stop("FlushDataCache 0x%08x+0x%x process 0x%08x", unsigned(addr), unsigned(size),
                 unsigned(cmd[4]));
      capture_memory(addr, size);   // what the GPU sees there from now on (ledger A111)
      cmd[0] = ipc_header(0x8, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x001E0080: {  // SetInternalPriorities
                        // (docs/reference/GSPGPU_SetInternalPriorities - 3dbrew.html)
      // Word 1 the priority of GSP's thread for this session, 2 that of its command queue
      // reader; both must be < 0x40. Here GSP has no threads of its own: every command runs
      // on the calling thread, so the values change nothing (ledger A63). The game sends
      // 0x19 and 0x1A (0x0041BD54 with mode 1 from 0x0041679C; request at 0x004236FC) and
      // does not read the result (0x004167A0).
      if (cmd[1] != 0x19 || cmd[2] != 0x1A)
        hle_stop("SetInternalPriorities 0x%x 0x%x", unsigned(cmd[1]), unsigned(cmd[2]));
      cmd[0] = ipc_header(0x1E, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x000B0040:  // SetLcdForceBlack (docs/reference/GSPGPU_SetLcdForceBlack - 3dbrew.html)
      // Word 1 "u8 Black color fill flag": only its low byte - the game stores a byte into a
      // word whose other bytes are left from earlier requests (0x0040205C). Nothing is shown
      // on a screen in M2 (the owner's rule D10), so neither value changes anything (ledger
      // A75); "Usually not" needing the rights (GSP Services) and no other process holds them.
      // Reply: header and result; the game does not read it (0x003FD3F8).
      cmd[0] = ipc_header(0xB, 1, 0);
      cmd[1] = 0;               // result
      return;
    default:
      hle_stop("service gsp::Gpu command 0x%08x", unsigned(cmd[0]));
  }
}
