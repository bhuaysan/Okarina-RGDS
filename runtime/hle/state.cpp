// Savestates (D43): the format of <dir>/guest.bin, the table of modules, the
// save at a VBlank pair and the load into a new process (docs/savestate.md).
//
// guest.bin, after the model of the capture file (docs/pica-capture.md): a header (magic, format
// version, the frame, the image's hash), then records, each a u32 type, a u32 payload size and
// the payload, all little-endian words, ending with the END record. Kernel objects are indices
// into the OBJECT records' order; nothing of the host (pointers, stacks, descriptors) is stored,
// nor what a new process makes again the same way (.text, .rodata, the stub area: the hash says
// they are the same). A load reads and checks the whole file - magic, version, hash, every
// record's size, every index, every reference count, and every stored address against what the
// code that stored it could have stored - before it touches guest memory.
#include "state.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "../guest/ranges.h"
#include "../shared/boundary.h"
#include "interp.h"
#include "ipc.h"
#include "svc_handlers.h"

namespace {

constexpr char kMagic[8] = {'O', 'O', 'T', '3', 'D', 'S', 'S', 'T'};
// 1: no service state but GSP's and APT's lock; 2: the services;
// 3: CAPTURE and SHADOW, the frame records' part; 4: the gyroscope in StateHid.
constexpr uint32_t kVersion = 4;
// Format 3 still loads (the owner's states on the device): it differs from 4 only in HID's
// record, which ends before the gyroscope's fields; they load as the gyroscope enabled, no ring
// entry written yet, no turn held and nothing carried. The game sends EnableGyroscopeLow once at
// its init (site 0x004232B4, from 0x0041B8D4), so a state taken later had it enabled.
// ASSUMPTION: states are only taken after the game's init enabled the gyroscope; flips if a
// state taken before init exists (it would then write the ring before the game asked for it).
constexpr uint32_t kVersionOld = 3;
constexpr uint32_t kHidSizeOld = offsetof(StateHid, gyro_on);
static_assert(kHidSizeOld == 88);
constexpr uint32_t kMaxObjects = 4096;
// The linear heap (docs/reference/Memory layout - 3dbrew.html; svc_memory.cpp), where the
// capture's shadow lies.
constexpr uint32_t kLinearBase = 0x14000000;

enum Record : uint32_t {
  kRecEnd = 0,       // size 0, the last record
  kRecRange = 1,     // StateRange, one per range of the table, in its order
  kRecPages = 2,     // u32 address, then whole pages of a range with contents (no zero pages)
  kRecMemory = 3,    // StateMemory
  kRecObject = 4,    // StateObject, one per live object, in list order (its index)
  kRecHandle = 5,    // StateHandle, one per open handle
  kRecHandles = 6,   // u32: the next handle value (handles.cpp)
  kRecSched = 7,     // StateSched
  kRecThread = 8,    // StateThread, one per slot in use
  kRecGsp = 9,       // StateGsp
  kRecApt = 10,      // StateApt
  kRecGx = 11,       // StateGx
  kRecHid = 12,      // StateHid
  kRecHidAnchor = 13,   // u32: an --input-script anchor's frame, one per anchor in order
  kRecDsp = 14,      // StateDsp
  kRecDspInput = 15,   // StateDspInput, kDspInputs of them, in order
  kRecFs = 16,       // StateFs
  kRecFsFile = 17,   // StateFsFile, one per open save file
  kRecY2r = 18,      // StateY2r
  kRecCapture = 19,  // StateCapture, once while frame records were built (--capture, --boundary)
  kRecShadow = 20,   // u32 address, then whole pages of the capture's shadow that differ from the heap
  kRecNet = 21,      // StateNet, once
  kRecY2rConv = 22,   // StateY2rConv, once; none in a file of an older guest (no event then)
  kRecCount
};
// The payload size of each type; kRecPages: 4 + a positive multiple of the page size.
constexpr uint32_t kRecSize[kRecCount] = {0,
                                          sizeof(StateRange),
                                          0,
                                          sizeof(StateMemory),
                                          sizeof(StateObject),
                                          sizeof(StateHandle),
                                          4,
                                          sizeof(StateSched),
                                          sizeof(StateThread),
                                          sizeof(StateGsp),
                                          sizeof(StateApt),
                                          sizeof(StateGx),
                                          sizeof(StateHid),
                                          4,
                                          sizeof(StateDsp),
                                          sizeof(StateDspInput),
                                          sizeof(StateFs),
                                          sizeof(StateFsFile),
                                          sizeof(StateY2r),
                                          sizeof(StateCapture),
                                          0,
                                          sizeof(StateNet),
                                          sizeof(StateY2rConv)};
static_assert(sizeof(StateRange) % 4 == 0 && sizeof(StateObject) % 4 == 0 &&
              sizeof(StateGsp) % 4 == 0 && sizeof(StateGx) % 4 == 0 && sizeof(StateHid) % 4 == 0 &&
              sizeof(StateDsp) % 4 == 0 && sizeof(StateDspInput) % 4 == 0 &&
              sizeof(StateFs) % 4 == 0 && sizeof(StateFsFile) % 4 == 0);
constexpr uint32_t kDspInputs = 24;   // ipc_dsp.cpp kInputs

// --- the modules ------------------------------------------------------------------------------
// Every HLE module with mutable file-level state (docs/hle-services.md, the services' status lines),
// and what a state does with it. A save is refused by name while a "not yet" module is in use.
enum class Keep { saved, nothing, not_yet };
struct Module {
  const char* name;
  Keep keep;
  const char* why;     // nothing: why there is nothing to save; not_yet: when it will be
  bool (*in_use)();    // not_yet: true refuses the save
};
bool net_used() { return svc_net_inside() != 0; }
constexpr Module kModules[] = {
    {"kernel objects and the handle table (handles.cpp)", Keep::saved, "", nullptr},
    {"threads, the scheduler and the virtual clock (threads.cpp)", Keep::saved, "", nullptr},
    {"guest memory: the ranges, the commit total, the linear heap's end (loader.cpp, svc_memory.cpp)",
     Keep::saved, "", nullptr},
    {"srv: (ipc_srv.cpp)", Keep::nothing, "its sessions and semaphore are kernel objects", nullptr},
    {"cfg:u (ipc_cfg.cpp)", Keep::nothing, "answers from constants", nullptr},
    {"ndm:u (ipc_ndm.cpp)", Keep::nothing, "no state", nullptr},
    {"err:f (ipc_err.cpp)", Keep::nothing, "no state: its one command stops", nullptr},
    {"gsp::Gpu: rights, relay event, shared block (ipc_gsp.cpp)", Keep::saved, "",
     nullptr},
    {"gsp::Gpu: VRAM's contents (a read-only range GSP writes: its pages, state_memory.cpp)",
     Keep::saved, "", nullptr},
    {"APT:U: its lock, events, parameter and notifications (ipc_apt.cpp)", Keep::saved, "", nullptr},
    {"hid:USER: its block, events, pad and script cursors (ipc_hid.cpp)", Keep::saved, "", nullptr},
    {"hid --gx-hash fingerprint (ipc_hid.cpp)", Keep::saved, "", nullptr},
    {"hid --record-input recorder", Keep::nothing,
     "a file of the app's play that the game never reads; it goes on past a save, and a loaded run "
     "is not recorded (main.cpp refuses --record-input with --state-load)",
     nullptr},
    {"dsp::DSP: its flags, events, volumes and 24 inputs (ipc_dsp.cpp); DSP memory with the memory",
     Keep::saved, "", nullptr},
    {"fs:USER: its archives and open save files by name (ipc_fs.cpp); the save files copied",
     Keep::saved, "", nullptr},
    {"y2r:u: the driver's flag, the transfer-end flag and event (ipc_y2r.cpp)", Keep::saved, "", nullptr},
    {"--capture, --boundary: the frame being recorded and the shadow (capture.cpp)", Keep::saved,
     "", nullptr},
    {"--measure (capture.cpp)", Keep::not_yet,
     "its window and stage times are wall-clock; a loaded run's MEASURE lines would start mid-window",
     capture_measure_on},
    {"svc.cpp's diagnostics (--svc-trace, the kept ring)", Keep::nothing,
     "diagnostics: a loaded run's trace starts at the load; the ring is --boundary's", nullptr},
    {"the seccomp net (runtime/guest/trap.cpp): the sites it reported", Keep::saved, "", nullptr},
    {"the seccomp net: a thread inside a call it answers", Keep::not_yet,
     "that thread's FPSCR and d0-d15 are in its signal frame, not in its GuestCpu", net_used},
};

uint64_t fnv(uint64_t h, const void* data, size_t n) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001B3ull;
  return h;
}

uint64_t g_image_hash = 0;
uint32_t g_main_entry = 0;
StateExec g_exec = {0, 0};   // the image's executable segment
uint32_t g_save_frame = 0;   // --state-save-at's frame; 0 once done or never asked
char g_save_dir[4096];

