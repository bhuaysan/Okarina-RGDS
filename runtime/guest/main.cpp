// guest <code.elf> [--romfs <file>:<offset>:<size>] [--save-dir <dir>] [--frames <n>]
//       [--stop-at-frame <n>]
//       [--input-script <file>] [--capture <dir>] [--boundary <file>] [--measure <n>]
//       [--record-input <file>] [--gx-hash <n>] [--lever <mask>]
//       [--state-save-at <frame> <dir>] [--state-load <dir>] [--state-saves live|copy]
//       [--state-part-fd <n>]
//
// Loads the decoded 3DS program and runs it natively. --romfs names the RomFS level-3 image in
// the user's own file, as `romtool romfs-range` prints it; without it, opening the RomFS stops.
// --save-dir names the host directory of the game's save data (default build/save).
// --frames ends the run at the first idle after n VBlank pairs (1 to 999999999); without it,
// a game that keeps running is ended only by the runner's time limit.
// --stop-at-frame n stops the run at the point --frames n would end it, as an unimplemented
// request would: "guest: STOP forced at frame n (test)", exit 3 (to try the app's STOP path).
// --input-script names a text file of the buttons to hold from given frames on
// (docs/guest-process.md §11); without it no button is ever pressed.
// --capture names a directory that receives a recording of what the game hands to the GPU,
// frame by frame (docs/pica-capture.md); without it nothing is recorded.
// --boundary names the boundary file the app created (runtime/shared/boundary.h, ROADMAP D17):
// the same frame records are published into its frame queue, one per frame, waiting for the app
// while its three slots are full (round 078).
// --measure, with --capture or --boundary, prints the guest's frame time split into stages as a
// mean per frame over every n frames: "guest: MEASURE frames a-b ..." (round 089).
// --gx-hash <n> (round 150) prints the GX fingerprint (the command lists handed to the GPU,
// counted and hashed) every n frames: "guest: gx frame <f> lists <c> hash <h>".
// --record-input (round 150) names a file that receives the input the game was given from the
// app (--boundary) as an --input-script that replays it; refused with --input-script and with
// --state-load (a save goes on recording; a loaded run's recording would not replay from the start).
// --audio-out names a WAV file (32728 Hz, stereo, s16) that receives every audio frame the
// DSP's mixer makes (round 098); without it nothing is written, and the run is the same.
// --lever <mask> (ROADMAP D39) turns experimental levers on, one bit each (ipc.h kLever*); a lever
// changes how fast the guest runs, never what it does, so nothing is printed and the log is the
// same with and without it - except kLeverDivider1, which makes the game draw every VBlank and so
// run twice as fast (ROADMAP item 111): it prints "guest: lever divider 1".
// --state-save-at <frame> <dir> (ROADMAP D43, docs/savestate.md) writes a savestate into <dir>
// at that VBlank pair and the run goes on ("guest: STATE saved ..."); a moment that cannot be
// saved is refused by name ("guest: STATE refused at frame <n>: ...") and the run goes on as
// well. --state-load <dir> starts the process from such a state, with the same image; a state
// that does not fit is refused (exit 2) before the guest runs. With --capture or --boundary the
// frame records go on from the state's frame (docs/savestate.md, "Frame records"); with
// --boundary a save asks the app for the renderer's part, and the app may ask for a save or a
// load at any VBlank pair (runtime/shared/boundary.h, "Savestates"). --state-saves (with
// --state-load; ROADMAP D43) says what the load does with --save-dir: "copy" (the default, the
// host's) brings the state's save files into an empty one; "live" (the app's on the device)
// leaves the player's save files in it as they are.
// The title (runtime/guest/title.h, ROADMAP item 145): the row whose hash is the decoded image's
// gives the addresses the guest patches and cfg:u's region and language. An image without a row
// gets none of them: a lever that patches is refused, and its first region or language request to
// cfg:u stops naming the image's hash. --title usa|eur|jpn names the row for an image without
// one (the synthetic programs that carry a title's patch sites or ask cfg:u); an image with a
// row is refused with another row's name. --language <code> is the player's language as Android
// names it (the app passes Locale.getLanguage()); cfg:u's language block answers the row's value
// for it when the game offers it, else the row's default (English; JPN's 0). Without it: the
// default.
// Every line this process prints about itself starts with "guest: "; the exit code says how
// the run ended:
//   0  the program called ExitProcess
//   2  the image could not be loaded or patched, an option was refused, or the --capture
//      recording could not be written (the reason is printed)
//   3  the program issued a service call that has no handler yet (printed as STOP)
//   4  --frames: the game ran the frames it was given (printed as END)
//   5  --boundary: the app asked the guest to stop (printed as END)
//   6  --boundary: the app is gone, found at a wait's timeout (printed as END)
//   7  --boundary: the app asked for a load; it starts a new guest from the state (printed as END)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "../hle/boots.h"
#include "../hle/interp.h"
#include "../hle/ipc.h"
#include "../shared/boundary.h"
#include "../hle/state.h"
#include "../hle/svc_handlers.h"
#include "guest.h"
#include "title.h"

__thread GuestCpu g_cpu __attribute__((tls_model("local-exec")));
extern "C" void svc_common();   // entry.s

