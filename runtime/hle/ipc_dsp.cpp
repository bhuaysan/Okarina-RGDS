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

}  // namespace

// The audio frame (the owner's rule D9, ledger A78). docs/reference/DSP_RegisterInterruptEvents
// - 3dbrew.html: an interrupt-2 event "is signalled when data is available on the related pipe
// or when a related event occurs"; DSP Memory Region - 3dbrew.html: the DSP works in audio
// frames ("160 samples per audio frame"); DSP_GetSemaphoreEventHandle - 3dbrew.html: the
// application finishes its writes "this audio frame". No page says more, so a frame is the
// signal alone: no pipe data, no DSP memory written (no frame count, no samples). A DSP not
// yet started by the start-up pipe write runs no frames. The scheduler signals the event
// (threads.cpp idle_vblank), after the VBlank pair.
KObject* dsp_audio_frame() {
  return g_pipe_written ? g_pipe_event : nullptr;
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