// The records of one save or load, in memory but for the pages.
StateRange g_ranges[kMaxRanges];
uint32_t g_range_count = 0;
StateObject* g_objects = nullptr;   // kMaxObjects, allocated on first use
KObject** g_made = nullptr;         // a load's new objects, by index
uint32_t g_object_count = 0;
StateHandle g_handles[kHandleSlots];
uint32_t g_handle_count = 0, g_handle_next = 0;
StateMemory g_memory;
StateSched g_sched;
StateThread g_threads[kMaxThreads];
uint32_t g_thread_count = 0;
StateGsp g_gsp;
StateApt g_apt;
StateGx g_gx;
StateHid g_hid;
uint32_t* g_hid_anchors = nullptr;   // the anchors' frames (HIDANCHOR)
uint32_t g_hid_anchor_count = 0, g_hid_anchor_cap = 0;
StateDsp g_dsp;
StateDspInput g_dsp_inputs[kDspInputs];
uint32_t g_dsp_input_count = 0;
StateFs g_fs;
StateFsFile* g_fs_files = nullptr;   // kHandleSlots, allocated on first use
uint32_t g_fs_file_count = 0;
StateY2r g_y2r;
StateY2rConv g_y2r_conv;
StateCapture g_capture;
StateNet g_net;
uint32_t g_capture_count = 0;   // CAPTURE records: 1 while frame records were built, else 0
char g_loaded_line[4400];        // "guest: STATE loaded ...", printed by state_run_loaded

bool tables() {
  if (g_objects == nullptr) g_objects = static_cast<StateObject*>(malloc(kMaxObjects * sizeof(StateObject)));
  if (g_made == nullptr) g_made = static_cast<KObject**>(malloc(kMaxObjects * sizeof(KObject*)));
  if (g_fs_files == nullptr) g_fs_files = static_cast<StateFsFile*>(malloc(kHandleSlots * sizeof(StateFsFile)));
  return g_objects != nullptr && g_made != nullptr && g_fs_files != nullptr;
}

bool anchors_room(uint32_t n) {   // g_hid_anchors holds at least n
  if (n <= g_hid_anchor_cap) return true;
  void* p = realloc(g_hid_anchors, size_t(n) * 4);
  if (p == nullptr) return false;
  g_hid_anchors = static_cast<uint32_t*>(p);
  g_hid_anchor_cap = n;
  return true;
}

const char* article(const char* word) { return strchr("aeiou", word[0]) != nullptr ? "an" : "a"; }

// --- the save ---------------------------------------------------------------------------------

// Why this moment cannot be saved, or nullptr; on nullptr every record but the pages is filled.
const char* refusal(char* why, size_t size) {
  for (const Module& m : kModules) {
    if (m.keep != Keep::not_yet || !m.in_use()) continue;
    snprintf(why, size, "%s: in use, not stored yet (%s)", m.name, m.why);
    return why;
  }
  if (const char* p = interp_state_refusal()) return p;
  if (const char* t = threads_state_refusal()) return t;
  if (const char* g = gsp_state_refusal()) return g;
  if (const char* c = capture_state_refusal()) return c;
  if (!tables()) return "out of memory";
  g_object_count = objects_number();
  if (g_object_count > kMaxObjects) return "more kernel objects than a state holds";
  threads_state_account();
  gsp_state_account();
  apt_state_account();
  hid_state_account();
  dsp_state_account();
  y2r_state_account();
  if (const KObject* o = objects_unaccounted()) {
    const char* kind = object_kind_name(o->kind);
    snprintf(why, size, "%s %s object has %u references, %u accounted for", article(kind), kind,
             unsigned(o->refs), unsigned(o->counted));
    return why;
  }
  uint32_t i = 0;
  for (const KObject* o = objects_first(); o != nullptr; o = o->live_next, ++i) {
    StateObject& s = g_objects[i];
    s = StateObject{uint32_t(o->kind), o->refs, o->a, o->b, o->c, kStateNone};
    // KObject::p: a thread's GuestThread (threads.cpp makes it again), a mutex's owner (an
    // index); any other kind has none here, and one that had a host pointer could not be stored.
    if (o->kind == ObjKind::mutex) {
      s.owner = state_index(static_cast<const KObject*>(o->p));
    } else if (o->kind != ObjKind::thread && o->p != nullptr &&
               !(o->kind == ObjKind::session && o->a == kServiceFsFile)) {   // its name: FSFILE
      const char* kind = object_kind_name(o->kind);
      snprintf(why, size, "%s %s object holds a host pointer", article(kind), kind);
      return why;
    }
  }
  g_range_count = memory_state_ranges(g_ranges);
  g_memory = StateMemory{guest_commit_total(), linear_heap_end()};
  g_handle_count = 0;
  for (uint32_t slot = 0; slot < kHandleSlots; ++slot) {
    uint32_t h = 0;
    KObject* o = nullptr;
    handle_slot_get(slot, &h, &o);
    if (h != 0) g_handles[g_handle_count++] = StateHandle{slot, h, o->index};
  }
  g_handle_next = handle_next_get();
  gsp_state_save(&g_gsp);
  apt_state_save(&g_apt);
  hid_gx_state_save(&g_gx);
  if (!anchors_room(hid_state_anchors())) return "out of memory";
  g_hid_anchor_count = hid_state_save(&g_hid, g_hid_anchors);
  dsp_state_save(&g_dsp, g_dsp_inputs);
  fs_state_save(&g_fs);
  // An open save file has at most one session per handle slot: kHandleSlots bound them.
  g_fs_file_count = fs_state_files(g_fs_files, kHandleSlots);
  y2r_state_save(&g_y2r, &g_y2r_conv);
  g_capture_count = capture_state_on() ? 1 : 0;
  g_capture = StateCapture{capture_state_frame(), capture_shadow_size()};
  g_net = StateNet{};
  g_net.count = svc_net_sites(g_net.sites);
  return nullptr;
}

bool page_zero(const uint8_t* p) {
  for (uint32_t i = 0; i < kPage; i += 8) {
    uint64_t w;
    memcpy(&w, p + i, 8);
    if (w != 0) return false;
  }
  return true;
}

// A new file of a state, written a slice at a time: each slice is on the card before the next one is
// given to it. The kernel else takes a whole file at once, and a read of the game then waits behind
// all of it: 2.6 s on the RG DS Plus for a place whose files were not in memory (hyrule, 2026-12-19;
// docs/architecture/09-performance.md, "A savestate on the RG DS Plus"). The slices only order the
// writes; what makes the file durable is the fsync of end().
class SlicedFile {
 public:
  explicit SlicedFile(const char* path)
      : fd_(open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644)), ok_(fd_ >= 0) {}
  SlicedFile(const SlicedFile&) = delete;
  SlicedFile& operator=(const SlicedFile&) = delete;
  ~SlicedFile() { if (fd_ >= 0) close(fd_); }
  bool put(const uint8_t* p, size_t n) {
    while (ok_ && n != 0) {
      const size_t room = size_t(synced_ + kSlice - at_), take = n < room ? n : room;
      const ssize_t w = ::write(fd_, p, take);
      ok_ = w > 0;
      if (!ok_) break;
      p += w, n -= size_t(w), at_ += w;
      if (at_ == synced_ + kSlice) {
        // Its result is not needed: a file system without it leaves the work to end().
        (void)sync_file_range(fd_, synced_, kSlice, SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE |
                                                        SYNC_FILE_RANGE_WAIT_AFTER);
        synced_ = at_;
      }
    }
    return ok_;
  }
  bool end() {   // written through and closed; false: errno says why
    ok_ = ok_ && fsync(fd_) == 0;
    const int saved = errno;
    if (fd_ >= 0) close(fd_), fd_ = -1;
    errno = saved;
    return ok_;
  }

 private:
  static constexpr off_t kSlice = 256 << 10;
  int fd_;
  bool ok_;
  off_t at_ = 0, synced_ = 0;
};

// Bytes kept in memory until they are written: blocks of 1 MiB, so that no long hole in the 32-bit
// address space is needed, and each given back as soon as it is written.
class Kept {
 public:
  Kept() = default;
  Kept(const Kept&) = delete;
  Kept& operator=(const Kept&) = delete;
  ~Kept() { drop(); }
  void put(const void* p, size_t n) {
    const uint8_t* from = static_cast<const uint8_t*>(p);
    while (ok_ && n != 0) {
      if ((last_ == nullptr || last_->used == kRoom) && !grow()) return;
      const size_t take = n < kRoom - last_->used ? n : kRoom - last_->used;
      memcpy(last_->data + last_->used, from, take);
      last_->used += uint32_t(take);
      from += take;
      n -= take;
    }
  }
  void rec(uint32_t type, const void* p, uint32_t n) {
    const uint32_t head[2] = {type, n};
    put(head, 8);
    put(p, n);
  }
  bool ok() const { return ok_; }   // false: out of memory
  // Everything into the new file `path`, written through. false: errno says why.
  bool write(const char* path) {
    SlicedFile file(path);
    bool ok = true;
    while (Block* b = first_) {
      ok = file.put(b->data, b->used);
      if (!ok) break;
      first_ = b->next;
      munmap(b, kBlock);
    }
    if (first_ == nullptr) last_ = nullptr;
    ok = file.end() && ok;
    const int saved = errno;
    drop();
    errno = saved;
    return ok;
  }