namespace {
// The poll yield (ROADMAP D30 as amended by the owner on 2026-12-04, round 200): the game's movie
// thread (a Sheikah stone's vision; made by CreateThread at priority 0x34 after the y2r:u set-up
// sub_004934D0) runs the state loop sub_004946B4, which reads its state byte under a lock
// (sub_00306A34 / 0x003069CC) and branches back while it is above 1 - `bhi 0x004946D8` at
// 0x00494BE4 - without a service call in states 2, 6, 10 and 11's waits (REA
// ev_66b7db416fdfdfe7383234444100fca7a0dff34d52b9a4e24af0800869797f10). Its waker, the main thread
// (0x30), sleeps on the virtual clock, which moves only when no thread can run: without this the
// run hangs. The branch becomes `bhi <stub>`; the stub enters svc_common with kSvcPollYield
// (svc_handlers.h) and goes on at the branch's target, 0x004946D8, as the branch would
// (threads_poll_yield: the poller waits for the next idle event). The fall-through (state 0 or 1:
// the loop's end) is unchanged. The stub has the layout of patch.cpp's service-call stubs
// (docs/guest-process.md section 5), its "site + 4" word the branch target; it sits in the stub
// area's last page after the panel lever's stub. Applied after state_image_set, as the levers:
// the image hash, and so every savestate, is the same with it. The addresses above are USA Rev
// 1's; each title's are its row's (title.cpp, docs/spikes/S38-regions.md), the word the same in
// all three. Only for an image with a row (an image without one is stopped by its first cfg:u
// request, ipc_cfg.cpp) and when the site lies in the image's code: the synthetic programs have
// none there unless they mean to (t_poll_yield); an image whose word there differs is refused by
// name.
// A8.8.18 B A1: cond 1010 imm24, target = site + 8 + imm24 * 4; 0x8AFFFEBB is `bhi` (cond 1000)
// to site - 0x50C, the row's poll_resume.
constexpr uint32_t kPollSiteWord = 0x8AFFFEBBu;
constexpr uint32_t kPollStub = kStubBase + kStubSize - kPage + 0x100;

// The refusals that name a title or an image hash.
char g_why[160];

bool poll_patch(const Image& image, const Title* title, unsigned stub_bytes, const char** why) {
  if (title == nullptr) return true;
  const uint32_t site = title->poll_site, resume = title->poll_resume;
  if (site < image.exec_addr || site + 4 > image.exec_addr + image.exec_size) return true;
  if (*reinterpret_cast<const uint32_t*>(site) != kPollSiteWord) {
    snprintf(g_why, sizeof g_why, "poll yield: the movie thread's branch is not this image's (%s's code.elf only)",
             title->name);
    *why = g_why;
    return false;
  }
  if (stub_bytes > kStubSize - kPage) {
    *why = "poll yield: the stub area's last page is in use";
    return false;
  }
#if defined(__aarch64__)
  // The 64-bit guest translates the stub as it does the game: the call, then the branch back.
  const uint32_t code[] = {
      0xEF000000u | kSvcPollYield,
      0xEA000000u | (((resume - (kPollStub + 4 + 8)) >> 2) & 0x00FFFFFFu),
  };
#else
  const uint32_t code[] = {
      0xE52DE004u,   // push {lr}
      0xE59FE000u,   // ldr lr, [pc, #0]   -> the word at +0x0C
      0xE12FFF3Eu,   // blx lr             -> lr = +0x0C, the literal table svc_common reads
      uint32_t(reinterpret_cast<uintptr_t>(&svc_common)),
      resume,   // where the game goes on: the branch's target
      kSvcPollYield,
  };
#endif
  void* page = reinterpret_cast<void*>(kPollStub & ~(kPage - 1));
  if (mprotect(page, kPage, PROT_READ | PROT_WRITE) != 0) {
    *why = "poll yield: cannot open the stub page for writing";
    return false;
  }
  memcpy(reinterpret_cast<void*>(kPollStub), code, sizeof code);
  if (mprotect(page, kPage, PROT_READ | PROT_EXEC) != 0) {
    *why = "poll yield: cannot give the stub page back its protection";
    return false;
  }
  __builtin___clear_cache(reinterpret_cast<char*>(kPollStub), reinterpret_cast<char*>(kPollStub) + sizeof code);
  void* site_page = reinterpret_cast<void*>(site & ~(kPage - 1));
  if (mprotect(site_page, kPage, PROT_READ | PROT_WRITE) != 0) {
    *why = "poll yield: cannot open the page for writing";
    return false;
  }
  *reinterpret_cast<uint32_t*>(site) =
      (kPollSiteWord & 0xFF000000u) | (((kPollStub - (site + 8)) >> 2) & 0x00FFFFFFu);
  // The page gets back what protect_image gave it: code (read, execute) in the game; a synthetic
  // program with one writable segment keeps it writable too.
  const int prot = PROT_READ | PROT_EXEC | (guest_range_writable(site & ~(kPage - 1), kPage) ? PROT_WRITE : 0);
  if (mprotect(site_page, kPage, prot) != 0) {
    *why = "poll yield: cannot give the page back its protection";
    return false;
  }
  __builtin___clear_cache(reinterpret_cast<char*>(site), reinterpret_cast<char*>(site + 4));
  return true;
}

// --lever's kLeverDivider1 (ROADMAP item 111, docs/spikes/S22-frame-divider.md): the game's frame
// start (0x0041AF08, called from 0x00419928) sets its present's earliest VBlank to the top-VBlank
// count + 2 (`add r0, r0, #2` at 0x0041AF74), and the present (0x003FD27C) waits in 0x003101DC
// until the count reaches it, then adds count - earliest + 2 to a saturating field (`add r1, r1,
// #2` at 0x003FD3C4). Both immediates become 1: the game draws every VBlank. Only these two words
// of a title's code.elf (USA Rev 1's above; each title's row in title.cpp, the words the same),
// checked before they are changed; an image without a row or with other words is refused by name.
// After state_image_set: the state's image hash is the unpatched image's, so a state saved with the
// lever loads without it and the other way round (the game's data is the same either way).
// A8.8.5 ADD (immediate) A1: cond 0010 100S Rn Rd imm12; Rd = Rn = r0 and r1, S = 0, imm12 = 2 -> 1.
struct DividerWord {
  uint32_t addr, from, to;
};

// An image without a row: `what` and the image's hash, for the refusal.
const char* unknown_title(const char* what, uint64_t image_hash) {
  snprintf(g_why, sizeof g_why, "%s: image 0x%016llx is not a known title (runtime/guest/title.cpp)", what,
           (unsigned long long)image_hash);
  return g_why;
}

bool divider_patch(const Image& image, const Title* title, uint64_t image_hash, const char** why) {
  if (title == nullptr) {
    *why = unknown_title("divider 1", image_hash);
    return false;
  }
  const DividerWord kDividerWords[] = {{title->divider_frame, 0xE2800002u, 0xE2800001u},
                                       {title->divider_present, 0xE2811002u, 0xE2811001u}};
  for (const DividerWord& w : kDividerWords) {
    if (w.addr < image.exec_addr || w.addr + 4 > image.exec_addr + image.exec_size ||
        *reinterpret_cast<const uint32_t*>(w.addr) != w.from) {
      snprintf(g_why, sizeof g_why, "divider 1: the divider's words are not this image's (%s's code.elf only)",
               title->name);
      *why = g_why;
      return false;
    }
  }
  for (const DividerWord& w : kDividerWords) {
    // The executable segment is R+X after protect_image(); one page is opened for the write.
    void* page = reinterpret_cast<void*>(w.addr & ~(kPage - 1));
    if (mprotect(page, kPage, PROT_READ | PROT_WRITE) != 0) {
      *why = "divider 1: cannot open the page for writing";
      return false;
    }
    *reinterpret_cast<uint32_t*>(w.addr) = w.to;
    if (mprotect(page, kPage, PROT_READ | PROT_EXEC) != 0) {
      *why = "divider 1: cannot give the page back its protection";
      return false;
    }
    __builtin___clear_cache(reinterpret_cast<char*>(w.addr), reinterpret_cast<char*>(w.addr + 4));
  }
  return true;
}

// --lever's kLeverPanel (ROADMAP item 111 (b), docs/spikes/S23-full-panel-top.md): the game's
// camera update 0x00478DEC builds the camera's three perspective matrices (at camera+84, +148,
// +212) from a vertical angle: y = cos/sin of half of it (sincos 0x0036C258, quotient at 0x00478EDC,
// 0x00479000-0x0047900C), x = y / aspect (aspect = viewport width / height, 400/240, at camera+36),
// and stores y with `vstr s0, [r5, #20]` at 0x00478F30, 0x00478FD8 and 0x0047905C. Each of the
// three becomes `bl` to one stub that stores 0.8 * y instead: the view covers 1.25 times more along
// the screen's vertical axis and the same horizontally (4:3 instead of 5:3), the picture is drawn
// squashed into the same 400x240 and the app stretches the top by 1.25 vertically. Everything the
// game derives from these matrices (the stereo pair, built by 0x00300C58 from the matrix's frustum,
// and what the rest reads) sees the widened view. Only these three words of a title's code.elf
// (USA Rev 1's above; each title's row in title.cpp, the word the same), checked before they are
// changed; an image without a row or with another word is refused by name. After
// state_image_set, as the divider: a state loads with and without the lever.
// The stub sits in the last page of the stub area (guest.h kStubBase/kStubSize), above what
// apply_patches used (its stub_bytes), and keeps every register but lr: s15 is saved on the stack
// (entry.s's rule: handlers leave d0-d15 as they found them; this is the game's own code path).
// Encodings (ARM ARM A8.8.336 VLDR, A8.8.351 VMUL, A8.8.414 VSTR, A8.8.367/368 VPUSH/VPOP single,
// A8.8.27 BX), checked against llvm-mc's: the sites' original `vstr s0, [r5, #20]` is 0xED850A05.
constexpr uint32_t kPanelSiteWord = 0xED850A05u;
constexpr uint32_t kPanelStub = kStubBase + kStubSize - kPage;
constexpr uint32_t kPanelStubCode[] = {
    0xED6D7A01u,  // vpush {s15}
    0xEDDF7A03u,  // vldr s15, [pc, #12]  -> the word after bx lr
    0xEE607A27u,  // vmul.f32 s15, s0, s15
    0xEDC57A05u,  // vstr s15, [r5, #20]
    0xECFD7A01u,  // vpop {s15}
    0xE12FFF1Eu,  // bx lr
    0x3F4CCCCDu,  // 0.8f: 240 / 300, the 5:3 screen's height over a 4:3 one of the same width
};

bool panel_patch(const Image& image, const Title* title, uint64_t image_hash, unsigned stub_bytes,
                 const char** why) {
  if (title == nullptr) {
    *why = unknown_title("panel", image_hash);
    return false;
  }
  for (uint32_t at : title->panel_sites) {
    if (at < image.exec_addr || at + 4 > image.exec_addr + image.exec_size ||
        *reinterpret_cast<const uint32_t*>(at) != kPanelSiteWord) {
      snprintf(g_why, sizeof g_why, "panel: the camera's words are not this image's (%s's code.elf only)",
               title->name);
      *why = g_why;
      return false;
    }
  }
  if (stub_bytes > kStubSize - kPage) {
    *why = "panel: the stub area's last page is in use";
    return false;
  }
  void* stub = reinterpret_cast<void*>(kPanelStub);
  if (mprotect(stub, kPage, PROT_READ | PROT_WRITE) != 0) {
    *why = "panel: cannot open the stub page for writing";
    return false;
  }
  memcpy(stub, kPanelStubCode, sizeof kPanelStubCode);
  if (mprotect(stub, kPage, PROT_READ | PROT_EXEC) != 0) {
    *why = "panel: cannot give the stub page back its protection";
    return false;
  }
  __builtin___clear_cache(static_cast<char*>(stub), static_cast<char*>(stub) + sizeof kPanelStubCode);
  for (uint32_t at : title->panel_sites) {
    void* page = reinterpret_cast<void*>(at & ~(kPage - 1));
    if (mprotect(page, kPage, PROT_READ | PROT_WRITE) != 0) {
      *why = "panel: cannot open the page for writing";
      return false;
    }
    // A8.8.25 BL (immediate) A1: cond 1011 imm24, target = at + 8 + imm24 * 4.
    *reinterpret_cast<uint32_t*>(at) = 0xEB000000u | (((kPanelStub - (at + 8)) >> 2) & 0x00FFFFFFu);
    if (mprotect(page, kPage, PROT_READ | PROT_EXEC) != 0) {
      *why = "panel: cannot give the page back its protection";
      return false;
    }
    __builtin___clear_cache(reinterpret_cast<char*>(at), reinterpret_cast<char*>(at + 4));
  }
  return true;
}

// --lever's kLeverInterp (runtime/hle/interp.cpp says what each call does and what was found): the
// main loop's `bl` to the draw, and four places inside the draw, go to stubs. The draw (USA Rev 1's
// 0x00418B88):
//   +0x028  bl <sort>              the stub leaves the sort out when it was done
//   +0x658  ldr r0, [sp, #0x9ac]   the seven updates begin; they end at +0x6CC. They leave r5 and
//                                  three addresses on the stack for later (0x00419204-0x0041924C),
//                                  which the stub makes itself when it leaves them out
//   +0x6CC  ldr r0, [r4, #0xfc]    the scene begins
//   +0xC58  ldr r7, =0x401         the bottom screen begins; the stub may go to the present's call
//                                  at +0xD40 instead, with 0x400 (the top alone) for 0x402 (both)
// The true picture is drawn by a branch with the game's own return address: while it waits for its
// VBlank nothing of the stubs is on the stack, and a savestate made there loads without the lever.
// The answer comes in r2, and r0-r3, r12 and the flags are free at each of the places.
// Each word is checked before any is changed. After state_image_set, as the divider. The stubs sit
// in the stub area's last page, after the poll yield's.
constexpr uint32_t kInterpStub = kStubBase + kStubSize - kPage + 0x200;
constexpr uint32_t kDrawSort = 0x28, kDrawUpdates = 0x658, kDrawScene = 0x6CC, kDrawBottom = 0xC58, kDrawPresent = 0xD40;

// A8.8.18 B and A8.8.25 BL (immediate) A1: imm24 = (target - (at + 8)) / 4.
constexpr uint32_t kB = 0xEA000000u, kBeq = 0x0A000000u, kBne = 0x1A000000u, kBl = 0xEB000000u;
constexpr uint32_t branch_word(uint32_t op, uint32_t at, uint32_t target) {
  return op | (((target - (at + 8)) >> 2) & 0x00FFFFFFu);
}
uint32_t branch_target(uint32_t at, uint32_t word) { return at + 8 + uint32_t(int32_t(word << 8) >> 6); }

constexpr uint32_t kNop = 0xE1A00000u;   // mov r0, r0

struct StubWriter {
  uint32_t base = kInterpStub;
  uint32_t code[128];
  uint32_t n = 0;
  uint32_t at() const { return base + n * 4; }
  void op(uint32_t w) { code[n++] = w; }
  void branch(uint32_t kind, uint32_t target) { op(branch_word(kind, at(), target)); }
  uint32_t later() { return n++; }   // a branch to a place not written yet
  void here(uint32_t from, uint32_t kind) { code[from] = branch_word(kind, base + from * 4, at()); }
  void call(uint32_t number) {
#if defined(__aarch64__)
    for (int i = 0; i < 5; ++i) op(kNop);   // the calls stand at the same addresses in both guests
    op(0xEF000000u | number);   // the 64-bit guest translates it
#else
    op(0xE52DE004u);            // as poll_patch's stub
    op(0xE59FE000u);
    op(0xE12FFF3Eu);
    op(uint32_t(reinterpret_cast<uintptr_t>(&svc_common)));
    op(at() + 8);               // it goes on after the number
    op(number);
#endif
  }
};

struct SiteWord { uint32_t at, word; };

// Writes the stub into the stub area's last page, then each site's new word.
bool place_stub(const char* what, const StubWriter& s, const SiteWord* sites, size_t count, const char** why) {
  const auto write = [](uint32_t at, const uint32_t* words, uint32_t n) {
    void* page = reinterpret_cast<void*>(at & ~(kPage - 1));
    if (mprotect(page, kPage, PROT_READ | PROT_WRITE) != 0) return false;
    memcpy(reinterpret_cast<void*>(at), words, n * 4);
    if (mprotect(page, kPage, PROT_READ | PROT_EXEC) != 0) return false;
    __builtin___clear_cache(reinterpret_cast<char*>(at), reinterpret_cast<char*>(at + n * 4));
    return true;
  };
  bool ok = write(s.base, s.code, s.n);
  for (size_t i = 0; ok && i < count; ++i) ok = write(sites[i].at, &sites[i].word, 1);
  if (ok) return true;
  snprintf(g_why, sizeof g_why, "%s: cannot open a page for writing or give it back its protection", what);
  *why = g_why;
  return false;
}

bool interp_patch(const Image& image, const Title* title, uint64_t image_hash, unsigned stub_bytes,
                  const char** why) {
  if (title == nullptr) {
    *why = unknown_title("interp", image_hash);
    return false;
  }
  const uint32_t site = title->draw_call;
  if (site == 0) {
    snprintf(g_why, sizeof g_why, "interp: the draw's call is not known for %s", title->name);
    *why = g_why;
    return false;
  }
  const auto read = [&image](uint32_t at) {
    return at >= image.exec_addr && at <= image.exec_addr + image.exec_size - 4 && (at & 3) == 0
               ? *reinterpret_cast<const uint32_t*>(at) : 0u;
  };
  const uint32_t draw = branch_target(site, read(site));
  const uint32_t sort = branch_target(draw + kDrawSort, read(draw + kDrawSort));
  if ((read(site) >> 24) != 0xEB || (read(draw + kDrawSort) >> 24) != 0xEB ||
      read(draw) != 0xE92D5FF3u ||                  // push {r0, r1, r4-r12, lr}
      read(draw + kDrawUpdates) != 0xE59D09ACu || read(draw + kDrawScene) != 0xE59400FCu ||
      read(draw + kDrawBottom) != 0xE59F70FCu || read(draw + kDrawBottom + 8 + 0xFC) != 0x401u ||
      read(draw + kDrawPresent) != 0xE12FFF33u) {   // blx r3
    snprintf(g_why, sizeof g_why, "interp: the draw's words are not this image's (%s's code.elf only)", title->name);
    *why = g_why;
    return false;
  }
  if (stub_bytes > kStubSize - kPage) {
    *why = "interp: the stub area's last page is in use";
    return false;
  }
  StubWriter s;
  SiteWord sites[5];
  // The main loop's call: r0 the renderer, r1 the state, lr the game's.
  sites[0] = {site, branch_word(kBl, site, s.at())};
  s.call(kSvcInterpBegin);
  s.op(0xE3520000u);             // cmp r2, #0
  const uint32_t once = s.later();
  s.op(0xE92D4007u);             // push {r0, r1, r2, lr}
  s.branch(kBl, draw);
  s.op(0xE8BD4007u);             // pop {r0, r1, r2, lr}
  s.call(kSvcInterpEnd);
  s.op(kNop);                    // the 64-bit guest names a call before a branch by the branch's target
  s.here(once, kBeq);
  s.branch(kB, draw);
  // The sort: r0 the queue, r1 the view matrix.
  sites[1] = {draw + kDrawSort, branch_word(kBl, draw + kDrawSort, s.at())};
  s.op(0xE92D4010u);             // push {r4, lr}
  s.call(kSvcInterpSort);
  s.op(0xE3520000u);
  s.op(branch_word(kBl & 0x0FFFFFFFu, s.at(), sort));   // bleq <sort>
  s.call(kSvcInterpCamera);
  s.op(0xE8BD8010u);             // pop {r4, pc}
  // The updates.
  sites[2] = {draw + kDrawUpdates, branch_word(kB, draw + kDrawUpdates, s.at())};
  s.call(kSvcInterpUpdates);
  s.op(0xE3520000u);
  s.op(0x059D09ACu);             // ldreq r0, [sp, #0x9ac]
  s.branch(kBeq, draw + kDrawUpdates + 4);
  s.op(0xE2845A07u);             // add r5, r4, #0x7000
  s.op(0xE2840A05u);             // add r0, r4, #0x5000
  s.op(0xE2800E9Au);             // add r0, r0, #0x9a0
  s.op(0xE58D097Cu);             // str r0, [sp, #0x97c]
  s.op(0xE2850FBFu);             // add r0, r5, #0x2fc
  s.op(0xE58D0974u);             // str r0, [sp, #0x974]
  s.op(0xE2840A02u);             // add r0, r4, #0x2000
  s.op(0xE2800E5Fu);             // add r0, r0, #0x5f0
  s.op(0xE58D0978u);             // str r0, [sp, #0x978]
  // The scene: the updates' end falls into it too.
  const uint32_t scene = s.at();
  sites[3] = {draw + kDrawScene, branch_word(kB, draw + kDrawScene, scene)};
  s.call(kSvcInterpScene);
  s.op(0xE59400FCu);             // ldr r0, [r4, #0xfc]
  s.branch(kB, draw + kDrawScene + 4);
  // The bottom screen.
  sites[4] = {draw + kDrawBottom, branch_word(kB, draw + kDrawBottom, s.at())};
  s.call(kSvcInterpBottom);
  s.op(0xE3520000u);
  s.op(0x03A07B01u);             // moveq r7, #0x400
  s.op(0x03877001u);             // orreq r7, r7, #1
  s.branch(kBeq, draw + kDrawBottom + 4);
  s.op(0xE5940000u);             // ldr r0, [r4]
  s.op(0xE3A01B01u);             // mov r1, #0x400
  s.op(0xE3A02001u);             // mov r2, #1
  s.op(0xE5903014u);             // ldr r3, [r0, #0x14]
  s.op(0xE1A00004u);             // mov r0, r4
  s.branch(kB, draw + kDrawPresent);

  if (!place_stub("interp", s, sites, sizeof sites / sizeof sites[0], why)) return false;
  interp_set(title->vblank_count);
  return true;
}

// --boots: the d-pad's boots (runtime/hle/boots.cpp says what was found). The player's routine asks
// for the item of button r4 with one `bl`; with r4 = 6, no item button pressed, and the d-pad's left
// or right newly down, the stub asks boots_press for an item and hands it to the game's own use of an
// item, the `bl` 0xE0 further on. Then it answers 255, "no item", as a press of an empty button does.
// Nothing here waits for a VBlank, so no savestate holds an address of the stub.
constexpr uint32_t kBootsStub = kStubBase + kStubSize - kPage + 0x400;   // after the interp stubs' 128 words
static_assert(kBootsStub == kInterpStub + sizeof StubWriter::code);
constexpr uint32_t kItemUse = 0xE0;

bool boots_patch(const Image& image, const Title* title, uint64_t image_hash, unsigned stub_bytes,
                 const char** why) {
  if (title == nullptr) {
    *why = unknown_title("boots", image_hash);
    return false;
  }
  const uint32_t site = title->item_call;
  if (site == 0) {
    snprintf(g_why, sizeof g_why, "boots: the player's item call is not known for %s", title->name);
    *why = g_why;
    return false;
  }
  const auto read = [&image](uint32_t at) {
    return at >= image.exec_addr && at <= image.exec_addr + image.exec_size - 4 && (at & 3) == 0
               ? *reinterpret_cast<const uint32_t*>(at) : 0u;
  };
  if (read(site - 8) != 0xE1A01004u || read(site - 4) != 0xE1A0000Bu ||      // mov r1, r4; mov r0, r11
      (read(site) >> 24) != 0xEB || read(site + 4) != 0xE35000FEu ||         // cmp r0, #254
      read(site + kItemUse - 8) != 0xE1A01006u || read(site + kItemUse - 4) != 0xE1A0000Bu ||
      (read(site + kItemUse) >> 24) != 0xEB) {
    snprintf(g_why, sizeof g_why, "boots: the player's words are not this image's (%s's code.elf only)", title->name);
    *why = g_why;
    return false;
  }
  if (stub_bytes > kStubSize - kPage) {
    *why = "boots: the stub area's last page is in use";
    return false;
  }
  const uint32_t item_of = branch_target(site, read(site));
  const uint32_t use = branch_target(site + kItemUse, read(site + kItemUse));
  StubWriter s;
  s.base = kBootsStub;
  const SiteWord site_word = {site, branch_word(kBl, site, s.at())};
  s.op(0xE3540006u);                                       // cmp r4, #6
  s.branch(kBne, item_of);
  s.op(0xE2862A02u);                                       // add r2, r6, #0x2000
  s.op(0xE59229C8u);                                       // ldr r2, [r2, #0x9c8]
  s.op(0xE5922004u);                                       // ldr r2, [r2, #4]
  s.op(0xE3120030u);                                       // tst r2, #0x30
  s.branch(kBeq, item_of);
  s.call(kSvcBoots);
  s.op(0xE3520000u);                                       // cmp r2, #0
  s.branch(kBeq, item_of);
  s.op(0xE92D4010u);                                       // push {r4, lr}
  s.op(0xE1A01006u);                                       // mov r1, r6; r0 is the play state already
  s.branch(kBl, use);
  s.op(0xE3A000FFu);                                       // mov r0, #255
  s.op(0xE8BD8010u);                                       // pop {r4, pc}
  if (!place_stub("boots", s, &site_word, 1, why)) return false;
  boots_title(title->save_block);
  return true;
}
}  // namespace