 private:
  struct Block {
    Block* next;
    uint32_t used;
    uint8_t data[];
  };
  static constexpr size_t kBlock = 1 << 20, kRoom = kBlock - offsetof(Block, data);
  bool grow() {
    void* p = mmap(nullptr, kBlock, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0);
    if (p == MAP_FAILED) return ok_ = false;
    Block* b = static_cast<Block*>(p);   // zeroed: no next, nothing used
    (last_ == nullptr ? first_ : last_->next) = b;
    last_ = b;
    return true;
  }
  void drop() {
    while (Block* b = first_) {
      first_ = b->next;
      munmap(b, kBlock);
    }
    last_ = nullptr;
  }
  Block* first_ = nullptr;
  Block* last_ = nullptr;
  bool ok_ = true;
};

struct SaveFile {   // one file of the save archive, as it was at the save
  char name[256];
  Kept bytes;
  SaveFile* next;
};

// A save: everything the state holds of its frame, copied at the pair (keep_state), and then
// written (write_state) - by the same thread, or by one of its own while the game goes on.
struct Save {
  char dir[4200];
  uint32_t frame = 0;
  Kept guest;               // guest.bin
  char meta[300];           // meta.txt
  bool savedata = false;    // the archive's directory exists
  SaveFile* files = nullptr;
  bool part = false;        // the renderer's part is in the shared memory (g_part)
  uint64_t stored = 0;
  uint32_t ranges = 0, objects = 0, threads = 0;
  ~Save() {
    while (SaveFile* f = files) {
      files = f->next;
      delete f;
    }
  }
};

int g_part = -1;   // --state-part-fd: boundary.h StatePart

// guest.bin and meta.txt of this moment into memory; false: out of memory.
bool keep_guest(Save& save) {
  Kept& o = save.guest;
  uint64_t* stored = &save.stored;
  o.put(kMagic, 8);
  const uint32_t head[2] = {kVersion, save.frame};
  o.put(head, 8);
  o.put(&g_image_hash, 8);
  uint64_t writable = 0;
  for (uint32_t i = 0; i < g_range_count; ++i) {
    o.rec(kRecRange, &g_ranges[i], sizeof(StateRange));
    if (g_ranges[i].writable) writable += g_ranges[i].len;
  }
  // The pages of every range with contents, in runs of pages that are not all zero.
  for (uint32_t i = 0; i < g_range_count; ++i) {
    const StateRange& r = g_ranges[i];
    if (!r.contents) continue;
    const uint8_t* base = reinterpret_cast<const uint8_t*>(r.addr);
    for (uint32_t at = 0; at < r.len;) {
      if (page_zero(base + at)) {
        at += kPage;
        continue;
      }
      uint32_t end = at + kPage;
      while (end < r.len && !page_zero(base + end)) end += kPage;
      const uint32_t addr = r.addr + at, head2[3] = {kRecPages, 4 + (end - at), addr};
      o.put(head2, 12);
      o.put(base + at, end - at);
      *stored += end - at;
      at = end;
    }
  }
  o.rec(kRecMemory, &g_memory, sizeof g_memory);
  for (uint32_t i = 0; i < g_object_count; ++i) o.rec(kRecObject, &g_objects[i], sizeof(StateObject));
  o.rec(kRecHandles, &g_handle_next, 4);
  for (uint32_t i = 0; i < g_handle_count; ++i) o.rec(kRecHandle, &g_handles[i], sizeof(StateHandle));
  o.rec(kRecSched, &g_sched, sizeof g_sched);
  for (uint32_t i = 0; i < g_thread_count; ++i) o.rec(kRecThread, &g_threads[i], sizeof(StateThread));
  o.rec(kRecGsp, &g_gsp, sizeof g_gsp);
  o.rec(kRecApt, &g_apt, sizeof g_apt);
  o.rec(kRecGx, &g_gx, sizeof g_gx);
  o.rec(kRecHid, &g_hid, sizeof g_hid);
  for (uint32_t i = 0; i < g_hid_anchor_count; ++i) o.rec(kRecHidAnchor, &g_hid_anchors[i], 4);
  o.rec(kRecDsp, &g_dsp, sizeof g_dsp);
  for (uint32_t i = 0; i < kDspInputs; ++i) o.rec(kRecDspInput, &g_dsp_inputs[i], sizeof(StateDspInput));
  o.rec(kRecFs, &g_fs, sizeof g_fs);
  for (uint32_t i = 0; i < g_fs_file_count; ++i) o.rec(kRecFsFile, &g_fs_files[i], sizeof(StateFsFile));
  o.rec(kRecY2r, &g_y2r, sizeof g_y2r);
  o.rec(kRecNet, &g_net, sizeof g_net);
  o.rec(kRecY2rConv, &g_y2r_conv, sizeof g_y2r_conv);
  if (g_capture_count != 0) {
    o.rec(kRecCapture, &g_capture, sizeof g_capture);
    // The shadow's pages that differ from the heap, in runs of consecutive pages.
    for (uint32_t at = 0; at < g_capture.shadow_size;) {
      const uint8_t* p = capture_shadow_page(at);
      if (p == nullptr) {
        at += kPage;
        continue;
      }
      uint32_t end = at + kPage;
      while (end < g_capture.shadow_size && capture_shadow_page(end) != nullptr) end += kPage;
      const uint32_t head3[3] = {kRecShadow, 4 + (end - at), kLinearBase + at};
      o.put(head3, 12);
      o.put(p, end - at);   // the shadow is one buffer: its pages at..end follow p
      *stored += end - at;
      at = end;
    }
  }
  o.rec(kRecEnd, nullptr, 0);
  snprintf(save.meta, sizeof save.meta,
           "format %u\nframe %u\nticks %llu\nimage-fnv1a64 0x%016llx\nwritable-bytes %llu\nstored-bytes %llu\n",
           unsigned(kVersion), unsigned(save.frame), (unsigned long long)g_sched.ticks,
           (unsigned long long)g_image_hash, (unsigned long long)writable, (unsigned long long)*stored);
  return o.ok();
}

// Every entry of a directory that holds only files (a state's savedata/), then the directory.
void remove_files(const char* dir) {
  if (DIR* d = opendir(dir)) {
    while (const dirent* e = readdir(d)) {
      if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
      char path[4500];
      snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
      unlink(path);
    }
    closedir(d);
  }
  rmdir(dir);
}

// A save writes this empty file first into <dir>.tmp, so every directory it made has it. A
// directory is removed (a killed save's <dir>.tmp, the old state swapped out by the rename) only
// when it holds the marker: anything else at those names is not the save's to delete.
constexpr char kMarker[] = "OOT3DSST";
bool has_marker(const char* dir) {
  char path[4200];
  snprintf(path, sizeof path, "%s/%s", dir, kMarker);
  struct stat st;
  return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

void remove_dir(const char* dir) {   // what a save puts into a directory, then the directory
  char path[4200];
  if (!has_marker(dir)) return;
  snprintf(path, sizeof path, "%s/guest.bin", dir);
  unlink(path);
  snprintf(path, sizeof path, "%s/meta.txt", dir);
  unlink(path);
  // The renderer's part (--boundary: the app writes it, through its .tmp and a rename).
  snprintf(path, sizeof path, "%s/renderer.bin", dir);
  unlink(path);
  snprintf(path, sizeof path, "%s/renderer.bin.tmp", dir);
  unlink(path);
  // The menu's picture of the slot, the app's too (app/jni/state_picture.h).
  snprintf(path, sizeof path, "%s/picture.ppm", dir);
  unlink(path);
  snprintf(path, sizeof path, "%s/savedata", dir);
  remove_files(path);
  snprintf(path, sizeof path, "%s/%s", dir, kMarker);
  unlink(path);
  rmdir(dir);
}

// --boundary: the app writes the renderer's part into the temporary directory (boundary.h,
// "Savestates"), named to it by its absolute path, before the guest puts it in place.
bool ask_renderer(const char* tmp, uint32_t frame, char* why, size_t size) {
  char abs[PATH_MAX];
  if (realpath(tmp, abs) == nullptr || strlen(abs) >= boundary::kStatePathBytes) {
    snprintf(why, size, "the app's renderer: %s has no absolute path shorter than %u bytes", tmp,
             unsigned(boundary::kStatePathBytes));
    return false;
  }
  if (!capture_boundary_ask_begin(frame, abs) || !capture_boundary_ask_wait()) {
    snprintf(why, size, "the app did not write the renderer's part (renderer.bin)");
    return false;
  }
  char path[4200];
  snprintf(path, sizeof path, "%s/renderer.bin", tmp);
  struct stat st;
  if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
    snprintf(why, size, "the app answered, but %s is not a file", path);
    return false;
  }
  return true;
}

// The absolute path of p with its links resolved: realpath of p, or of its parent and then its
// last name when p does not exist yet. false when neither resolves.
bool canonical(const char* p, char* out) {   // out: PATH_MAX
  if (realpath(p, out) != nullptr) return true;
  char parent[4200];
  snprintf(parent, sizeof parent, "%s", p);
  char* slash = strrchr(parent, '/');
  const char* name = p;
  if (slash == nullptr) {
    snprintf(parent, sizeof parent, ".");
  } else {
    name = p + (slash - parent) + 1;
    if (slash == parent) slash[1] = '\0';
    else *slash = '\0';
  }
  char base[PATH_MAX];
  if (realpath(parent, base) == nullptr || strlen(base) + strlen(name) + 2 > PATH_MAX) return false;
  snprintf(out, PATH_MAX, "%s%s%s", base, strcmp(base, "/") == 0 ? "" : "/", name);
  return true;
}
bool within(const char* a, const char* b) {   // a is b or lies inside it (both canonical)
  const size_t n = strlen(b);
  return strncmp(a, b, n) == 0 && (a[n] == '\0' || a[n] == '/' || strcmp(b, "/") == 0);
}

// Why the state's directory cannot be written where it was asked: it (or its <dir>.tmp) is,
// holds or lies inside the run's --save-dir, whose save files the game still writes (a save
// swaps and removes directories there); or something that is not a state is in the way.
const char* place_refusal(const char* dir, char* why, size_t size) {
  char cdir[PATH_MAX], tmp[PATH_MAX], save[PATH_MAX], tmp_name[4200];
  snprintf(tmp_name, sizeof tmp_name, "%s.tmp", dir);
  if (canonical(fs_save_dir(), save) && canonical(dir, cdir) && canonical(tmp_name, tmp) &&
      (within(cdir, save) || within(save, cdir) || within(tmp, save) || within(save, tmp))) {
    snprintf(why, size, "the state directory %s and --save-dir %s lie inside one another", dir,
             fs_save_dir());
    return why;
  }
  struct stat st;
  if (lstat(dir, &st) == 0 && !has_marker(dir)) {
    snprintf(why, size, "%s exists and is not a state (no %s marker): not replaced", dir, kMarker);
    return why;
  }
  if (lstat(tmp_name, &st) == 0 && !has_marker(tmp_name)) {
    snprintf(why, size, "%s exists and is not a state (no %s marker): not replaced", tmp_name, kMarker);
    return why;
  }
  return nullptr;
}