int main(int argc, char** argv) {
  setvbuf(stderr, nullptr, _IOLBF, 0);
  // The log and the recording can be pipes to the app (app/jni/guest_file.h). When it dies the
  // guest still ends by its own check ("the app is gone"), not by its next line.
  signal(SIGPIPE, SIG_IGN);
  // Options after the image, each with its value, each at most once, in any order.
  const char* why = "";
  bool romfs = false, save_dir = false, frames = false, stop_at = false, input = false, measure = false,
       audio_out = false, record = false, gx_hash = false, lever = false, interp_offer = false,
       boots = false;
  const char* capture = nullptr;
  const char* boundary = nullptr;
  bool svc_trace = false;
  const char* state_load_dir = nullptr;
  bool state_saves = false;
  bool state_part = false;
  const char* record_path = nullptr;
  const char* title_option = nullptr;
  const char* language = nullptr;
  // Options after the image, each with its value (--state-save-at: two), at most once each.
  bool usage = argc < 2;
  for (int i = 2, step = 2; !usage && i < argc; i += step) {
    step = strcmp(argv[i], "--state-save-at") == 0 ? 3 : 2;
    if (i + step > argc) {
      usage = true;
    } else if (strcmp(argv[i], "--state-save-at") == 0 && !state_save_wanted()) {
      if (!state_save_set(argv[i + 1], argv[i + 2], &why)) {
        fprintf(stderr, "guest: FAIL state-save-at: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--state-load") == 0 && state_load_dir == nullptr) {
      state_load_dir = argv[i + 1];
    } else if (strcmp(argv[i], "--state-saves") == 0 && !state_saves) {
      state_saves = true;
      if (!state_saves_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL state-saves: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--state-part-fd") == 0 && !state_part) {
      state_part = true;
      if (!state_part_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL state-part-fd: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--romfs") == 0 && !romfs) {
      romfs = true;
      if (!fs_romfs_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL romfs: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--save-dir") == 0 && !save_dir) {
      save_dir = true;
      if (!fs_save_dir_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL save-dir: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--frames") == 0 && !frames) {
      frames = true;
      if (!threads_frames_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL frames: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--stop-at-frame") == 0 && !stop_at) {
      stop_at = true;
      if (!threads_stop_at_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL stop-at-frame: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--input-script") == 0 && !input) {
      input = true;
      if (!hid_input_script_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL input-script: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--record-input") == 0 && !record) {
      record = true;   // the file is made below, once no other option refuses it
      record_path = argv[i + 1];
    } else if (strcmp(argv[i], "--gx-hash") == 0 && !gx_hash) {
      gx_hash = true;   // nothing printed here: the replay's log is compared with the app's
      if (!hid_input_gx_hash_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL gx-hash: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--measure") == 0 && !measure) {
      measure = true;
      if (!capture_measure_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL measure: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--audio-out") == 0 && !audio_out) {
      audio_out = true;   // nothing is printed: the log is the same with and without it
      if (!dsp_audio_out_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL audio-out: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--interp-offer") == 0 && !interp_offer) {
      if (strcmp(argv[i + 1], "1") != 0) {
        fprintf(stderr, "guest: FAIL interp-offer: %s is not 1\n", argv[i + 1]);
        return 2;
      }
      interp_offer = true;   // runtime/hle/ipc.h kLeverInterp: the hooks offered to the app's menu
    } else if (strcmp(argv[i], "--boots") == 0 && !boots) {
      if (!boots_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL boots: %s is %s\n", argv[i + 1], why);
        return 2;
      }
      boots = true;   // the hook offered; which boots is the app's word, or this one without the app
    } else if (strcmp(argv[i], "--lever") == 0 && !lever) {
      lever = true;   // nothing printed: the log is the same with and without a lever
      if (!lever_set(argv[i + 1], &why)) {
        fprintf(stderr, "guest: FAIL lever: %s\n", why);
        return 2;
      }
    } else if (strcmp(argv[i], "--capture") == 0 && capture == nullptr) {
      capture = argv[i + 1];   // opened just before the game starts, once nothing can refuse
    } else if (strcmp(argv[i], "--svc-trace") == 0 && !svc_trace) {
      svc_trace = true;
      if (!svc_trace_file_set(argv[i + 1])) {
        fprintf(stderr, "guest: FAIL svc-trace: cannot create the file\n");
        return 2;
      }
    } else if (strcmp(argv[i], "--language") == 0 && language == nullptr) {
      language = argv[i + 1];
      if (!title_language_ok(language)) {
        fprintf(stderr, "guest: FAIL language: %s is not a language code (2 to 8 letters a-z)\n", language);
        return 2;
      }
    } else if (strcmp(argv[i], "--title") == 0 && title_option == nullptr) {
      title_option = argv[i + 1];   // checked once the image's hash is known
    } else if (strcmp(argv[i], "--boundary") == 0 && boundary == nullptr) {
      boundary = argv[i + 1];  // the same
    } else {
      usage = true;
    }
  }
  // Round 113: an "@ romfs" anchor of the script names a file of the RomFS, which --romfs (in
  // any order of the arguments) gives.
  if (!usage && input && record) {
    fprintf(stderr, "guest: FAIL record-input: with --input-script the script is the record\n");
    return 2;
  }
  // A recording replays from the start (tools/recording.sh); one made after a load would not.
  if (!usage && record && state_load_dir != nullptr) {
    fprintf(stderr, "guest: FAIL record-input: a run loaded from a state is not recorded (its recording would not replay from the start)\n");
    return 2;
  }
  if (!usage && state_saves && state_load_dir == nullptr) {
    fprintf(stderr, "guest: FAIL state-saves: only with --state-load\n");
    return 2;
  }
  if (!usage && state_part && boundary == nullptr) {
    fprintf(stderr, "guest: FAIL state-part-fd: only with --boundary\n");
    return 2;
  }
  if (!usage && record) {
    if (!hid_input_record_set(record_path, &why)) {
      fprintf(stderr, "guest: FAIL record-input: %s\n", why);
      return 2;
    }
    fprintf(stderr, "guest: record-input %s\n", record_path);
  }
  if (!usage && input && !hid_input_script_resolve(&why)) {
    fprintf(stderr, "guest: FAIL input-script: %s\n", why);
    return 2;
  }
  if (usage) {
    fprintf(stderr, "usage: guest <code.elf> [--romfs <file>:<offset>:<size>] [--save-dir <dir>] "
                    "[--frames <n>] [--stop-at-frame <n>] [--input-script <file>] [--capture <dir>] "
                    "[--boundary <file>] [--measure <n>] [--audio-out <file.wav>] [--svc-trace <file>] "
                    "[--record-input <file>] [--gx-hash <n>] [--lever <mask>] "
                    "[--state-save-at <frame> <dir>] [--state-load <dir>] [--state-saves live|copy] "
                    "[--state-part-fd <n>] [--title usa|eur|jpn] [--language <code>] [--interp-offer 1] [--boots <n>]\n");
    return 2;
  }
  Image image;
  if (!load_image(argv[1], &image, &why)) {
    fprintf(stderr, "guest: FAIL load: %s\n", why);
    return 2;
  }
  fprintf(stderr, "guest: image exec 0x%08x+0x%x end 0x%08x entry 0x%08x stack 0x%x\n",
          unsigned(image.exec_addr), unsigned(image.exec_size), unsigned(image.image_end),
          unsigned(image.entry), unsigned(image.stack_size));
  // The title: the row of the decoded image's hash (title.h), before anything patches it.
  const uint64_t image_hash = state_image_hash(image);
  const Title* title = title_by_hash(image_hash);
  if (title_option != nullptr) {
    const Title* named = title_by_option(title_option);
    if (named == nullptr) {
      fprintf(stderr, "guest: FAIL title: no row is named %s (usa, eur, jpn)\n", title_option);
      return 2;
    }
    if (title != nullptr && title != named) {
      fprintf(stderr, "guest: FAIL title: this image is %s's code.elf, not %s's\n", title->name, named->name);
      return 2;
    }
    title = named;
  }
  if (title != nullptr) cfg_title_set(true, image_hash, title->cfg_region, title_language(*title, language));
  else cfg_title_set(false, image_hash, 0, 0);
  if (title != nullptr)  // cfg_region: 0 JPN, 1 USA, 2 EUR (ipc_cfg.cpp); the player-visible line for logcat
    fprintf(stderr, "guest: title %s language %u\n",
            title->cfg_region == 1 ? "US" : title->cfg_region == 2 ? "EUR" : "JPN",
            unsigned(title_language(*title, language)));
  PatchStats st;
  if (!apply_patches(image, &st, &why)) {
    fprintf(stderr, "guest: FAIL patch: %s\n", why);
    return 2;
  }
  hle_init();   // fills the system pages while they are still writable
  if (!protect_image(&why)) {
    fprintf(stderr, "guest: FAIL patch: %s\n", why);
    return 2;
  }
  fprintf(stderr, "guest: patch svc=%u tls=%u barrier=%u cond_svc_like=%u stub_bytes=%u\n", st.svc,
          st.tls, st.barrier, st.cond_svc_like, st.stub_bytes);
  fprintf(stderr, "guest: net seccomp=%s\n", install_svc_net() ? "on" : "off");
  // With --boundary the app may ask for a save or a load at any pair (boundary.h, "Savestates").
  if (state_save_wanted() || state_load_dir != nullptr || boundary != nullptr) state_image_set(image);
  if (!poll_patch(image, title, st.stub_bytes, &why)) {   // no line: the log is the same with it
    fprintf(stderr, "guest: FAIL patch: %s\n", why);
    return 2;
  }
  if ((lever_mask() & kLeverDivider1) != 0) {
    if (!divider_patch(image, title, image_hash, &why)) {
      fprintf(stderr, "guest: FAIL lever: %s\n", why);
      return 2;
    }
    fprintf(stderr, "guest: lever divider 1\n");
  }
  if ((lever_mask() & kLeverPanel) != 0) {
    if (!panel_patch(image, title, image_hash, st.stub_bytes, &why)) {
      fprintf(stderr, "guest: FAIL lever: %s\n", why);
      return 2;
    }
    fprintf(stderr, "guest: lever panel\n");
  }
  if ((lever_mask() & kLeverInterp) != 0) {
    if (!interp_patch(image, title, image_hash, st.stub_bytes, &why)) {
      fprintf(stderr, "guest: FAIL lever: %s\n", why);
      return 2;
    }
    fprintf(stderr, "guest: lever interp\n");
    capture_interp_tell(boundary::kInterpAvailable);
  } else if (interp_offer) {
    // Offered, not asked for: a title without the hooks plays on at 30 pictures a second.
    if (interp_patch(image, title, image_hash, st.stub_bytes, &why)) {
      fprintf(stderr, "guest: interp offered\n");
      capture_interp_tell(boundary::kInterpAvailable);
    } else {
      fprintf(stderr, "guest: interp not offered: %s\n", why);
      capture_interp_tell(boundary::kInterpUnavailable);
    }
  }
  if (boots) {
    // Offered as the pictures in between are: a title without the hook plays on without it.
    if (boots_patch(image, title, image_hash, st.stub_bytes, &why)) {
      fprintf(stderr, "guest: boots offered\n");
      capture_boots_tell(boundary::kBootsAvailable);
    } else {
      fprintf(stderr, "guest: boots not offered: %s\n", why);
      capture_boots_tell(boundary::kBootsUnavailable);
    }
  }
  if (!fs_save_lock(&why) || !fs_save_recover(&why)) {
    fprintf(stderr, "guest: FAIL save-dir: %s\n", why);
    return 2;
  }
  // A load comes before the frame records start: it gives them the state's frame and shadow
  // (capture.cpp), and the boundary's first frame is the state's.
  if (state_load_dir != nullptr &&
      !state_load(state_load_dir, capture != nullptr || boundary != nullptr, &why)) {
    fprintf(stderr, "guest: FAIL state-load: %s\n", why);
    return 2;
  }
  // Before capture_set/capture_boundary_set: their SIGSEGV write tracking keeps the action it
  // finds and goes to it for a fault not its own, which is then the kept ring's writer (svc.cpp).
  fault_stop_install();   // first: svc_trace_in_memory and the write tracking keep it (svc.cpp)
  if (boundary != nullptr) svc_trace_in_memory();
  if (capture != nullptr) {
    if (!capture_set(capture, &why)) {
      fprintf(stderr, "guest: FAIL capture: %s\n", why);
      return 2;
    }
    fprintf(stderr, "guest: capture %s\n", capture);
  }
  if (boundary != nullptr) {
    if (!capture_boundary_set(boundary, &why)) {
      fprintf(stderr, "guest: FAIL boundary: %s\n", why);
      return 2;
    }
    fprintf(stderr, "guest: boundary %s\n", boundary);
  }
  // does not return: every guest thread goes on where the state left it
  if (state_load_dir != nullptr) state_run_loaded();
  g_cpu.guest_tls = kTlsBase;   // the main thread owns the first thread-local block
  fprintf(stderr, "guest: enter pc=0x%08x sp=0x%08x\n", unsigned(image.entry), unsigned(kStackTop));
  guest_enter(image.entry, kStackTop, 0);
}