// One file's bytes from `from` to `to` (made anew, 0644), written through. false: errno says why.
bool copy_file(const char* from, const char* to) {
  const int in = open(from, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (in < 0) return false;
  const int out = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
  bool ok = out >= 0;
  char buf[65536];
  while (ok) {
    const ssize_t n = read(in, buf, sizeof buf);
    if (n <= 0) {
      ok = n == 0;
      break;
    }
    for (ssize_t done = 0; ok && done < n;) {
      const ssize_t w = write(out, buf + done, size_t(n - done));
      ok = w > 0;
      done += w > 0 ? w : 0;
    }
  }
  ok = ok && fsync(out) == 0;
  const int saved = errno;
  close(in);
  if (out >= 0) close(out);
  errno = saved;
  return ok;
}

bool read_file(const char* path, Kept* to) {   // false: errno says why
  const int in = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (in < 0) return false;
  char buf[65536];
  ssize_t n;
  while ((n = read(in, buf, sizeof buf)) > 0) to->put(buf, size_t(n));
  const int saved = n < 0 ? errno : ENOMEM;
  close(in);
  errno = saved;
  return n == 0 && to->ok();
}

// The save files of the archive (D11: one host file per guest file in <save-dir>/savedata/) into
// memory, when the archive's directory exists (OpenArchive made it). Only regular files with
// names OpenFile admits are there in a run of the game; anything else is the host's and refuses
// the save by name.
bool keep_saves(Save& save, char* why, size_t size) {
  fs_save_drain();   // the commits before it are on disk first (ipc_fs.cpp, the commit)
  const char* from = fs_savedata_dir();
  DIR* d = opendir(from);
  if (d == nullptr) {
    if (errno == ENOENT) return true;
    snprintf(why, size, "fs:USER: cannot read %s: %s", from, strerror(errno));
    return false;
  }
  save.savedata = true;
  bool ok = true;
  while (ok) {
    errno = 0;
    const dirent* e = readdir(d);
    if (e == nullptr) {
      if (errno != 0) {
        snprintf(why, size, "fs:USER: cannot read %s: %s", from, strerror(errno));
        ok = false;
      }
      break;
    }
    if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
    char name[260], a[4600];
    snprintf(name, sizeof name, "/%s", e->d_name);
    snprintf(a, sizeof a, "%s/%s", from, e->d_name);
    struct stat st;
    if (strlen(e->d_name) > 254 || !fs_save_name_ok(name) || lstat(a, &st) != 0 || !S_ISREG(st.st_mode)) {
      snprintf(why, size, "fs:USER: %s is not a save file OpenFile could have made", a);
      ok = false;
      break;
    }
    SaveFile* f = new SaveFile;
    snprintf(f->name, sizeof f->name, "%s", e->d_name);
    f->next = save.files;
    save.files = f;
    if (!read_file(a, &f->bytes)) {
      snprintf(why, size, "cannot read %s: %s", a, strerror(errno));
      ok = false;
    }
  }
  closedir(d);
  return ok;
}

// fsync of a directory, so that the entries made or renamed in it are on disk too.
bool sync_dir(const char* dir) {
  const int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return false;
  const bool ok = fsync(fd) == 0;
  close(fd);
  return ok;
}

// Where renameat2 has no RENAME_EXCHANGE - Android's shared storage, a FUSE
// file system, answers EINVAL (measured on the RG DS, 2026-12-05) - the old state is renamed to
// <dir>.old before the new one goes in place, then removed. A kill between those two renames
// leaves <dir>.old and no <dir>; recover_old() puts it back before the next save or load, so the
// old state is never lost. OOT3D_STATE_NO_EXCHANGE=1 takes this way on any file system (the host
// test, tests/guest/state_fuse.sh).
bool exchange_forced_off() {
  static const bool off = [] {
    const char* e = getenv("OOT3D_STATE_NO_EXCHANGE");
    return e != nullptr && strcmp(e, "1") == 0;
  }();
  return off;
}

bool no_exchange(int err) { return err == EINVAL || err == ENOSYS || err == EOPNOTSUPP; }

void recover_old(const char* dir) {
  char old[4200];
  snprintf(old, sizeof old, "%s.old", dir);
  struct stat st;
  if (lstat(dir, &st) != 0 && errno == ENOENT && has_marker(old) && rename(old, dir) == 0) {
    fprintf(stderr, "guest: STATE %s put back from %s (a save was killed between its renames)\n",
            dir, old);
  }
}

// `bytes` of the shared memory, from `at`, into the new file `path`, written through.
bool write_part(uint32_t at, uint32_t bytes, const char* path) {
  SlicedFile file(path);
  bool ok = true;
  static uint8_t buf[256 << 10];   // one save at a time
  while (ok && bytes != 0) {
    const ssize_t n = pread(g_part, buf, bytes < sizeof buf ? bytes : sizeof buf, off_t(at));
    ok = n > 0 && file.put(buf, size_t(n));
    if (ok) at += uint32_t(n), bytes -= uint32_t(n);
  }
  return file.end() && ok;
}

// The renderer's part out of the shared memory into tmp: renderer.bin, and the picture of the
// menu's slot beside it. Without the picture the state is whole, so its failure is only told.
bool write_renderer(const char* tmp, char* why, size_t size) {
  boundary::StatePart head;
  struct stat st;
  if (pread(g_part, &head, sizeof head, 0) != ssize_t(sizeof head) || fstat(g_part, &st) != 0 ||
      memcmp(head.magic, boundary::kStatePartMagic, sizeof head.magic) != 0 || head.renderer_bytes == 0 ||
      uint64_t(st.st_size) != sizeof head + uint64_t(head.renderer_bytes) + head.picture_bytes) {
    snprintf(why, size, "the app answered, but its part in the shared memory is not whole");
    return false;
  }
  char path[4300];
  snprintf(path, sizeof path, "%s/renderer.bin", tmp);
  if (!write_part(sizeof head, head.renderer_bytes, path)) {
    snprintf(why, size, "cannot write %s: %s", path, strerror(errno));
    return false;
  }
  snprintf(path, sizeof path, "%s/picture.ppm", tmp);
  if (head.picture_bytes != 0 && !write_part(sizeof head + head.renderer_bytes, head.picture_bytes, path)) {
    fprintf(stderr, "guest: the state's picture is left out: cannot write %s: %s\n", path, strerror(errno));
    unlink(path);
  }
  return true;
}

// guest.bin, meta.txt and the save files into tmp, each written through.
bool write_files(Save& save, const char* tmp, char* why, size_t size) {
  char path[4700];
  snprintf(path, sizeof path, "%s/guest.bin", tmp);
  bool ok = save.guest.write(path);
  if (ok) {
    Kept meta;
    meta.put(save.meta, strlen(save.meta));
    snprintf(path, sizeof path, "%s/meta.txt", tmp);
    ok = meta.ok() && meta.write(path);
  }
  if (!ok) {
    snprintf(why, size, "cannot write %s: %s", path, strerror(errno));
    return false;
  }
  if (!save.savedata) return true;
  char sd[4300];
  snprintf(sd, sizeof sd, "%s/savedata", tmp);
  if (mkdir(sd, 0755) != 0) {
    snprintf(why, size, "cannot make %s: %s", sd, strerror(errno));
    return false;
  }
  for (SaveFile* f = save.files; f != nullptr; f = f->next) {
    snprintf(path, sizeof path, "%s/%s", sd, f->name);
    if (!f->bytes.write(path)) {
      snprintf(why, size, "cannot write %s: %s", path, strerror(errno));
      return false;
    }
  }
  if (!sync_dir(sd)) {
    snprintf(why, size, "cannot sync %s: %s", sd, strerror(errno));
    return false;
  }
  return true;
}

// Written into <dir>.tmp, then put in place by one rename: a kill during a save leaves the old
// state (or none) at <dir>, never a partial one. An old <dir> is swapped with the new one
// (renameat2 RENAME_EXCHANGE, docs/reference/rename(2)) and then removed; without the exchange
// through <dir>.old (no_exchange above).
bool write_state(Save& save, char* why, size_t size) {
  const char* dir = save.dir;
  if (place_refusal(dir, why, size) != nullptr) return false;
  char tmp[4210];
  snprintf(tmp, sizeof tmp, "%s.tmp", dir);
  recover_old(dir);
  remove_dir(tmp);   // left by a save that was killed
  char marker[4300];
  snprintf(marker, sizeof marker, "%s/%s", tmp, kMarker);
  if (mkdir(tmp, 0755) != 0) {
    snprintf(why, size, "cannot make %s: %s", tmp, strerror(errno));
    return false;
  }
  const int mfd = open(marker, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
  if (mfd < 0 || fsync(mfd) != 0) {
    snprintf(why, size, "cannot write %s: %s", marker, strerror(errno));
    if (mfd >= 0) close(mfd);
    rmdir(tmp);
    return false;
  }
  close(mfd);
  // With --boundary the state is whole only with the renderer's part (docs/savestate.md).
  if (!write_files(save, tmp, why, size) ||
      (save.part && !write_renderer(tmp, why, size)) || !sync_dir(tmp) ||
      (!save.part && capture_boundary_on() &&
       (!ask_renderer(tmp, save.frame, why, size) || !sync_dir(tmp)))) {
    if (why[0] == '\0') snprintf(why, size, "cannot sync %s: %s", tmp, strerror(errno));
    remove_dir(tmp);
    return false;
  }
  struct stat st;
  const bool old = stat(dir, &st) == 0;
  int r = old ? (exchange_forced_off() ? (errno = EINVAL, -1)
                                       : renameat2(AT_FDCWD, tmp, AT_FDCWD, dir, RENAME_EXCHANGE))
              : rename(tmp, dir);
  char aside[4210];
  const char* old_at = tmp;
  if (r != 0 && old && no_exchange(errno)) {
    snprintf(aside, sizeof aside, "%s.old", dir);
    remove_dir(aside);   // a state only (the marker), left by an earlier save
    struct stat ast;
    if (lstat(aside, &ast) == 0) {
      snprintf(why, size, "%s exists and is not a state (no %s marker): not replaced", aside,
               kMarker);
      remove_dir(tmp);
      return false;
    }
    if (rename(dir, aside) != 0) {
      snprintf(why, size, "cannot move %s aside: %s", dir, strerror(errno));
      remove_dir(tmp);
      return false;
    }
    if (rename(tmp, dir) != 0) {
      snprintf(why, size, "cannot put %s in place: %s", dir, strerror(errno));
      if (rename(aside, dir) != 0) {
        fprintf(stderr, "guest: STATE the old state stays at %s: %s\n", aside, strerror(errno));
      }
      remove_dir(tmp);
      return false;
    }
    old_at = aside;
  } else if (r != 0) {
    snprintf(why, size, "cannot put %s in place: %s", dir, strerror(errno));
    remove_dir(tmp);
    return false;
  }
  // The rename itself on disk: the parent directory's entry. Only then the old state goes, now
  // under the temporary name or aside: a power loss never finds its files gone and the new not there.
  char parent[4200];
  snprintf(parent, sizeof parent, "%s", dir);
  char* slash = strrchr(parent, '/');
  if (slash == parent) slash[1] = '\0';
  else if (slash != nullptr) *slash = '\0';
  else snprintf(parent, sizeof parent, ".");
  if (!sync_dir(parent)) {
    snprintf(why, size, "cannot sync %s: %s", parent, strerror(errno));
    return false;
  }
  if (old) remove_dir(old_at);
  return true;
}

// --- the load ---------------------------------------------------------------------------------

struct Pages {
  uint32_t addr, len;
  long at;       // the payload's offset in the file
  bool shadow;   // SHADOW (the capture's), else PAGES (guest memory)
};
Pages* g_pages = nullptr;
uint32_t g_page_count = 0, g_page_cap = 0;

char g_load_why[512];
const char* fail(const char* format, uint32_t a = 0, uint32_t b = 0) {
  snprintf(g_load_why, sizeof g_load_why, format, unsigned(a), unsigned(b));
  return g_load_why;
}

// Reads every record of f (size bytes) into the tables; the pages only as offsets.
const char* read_records(FILE* f, long size, bool preflight) {
  char magic[8];
  uint32_t head[2];
  uint64_t hash = 0;
  if (fread(magic, 1, 8, f) != 8 || fread(head, 4, 2, f) != 2 || fread(&hash, 8, 1, f) != 1)
    return "the file ends early (in its header)";
  if (memcmp(magic, kMagic, 8) != 0) return "not a state file (magic)";
  if (head[0] != kVersion && head[0] != kVersionOld)
    return fail("format version %u, this guest reads %u", head[0], kVersion);
  if (hash != g_image_hash) return "saved from another image";
  g_hid = StateHid{};   // a format 3 record fills only its first kHidSizeOld bytes
  if (head[0] == kVersionOld) g_hid.gyro_on = 1;   // enabled at the game's init (above)
  uint32_t seen[kRecCount] = {};
  bool end = false;
  g_range_count = g_object_count = g_handle_count = g_thread_count = g_page_count = 0;
  g_hid_anchor_count = g_dsp_input_count = g_fs_file_count = g_capture_count = 0;
  while (!end) {
    uint32_t rec[2];
    const long at = ftell(f);
    if (fread(rec, 4, 2, f) != 2) return fail("the file ends early (at byte %u)", uint32_t(at));
    const uint32_t type = rec[0], n = rec[1];
    if (type >= kRecCount) return fail("a record of unknown type %u at byte %u", type, uint32_t(at));
    if (uint64_t(n) > uint64_t(size - at - 8)) return fail("the file ends early (record type %u at byte %u)", type, uint32_t(at));
    const bool pages = type == kRecPages || type == kRecShadow;
    const uint32_t want = type == kRecHid && head[0] == kVersionOld ? kHidSizeOld : kRecSize[type];
    if (pages ? (n < 4 + kPage || (n - 4) % kPage != 0) : n != want)
      return fail("a record of type %u has the wrong size %u", type, n);
    ++seen[type];
    void* into = nullptr;
    switch (type) {
      case kRecEnd:
        end = true;
        break;
      case kRecRange:
        if (g_range_count == kMaxRanges) return "too many ranges";
        into = &g_ranges[g_range_count++];
        break;
      case kRecCapture:
        into = &g_capture;
        ++g_capture_count;
        break;
      case kRecShadow:
      case kRecPages: {
        if (g_page_count == g_page_cap) {
          const uint32_t cap = g_page_cap * 2 + 64;
          auto* pages = static_cast<Pages*>(realloc(g_pages, cap * sizeof(Pages)));
          if (pages == nullptr) return "out of memory";
          g_pages = pages;
          g_page_cap = cap;
        }
        uint32_t addr = 0;
        if (fread(&addr, 4, 1, f) != 1) return "the file ends early";
        g_pages[g_page_count++] = Pages{addr, n - 4, ftell(f), type == kRecShadow};
        if (preflight) {
          // Catch a read error inside a run of pages before the live guest exits.
          static uint8_t scratch[4 * kPage];
          for (uint32_t left = n - 4; left != 0;) {
            const uint32_t chunk = left < sizeof scratch ? left : sizeof scratch;
            if (fread(scratch, 1, chunk, f) != chunk) return "cannot read the pages";
            left -= chunk;
          }
        } else if (fseek(f, long(n - 4), SEEK_CUR) != 0) return "the file ends early";
        break;
      }
      case kRecMemory: into = &g_memory; break;
      case kRecObject:
        if (g_object_count == kMaxObjects) return "too many objects";
        into = &g_objects[g_object_count++];
        break;
      case kRecHandle:
        if (g_handle_count == kHandleSlots) return "too many handles";
        into = &g_handles[g_handle_count++];
        break;
      case kRecHandles: into = &g_handle_next; break;
      case kRecSched: into = &g_sched; break;
      case kRecThread:
        if (g_thread_count == kMaxThreads) return "too many threads";
        into = &g_threads[g_thread_count++];
        break;
      case kRecGsp: into = &g_gsp; break;
      case kRecApt: into = &g_apt; break;
      case kRecGx: into = &g_gx; break;
      case kRecHid: into = &g_hid; break;
      case kRecDsp: into = &g_dsp; break;
      case kRecFs: into = &g_fs; break;
      case kRecFsFile:
        if (g_fs_file_count == kHandleSlots) return "too many FSFILE records";
        into = &g_fs_files[g_fs_file_count++];
        break;
      case kRecY2r: into = &g_y2r; break;
      case kRecNet: into = &g_net; break;
      case kRecY2rConv: into = &g_y2r_conv; break;
      case kRecDspInput:
        if (g_dsp_input_count == kDspInputs) return "more DSPINPUT records than the DSP has inputs";
        into = &g_dsp_inputs[g_dsp_input_count++];
        break;
      case kRecHidAnchor:
        // As many as this run's script has; more is refused by hid_state_check's count.
        if (g_hid_anchor_count == hid_state_anchors()) return "more HIDANCHOR records than this run's --input-script has anchors";
        if (!anchors_room(g_hid_anchor_count + 1)) return "out of memory";
        into = &g_hid_anchors[g_hid_anchor_count++];
        break;
    }
    if (into != nullptr && fread(into, 1, n, f) != n) return "the file ends early";
  }
  if (ftell(f) != size) return "bytes after the end record";
  const uint32_t once[] = {kRecMemory, kRecHandles, kRecSched, kRecGsp, kRecApt, kRecGx, kRecHid, kRecDsp,
                           kRecFs, kRecY2r, kRecNet};
  for (uint32_t t : once)
    if (seen[t] != 1) return fail("record type %u appears %u times, not once", t, seen[t]);
  if (g_sched.frames != head[1]) return "the header's frame is not the scheduler's";
  if (g_dsp_input_count != kDspInputs) return "fewer DSPINPUT records than the DSP has inputs";
  if (g_capture_count > 1) return "more than one CAPTURE record";
  // A file of a guest before the transfer-end event has no Y2RCONV record: no event, no flag,
  // no setting.
  if (seen[kRecY2rConv] > 1) return "more than one Y2RCONV record";
  if (seen[kRecY2rConv] == 0) {
    g_y2r_conv = StateY2rConv{};
    g_y2r_conv.end_event = kStateNone;
    memset(&g_y2r_conv.settings, 0xFF, sizeof g_y2r_conv.settings);   // nothing set
  }
  if (g_capture_count == 0 && seen[kRecShadow] != 0) return "SHADOW records without a CAPTURE record";
  // Each reported site is an svc of the image's code, as on_sigsys found it (trap.cpp).
  if (g_net.count > 64) return "the NET record reports more sites than the net keeps";
  for (uint32_t i = 0; i < g_net.count; ++i)
    if (g_net.sites[i] < g_exec.addr || g_net.sites[i] - g_exec.addr >= g_exec.size)
      return fail("the NET record's site 0x%08x is not in the image's code", g_net.sites[i]);
  return nullptr;
}

// Every index names an object of the right kind, and every object's references are those the
// records give it (as a save's census counts them).
const char* check_records() {
  if (const char* why = memory_state_check(g_ranges, g_range_count)) return why;
  // The capture's part: the frame being recorded is the state's (capture_frame begins it at the
  // pair), the shadow covers part of the linear heap handed out (shadow_grow's whole pages up to
  // linear_heap_end), and every SHADOW run lies in it, in whole pages.
  if (g_capture_count != 0 &&
      (g_capture.frame != g_sched.frames || g_capture.shadow_size % kPage != 0 ||
       g_memory.linear_next < kLinearBase || g_capture.shadow_size > g_memory.linear_next - kLinearBase))
    return fail("the CAPTURE record (frame %u, shadow 0x%x bytes) is malformed", g_capture.frame,
                g_capture.shadow_size);
  for (uint32_t i = 0; i < g_page_count; ++i) {
    const Pages& p = g_pages[i];
    if (p.shadow) {
      if (p.addr < kLinearBase || p.addr % kPage != 0 || p.len > g_capture.shadow_size ||
          p.addr - kLinearBase > g_capture.shadow_size - p.len)
        return fail("shadow pages at 0x%08x+0x%x lie outside the shadow", p.addr, p.len);
      continue;
    }
    bool inside = false;
    for (uint32_t j = 0; j < g_range_count; ++j) {
      const StateRange& r = g_ranges[j];
      inside |= r.contents && p.addr >= r.addr && p.addr % kPage == 0 && p.len <= r.len &&
                p.addr - r.addr <= r.len - p.len;
    }
    if (!inside) return fail("pages at 0x%08x+0x%x lie outside every stored range", p.addr, p.len);
  }
  static uint32_t counted[kMaxObjects];
  memset(counted, 0, sizeof(uint32_t) * g_object_count);
  for (uint32_t i = 0; i < g_object_count; ++i) {
    const StateObject& o = g_objects[i];
    if (o.kind > uint32_t(ObjKind::semaphore) || o.refs == 0 ||
        (o.owner != kStateNone && (o.kind != uint32_t(ObjKind::mutex) ||
                                   !state_index_ok(o.owner, g_objects, g_object_count, ObjKind::thread))))
      return fail("object %u is malformed", i);
    // A session's service: one srv: or ConnectToPort hands out (ipc.h ServiceId), or a file of
    // fs:USER, whose fields fs_state_check checks (its c is not a descriptor here: a load opens
    // its own).
    if (o.kind == uint32_t(ObjKind::session) && (o.a < kServiceSrv || o.a > kServiceErrF))
      return fail("object %u is a session of service %u, which a state cannot hold", i, o.a);
  }
  StateRange service = {0, 0, 1, 1};   // DSP memory, when the DSP record says it is mapped
  if (!dsp_state_memory(g_dsp, &service.addr, &service.len)) service.len = 0;
  if (const char* why = memory_state_made_check(g_ranges, g_range_count, g_objects, g_object_count,
                                                g_memory.linear_next, service))
    return why;
  // The counter stays below the pseudo-handles (handles.h kHandleCurrentThread).
  if (g_handle_next < 0x10000u || g_handle_next >= kHandleCurrentThread) return "the next handle value is malformed";
  uint32_t slots_seen[kHandleSlots / 32] = {};
  for (uint32_t i = 0; i < g_handle_count; ++i) {
    const StateHandle& h = g_handles[i];
    // handles.cpp hands out a rising counter from 0x10000, so every open handle lies below the
    // next one: a counter at or below one would hand out a stored handle again.
    if (h.slot >= kHandleSlots || h.handle < 0x10000u || h.handle >= g_handle_next ||
        h.object >= g_object_count || (slots_seen[h.slot / 32] >> (h.slot % 32) & 1) != 0)
      return fail("handle record %u is malformed", i);
    slots_seen[h.slot / 32] |= 1u << (h.slot % 32);
    for (uint32_t j = 0; j < i; ++j)
      if (g_handles[j].handle == h.handle) return fail("handle 0x%08x is open twice", h.handle);
    ++counted[h.object];
  }
  if (const char* why = threads_state_check(g_threads, g_thread_count, g_objects, g_object_count,
                                            g_ranges, g_range_count, g_exec))
    return why;
  if (const char* why = gsp_state_check(g_gsp, g_objects, g_object_count)) return why;
  if (const char* why = apt_state_check(g_apt, g_objects, g_object_count)) return why;
  if (g_hid.anchors != g_hid_anchor_count) return "the hid:USER record's anchors are not its HIDANCHOR records";
  if (const char* why = hid_state_check(g_hid, g_hid_anchors, g_objects, g_object_count, g_sched.frames))
    return why;
  if (const char* why = dsp_state_check(g_dsp, g_dsp_inputs, g_objects, g_object_count)) return why;
  if (const char* why = fs_state_check(g_fs, g_fs_files, g_fs_file_count, g_objects, g_object_count))
    return why;
  if (const char* why = y2r_state_check(g_y2r, g_y2r_conv, g_objects, g_object_count, g_ranges,
                                           g_range_count)) return why;
  for (uint32_t k = 0; k < g_thread_count; ++k) {
    const StateThread& t = g_threads[k];
    ++counted[t.object];
    for (uint32_t i = 0; i < t.wait_count; ++i) ++counted[t.wait[i]];
    if (t.arbiter != kStateNone) ++counted[t.arbiter];
  }
  const uint32_t module_refs[] = {g_gsp.interrupt_event, g_gsp.shared, g_apt.lock,
                                  g_apt.notification, g_apt.resume, g_hid.shared,
                                  g_hid.events[0], g_hid.events[1], g_hid.events[2],
                                  g_hid.events[3], g_hid.events[4], g_dsp.pipe_event,
                                  g_dsp.semaphore_event, g_y2r_conv.end_event};
  for (uint32_t r : module_refs)
    if (r != kStateNone) ++counted[r];
  for (uint32_t i = 0; i < g_object_count; ++i)
    if (counted[i] != g_objects[i].refs)
      return fail("object %u has %u references, the records give it another number", i, g_objects[i].refs);
  return nullptr;
}

// --state-saves (D43): a load on the host ("copy", the default) brings the state's save files
// into an empty --save-dir; a load on the device ("live", the app's) leaves --save-dir as it is,
// the player's own saves: nothing in it is emptied, overwritten or copied over.
bool g_live_saves = false;

// A load's save files: <state>/savedata/ holds only files OpenFile could have made, every open
// save file (FSFILE) among them; this run's <save-dir>/savedata/ is missing or empty, so that the
// game finds exactly the files it had (a load never mixes them with others, nor overwrites one).
// Live (--state-saves live): --save-dir's files stay; every open save file is reopened there by
// name (fs_state_load) and must cover the extent the guest could access at save time.
uint64_t g_save_sizes[kHandleSlots];   // from the state's files, indexed like g_fs_files
const char* save_in_check(const char* dir, bool live) {
  char from[4300];
  snprintf(from, sizeof from, "%s/savedata", dir);
  DIR* d = opendir(from);
  bool any_state = d != nullptr;
  bool ok = true;
  while (d != nullptr) {
    const dirent* e = readdir(d);
    if (e == nullptr) break;
    if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
    char name[260], a[4600];
    snprintf(name, sizeof name, "/%s", e->d_name);
    snprintf(a, sizeof a, "%s/%s", from, e->d_name);
    struct stat st;
    ok = ok && strlen(e->d_name) <= 254 && fs_save_name_ok(name) && lstat(a, &st) == 0 && S_ISREG(st.st_mode);
  }
  if (d != nullptr) closedir(d);
  if (!ok) return "the state's savedata/ holds something OpenFile could not have made";
  for (uint32_t k = 0; k < g_fs_file_count; ++k) {
    char a[4600];
    struct stat64 st;
    const char* name = g_fs_files[k].name;
    snprintf(a, sizeof a, "%s%s", from, name);
    if (!any_state || lstat64(a, &st) != 0 || !S_ISREG(st.st_mode))
      return "an open save file (FSFILE) is not in the state's savedata/";
    g_save_sizes[k] = uint64_t(st.st_size);
    if (!live) continue;

    snprintf(a, sizeof a, "%s%s", fs_savedata_dir(), name);
    if (lstat64(a, &st) != 0)
      snprintf(g_load_why, sizeof g_load_why, "--state-saves live: %s: missing or inaccessible", name);
    else if (!S_ISREG(st.st_mode))
      snprintf(g_load_why, sizeof g_load_why, "--state-saves live: %s: not a regular file", name);
    else if (uint64_t(st.st_size) < g_save_sizes[k])
      snprintf(g_load_why, sizeof g_load_why, "--state-saves live: %s: too short (%llu bytes, need %llu)",
               name, (unsigned long long)st.st_size, (unsigned long long)g_save_sizes[k]);
    else
      continue;
    return g_load_why;
  }
  if (live) return nullptr;
  if (DIR* t = opendir(fs_savedata_dir())) {
    bool empty = true;
    while (const dirent* e = readdir(t))
      empty = empty && (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0);
    closedir(t);
    if (!empty) return "--save-dir's savedata/ holds files: a load brings the state's own (give an empty --save-dir)";
  }
  return nullptr;
}

// After every check: <state>/savedata/ copied into this run's <save-dir>/savedata/ (made, as
// OpenArchive makes it), when the state has one.
// Live: only the directory is made when it is missing (OpenArchive had made it in the saving
// run), no file is copied.
const char* save_in_copy(const char* dir) {
  char from[4300];
  snprintf(from, sizeof from, "%s/savedata", dir);
  DIR* d = opendir(from);
  if (d == nullptr) return nullptr;   // no archive was opened
  const char* to = fs_savedata_dir();
  char parent[4200];
  snprintf(parent, sizeof parent, "%s", to);
  *strrchr(parent, '/') = '\0';
  const char* bad = nullptr;
  if ((mkdir(parent, 0755) != 0 && errno != EEXIST) || (mkdir(to, 0755) != 0 && errno != EEXIST))
    bad = "cannot make --save-dir's savedata/";
  if (g_live_saves) {
    closedir(d);
    return bad;
  }
  while (bad == nullptr) {
    const dirent* e = readdir(d);
    if (e == nullptr) break;
    if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
    char a[4600], b[4600];
    snprintf(a, sizeof a, "%s/%s", from, e->d_name);
    snprintf(b, sizeof b, "%s/%s", to, e->d_name);
    if (!copy_file(a, b)) bad = fail("cannot copy a save file into --save-dir (%u)", uint32_t(errno));
  }
  closedir(d);
  return bad;
}

}  // namespace

// The host file steps above, for the save archive's commit (ipc_fs.cpp, state.h).
bool state_copy_file(const char* from, const char* to) { return copy_file(from, to); }
bool state_sync_dir(const char* dir) { return sync_dir(dir); }
void state_remove_files(const char* dir) { remove_files(dir); }

bool state_save_set(const char* frame, const char* dir, const char** why) {
  uint32_t n = 0, digits = 0;
  for (; frame[digits] >= '0' && frame[digits] <= '9' && digits < 10; ++digits)
    n = n * 10 + uint32_t(frame[digits] - '0');
  if (digits == 0 || digits > 9 || frame[digits] != '\0' || n == 0) {
    *why = "the frame is not a whole number from 1 to 999999999";
    return false;
  }
  if (dir[0] == '\0' || strlen(dir) >= sizeof g_save_dir - 8) {
    *why = "the directory name is empty or too long";
    return false;
  }
  g_save_frame = n;
  strcpy(g_save_dir, dir);
  return true;
}

bool state_save_wanted() { return g_save_frame != 0; }

bool state_saves_set(const char* mode, const char** why) {
  *why = "the mode is not \"live\" or \"copy\"";
  if (strcmp(mode, "live") != 0 && strcmp(mode, "copy") != 0) return false;
  g_live_saves = strcmp(mode, "live") == 0;
  return true;
}

uint64_t state_image_hash(const Image& image) {
  // Every range below the stub area is one of the image's segments.
  uint64_t h = fnv(0xCBF29CE484222325ull, &image.entry, 4);
  for (uint32_t i = 0; i < guest_range_count(); ++i) {
    uint32_t addr = 0, len = 0;
    bool writable = false;
    guest_range_get(i, &addr, &len, &writable);
    if (addr >= kStubBase) continue;
    h = fnv(h, &addr, 4);
    h = fnv(h, &len, 4);
    h = fnv(h, reinterpret_cast<const void*>(addr), len);
  }
  return h;
}

void state_image_set(const Image& image) {
  memory_state_start();
  g_image_hash = state_image_hash(image);   // the image as loaded and patched
  g_main_entry = image.entry;
  g_exec = StateExec{image.exec_addr, image.exec_size};
}

namespace {

// This pair's state into memory; false: the reason in why, and nothing of it is written. With
// `part` the app copies the renderer's part into the shared memory while the guest copies its own.
bool keep_state(Save& save, bool timeout, bool part, char* why, size_t size) {
  if (const char* r = refusal(why, size)) {
    if (r != why) snprintf(why, size, "%s", r);
    return false;
  }
  g_thread_count = threads_state_save(&g_sched, g_threads, timeout);
  save.ranges = g_range_count, save.objects = g_object_count, save.threads = g_thread_count;
  save.part = part;
  const bool asked = part && capture_boundary_ask_begin(save.frame, "");
  bool ok = keep_guest(save);
  if (!ok) snprintf(why, size, "out of memory");
  ok = ok && keep_saves(save, why, size);
  if (part && !(asked && capture_boundary_ask_wait()) && ok) {   // an open ask is waited for always
    snprintf(why, size, "the app did not write the renderer's part");
    ok = false;
  }
  return ok;
}

// The state on the disk and its STATE line printed; true when it was saved.
bool put_state(Save& save) {
  char why[5000] = "";
  if (!write_state(save, why, sizeof why)) {
    fprintf(stderr, "guest: STATE refused at frame %u: %s\n", unsigned(save.frame), why);
    return false;
  }
  fprintf(stderr, "guest: STATE saved at frame %u to %s: %u ranges, %llu bytes stored, %u objects, %u threads\n",
          unsigned(save.frame), save.dir, unsigned(save.ranges), (unsigned long long)save.stored,
          unsigned(save.objects), unsigned(save.threads));
  return true;
}

// The save behind the game (--state-part-fd, the app's saves): one at a time, by a thread that
// ends with it. Until it has answered the app, no other request is taken (state_at_frame).
pthread_mutex_t g_behind_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t g_behind_done = PTHREAD_COND_INITIALIZER;
bool g_behind = false;

bool behind() {
  pthread_mutex_lock(&g_behind_lock);
  const bool on = g_behind;
  pthread_mutex_unlock(&g_behind_lock);
  return on;
}

void put_and_answer(Save* save) {
  const bool saved = put_state(*save);
  delete save;
  (void)ftruncate(g_part, 0);   // its memory back; the app fills it anew after the answer only
  capture_boundary_state_answer(saved ? boundary::kStateSaved : boundary::kStateRefused);
}

void* behind_main(void* p) {
  // Below every thread of the game (the app starts them at nice -10).
  setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), 10);
  put_and_answer(static_cast<Save*>(p));
  pthread_mutex_lock(&g_behind_lock);
  g_behind = false;
  pthread_cond_broadcast(&g_behind_done);
  pthread_mutex_unlock(&g_behind_lock);
  return nullptr;
}

double ms_since(const timespec& t0) {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return double(t.tv_sec - t0.tv_sec) * 1e3 + double(t.tv_nsec - t0.tv_nsec) / 1e6;
}

// The save at this pair into `dir`, behind the game when `part`; `asked`: the app's, so answered.
void save_now(uint32_t frame, bool timeout, const char* dir, bool part, bool asked) {
  timespec t0;
  clock_gettime(CLOCK_MONOTONIC, &t0);
  Save* save = new Save;
  snprintf(save->dir, sizeof save->dir, "%s", dir);
  save->frame = frame;
  char why[5000] = "";
  if (!keep_state(*save, timeout, part, why, sizeof why)) {
    fprintf(stderr, "guest: STATE refused at frame %u: %s\n", unsigned(frame), why);
    delete save;
    if (asked) capture_boundary_state_answer(boundary::kStateRefused);
    return;
  }
  if (!part) {
    const bool saved = put_state(*save);
    delete save;
    if (asked) capture_boundary_state_answer(saved ? boundary::kStateSaved : boundary::kStateRefused);
    return;
  }
  fprintf(stderr, "guest: STATE copied at frame %u in %.0f ms, written behind the game\n",
          unsigned(frame), ms_since(t0));
  static bool told_exit = false;
  if (!told_exit) atexit(state_save_end), told_exit = true;
  g_behind = true;   // no thread reads it yet
  // Made with every signal blocked, as the save archive's helper (ipc_fs.cpp, helper_start).
  sigset_t all, old;
  sigfillset(&all);
  pthread_sigmask(SIG_SETMASK, &all, &old);
  pthread_t t;
  const bool made = pthread_create(&t, nullptr, behind_main, save) == 0;
  pthread_sigmask(SIG_SETMASK, &old, nullptr);
  if (made) {
    pthread_detach(t);
  } else {   // no thread: written here, the game waits for the disk
    g_behind = false;
    put_and_answer(save);
  }
}

// Both paths use the same scratch tables. Only the new guest copies saves or maps pages.
const char* validate(FILE* f, long size, const char* dir, bool frames, bool preflight) {
  // Nothing of this process changes until every record has been read and checked.
  const char* bad = read_records(f, size, preflight);
  if (bad == nullptr) bad = check_records();
  // A recording or the app starting from this state needs the frame records' part: without it
  // the first compare would record bytes the run that was never stopped did not.
  if (bad == nullptr && frames && g_capture_count == 0)
    bad = "--capture or --boundary: the state was saved without frame records (no CAPTURE record)";
  if (bad == nullptr) bad = save_in_check(dir, preflight || g_live_saves);
  return bad;
}

const char* load_refusal(const char* dir) {
  recover_old(dir);
  char path[4200];
  snprintf(path, sizeof path, "%s/guest.bin", dir);
  struct stat st;
  if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) return "its guest.bin is missing or irregular";
  if (!tables()) return "out of memory";
  FILE* f = fopen(path, "rb");
  if (f == nullptr) return "cannot open <dir>/guest.bin";
  const char* why = validate(f, long(st.st_size), dir, true, true);
  fclose(f);
  if (why != nullptr) return why;
  snprintf(path, sizeof path, "%s/renderer.bin", dir);
  if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) return "it has no renderer.bin";
  if (!capture_boundary_check_renderer(g_capture.frame)) return "renderer.bin failed validation";
  return nullptr;
}

}  // namespace

void state_at_frame(uint32_t frame, bool timeout) {
  // The picture in between stands in guest memory for one pair: what is asked waits for the next.
  if (interp_state_refusal() != nullptr) {
    if (g_save_frame != 0 && frame == g_save_frame) ++g_save_frame;
    return;
  }
  // --boundary: the app's request (boundary.h, "Savestates"), answered at this pair.
  // While a save is written behind the game the next request waits for its answer.
  char dir[boundary::kStatePathBytes];
  const uint32_t kind = behind() ? 0 : capture_boundary_state_request(dir);
  if (kind == boundary::kStateSave) {
    save_now(frame, timeout, dir, g_part >= 0, true);
  } else if (kind == boundary::kStateLoad) {
    if (const char* why = load_refusal(dir)) {
      fprintf(stderr, "guest: STATE load refused at frame %u: %s: %s\n", unsigned(frame), dir, why);
      capture_boundary_state_answer(boundary::kStateRefused);
    } else {
      fprintf(stderr, "guest: STATE load of %s at frame %u: the app starts the guest from it\n", dir,
              unsigned(frame));
      capture_boundary_state_answer(boundary::kStateLoading);
      capture_boundary_load_end(dir);
    }
  } else if (kind != 0) {
    hle_stop("boundary state request: app_state's kind %u is not one the app writes", unsigned(kind));
  }
  if (g_save_frame == 0 || frame != g_save_frame) return;
  g_save_frame = 0;
  state_save_end();
  save_now(frame, timeout, g_save_dir, false, false);
}

void state_save_end() {
  pthread_mutex_lock(&g_behind_lock);
  while (g_behind) pthread_cond_wait(&g_behind_done, &g_behind_lock);
  pthread_mutex_unlock(&g_behind_lock);
}

bool state_part_set(const char* fd, const char** why) {
  char* end = nullptr;
  const long n = strtol(fd, &end, 10);
  struct stat st;
  *why = "not an open descriptor of a file the app and the guest share";
  if (fd[0] < '0' || fd[0] > '9' || *end != '\0' || n < 3 || n > 1023 || fstat(int(n), &st) != 0 ||
      !S_ISREG(st.st_mode))
    return false;
  g_part = int(n);
  return true;
}

bool state_load(const char* dir, bool frames, const char** why) {
  recover_old(dir);
  char path[4200];
  snprintf(path, sizeof path, "%s/guest.bin", dir);
  if (!tables()) {
    *why = "out of memory";
    return false;
  }
  FILE* f = fopen(path, "rb");
  struct stat st;
  if (f == nullptr || fstat(fileno(f), &st) != 0) {
    *why = "cannot open <dir>/guest.bin";
    if (f != nullptr) fclose(f);
    return false;
  }
  const char* bad = validate(f, long(st.st_size), dir, frames, false);
  if (bad == nullptr) bad = save_in_copy(dir);   // the host's files, not guest memory
  if (bad != nullptr) {
    fclose(f);
    *why = bad;
    return false;
  }
  // Memory: replaced ranges as zero pages, the stored pages into them, then their protection.
  bad = memory_state_map(g_ranges, g_range_count);
  for (uint32_t i = 0; bad == nullptr && i < g_page_count; ++i) {
    if (g_pages[i].shadow) continue;
    if (fseek(f, g_pages[i].at, SEEK_SET) != 0 ||
        fread(reinterpret_cast<void*>(g_pages[i].addr), 1, g_pages[i].len, f) != g_pages[i].len)
      bad = "cannot read the pages";
  }
  if (bad == nullptr) bad = memory_state_seal(g_ranges, g_range_count, g_memory.commit);
  // The capture's shadow: the loaded heap, then the stored pages that differed from it.
  if (bad == nullptr && frames && !capture_state_load(g_capture.frame, g_capture.shadow_size))
    bad = "out of memory for the capture's shadow";
  for (uint32_t i = 0; bad == nullptr && frames && i < g_page_count; ++i) {
    if (!g_pages[i].shadow) continue;
    if (fseek(f, g_pages[i].at, SEEK_SET) != 0 ||
        fread(capture_shadow_at(g_pages[i].addr - kLinearBase), 1, g_pages[i].len, f) != g_pages[i].len)
      bad = "cannot read the shadow's pages";
  }
  fclose(f);
  if (bad != nullptr) {   // guest memory was touched: the process cannot go on (exit 2)
    *why = bad;
    return false;
  }
  linear_heap_end_set(g_memory.linear_next);
  // Objects, the pointers between them, the handles, the modules, the scheduler.
  objects_clear();
  for (uint32_t i = 0; i < g_object_count; ++i) {
    const StateObject& s = g_objects[i];
    KObject* o = object_new(ObjKind(s.kind));
    o->refs = s.refs;
    o->a = s.a;
    o->b = s.b;
    o->c = s.c;
    g_made[i] = o;
  }
  for (uint32_t i = 0; i < g_object_count; ++i)
    if (g_objects[i].owner != kStateNone) g_made[i]->p = g_made[g_objects[i].owner];
  for (uint32_t i = 0; i < g_handle_count; ++i)
    handle_slot_set(g_handles[i].slot, g_handles[i].handle, g_made[g_handles[i].object]);
  handle_next_set(g_handle_next);
  gsp_state_load(g_gsp, g_made);
  apt_state_load(g_apt, g_made);
  hid_gx_state_load(g_gx);
  hid_state_load(g_hid, g_hid_anchors, g_made);
  dsp_state_load(g_dsp, g_dsp_inputs, g_made);
  y2r_state_load(g_y2r, g_y2r_conv, g_made);
  svc_net_sites_set(g_net.sites, g_net.count);
  if (const char* why2 = fs_state_load(g_fs, g_fs_files, g_save_sizes, g_fs_file_count, g_made, g_object_count)) {
    *why = why2;
    return false;
  }
  threads_state_load(g_sched, g_threads, g_thread_count, g_made);
  snprintf(g_loaded_line, sizeof g_loaded_line,
           "guest: STATE loaded from %s: frame %u, %u ranges, %u objects, %u threads", dir,
           unsigned(g_sched.frames), unsigned(g_range_count), unsigned(g_object_count),
           unsigned(g_thread_count));
  return true;
}

// The line comes after main()'s own (--capture, --boundary): what follows it is the run's own.
void state_run_loaded() {
  fprintf(stderr, "%s\n", g_loaded_line);
  threads_state_resume(g_main_entry);
}
