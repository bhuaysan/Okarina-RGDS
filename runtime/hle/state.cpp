// Savestates (ROADMAP item 131, D43): the format of <dir>/guest.bin, the table of modules, the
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

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../guest/ranges.h"
#include "ipc.h"
#include "svc_handlers.h"

namespace {

constexpr char kMagic[8] = {'O', 'O', 'T', '3', 'D', 'S', 'S', 'T'};
constexpr uint32_t kVersion = 2;   // 1: round 182, no service state but GSP's and APT's lock
constexpr uint32_t kMaxObjects = 4096;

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
                                          sizeof(StateDspInput)};
static_assert(sizeof(StateRange) % 4 == 0 && sizeof(StateObject) % 4 == 0 &&
              sizeof(StateGsp) % 4 == 0 && sizeof(StateGx) % 4 == 0 && sizeof(StateHid) % 4 == 0 &&
              sizeof(StateDsp) % 4 == 0 && sizeof(StateDspInput) % 4 == 0);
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
bool srv_fs() { return srv_service_opened(kServiceFsUser); }
bool srv_y2r() { return srv_service_opened(kServiceY2r); }
bool net_used() { return svc_net_sites_seen() != 0; }
constexpr Module kModules[] = {
    {"kernel objects and the handle table (handles.cpp)", Keep::saved, "", nullptr},
    {"threads, the scheduler and the virtual clock (threads.cpp)", Keep::saved, "", nullptr},
    {"guest memory: the ranges, the commit total, the linear heap's end (loader.cpp, svc_memory.cpp)",
     Keep::saved, "", nullptr},
    {"srv: (ipc_srv.cpp)", Keep::nothing,
     "its sessions are kernel objects; the services it opened only decide refusals here, and at a "
     "save they are all services whose state is stored or has none",
     nullptr},
    {"cfg:u (ipc_cfg.cpp)", Keep::nothing, "answers from constants", nullptr},
    {"ndm:u (ipc_ndm.cpp)", Keep::nothing, "no state", nullptr},
    {"gsp::Gpu: rights, relay event, shared block (ipc_gsp.cpp)", Keep::saved, "",
     nullptr},
    {"gsp::Gpu: VRAM's contents (a read-only range GSP writes: its pages, state_memory.cpp)",
     Keep::saved, "", nullptr},
    {"APT:U: its lock, events, parameter and notifications (ipc_apt.cpp)", Keep::saved, "", nullptr},
    {"hid:USER: its block, events, pad and script cursors (ipc_hid.cpp)", Keep::saved, "", nullptr},
    {"hid --gx-hash fingerprint (ipc_hid.cpp)", Keep::saved, "", nullptr},
    {"hid --record-input recorder", Keep::not_yet,
     "it records the app's samples, which come through --boundary; a state does not hold the boundary",
     hid_record_on},
    {"dsp::DSP: its flags, events, volumes and 24 inputs (ipc_dsp.cpp); DSP memory with the memory",
     Keep::saved, "", nullptr},
    {"fs:USER and its files (ipc_fs.cpp)", Keep::not_yet, "round 183", srv_fs},
    {"y2r:u (ipc_y2r.cpp)", Keep::not_yet, "round 183", srv_y2r},
    {"--capture, --boundary, --measure (capture.cpp)", Keep::not_yet, "round 183", capture_active},
    {"svc.cpp's diagnostics (--svc-trace, the kept ring)", Keep::nothing,
     "diagnostics: a loaded run's trace starts at the load; the ring is --boundary's", nullptr},
    {"the seccomp net (runtime/guest/trap.cpp)", Keep::not_yet,
     "round 183: a call it answered leaves its sites seen, a thread parked in it has its VFP "
     "state in the signal frame",
     net_used},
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

bool tables() {
  if (g_objects == nullptr) g_objects = static_cast<StateObject*>(malloc(kMaxObjects * sizeof(StateObject)));
  if (g_made == nullptr) g_made = static_cast<KObject**>(malloc(kMaxObjects * sizeof(KObject*)));
  return g_objects != nullptr && g_made != nullptr;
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
  if (const char* t = threads_state_refusal()) return t;
  if (const char* g = gsp_state_refusal()) return g;
  if (!tables()) return "out of memory";
  g_object_count = objects_number();
  if (g_object_count > kMaxObjects) return "more kernel objects than a state holds";
  threads_state_account();
  gsp_state_account();
  apt_state_account();
  hid_state_account();
  dsp_state_account();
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
    } else if (o->kind != ObjKind::thread && o->p != nullptr) {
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

struct Out {
  FILE* f;
  bool ok;
  void put(const void* p, size_t n) { ok = ok && fwrite(p, 1, n, f) == n; }
  void rec(uint32_t type, const void* p, uint32_t n) {
    const uint32_t head[2] = {type, n};
    put(head, 8);
    put(p, n);
  }
};

// guest.bin and meta.txt into dir (an empty directory); false: the reason in why.
bool write_files(const char* dir, uint32_t frame, uint64_t* stored, char* why, size_t size) {
  char path[4200];
  snprintf(path, sizeof path, "%s/guest.bin", dir);
  Out o{fopen(path, "wb"), true};
  if (o.f == nullptr) {
    snprintf(why, size, "cannot create %s: %s", path, strerror(errno));
    return false;
  }
  o.put(kMagic, 8);
  const uint32_t head[2] = {kVersion, frame};
  o.put(head, 8);
  o.put(&g_image_hash, 8);
  uint64_t writable = 0;
  *stored = 0;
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
  o.rec(kRecEnd, nullptr, 0);
  o.ok = o.ok && fflush(o.f) == 0 && fsync(fileno(o.f)) == 0;
  o.ok = fclose(o.f) == 0 && o.ok;
  if (!o.ok) {
    snprintf(why, size, "cannot write %s: %s", path, strerror(errno));
    return false;
  }
  snprintf(path, sizeof path, "%s/meta.txt", dir);
  FILE* m = fopen(path, "w");
  bool ok = m != nullptr;
  if (ok) {
    fprintf(m, "format %u\nframe %u\nticks %llu\nimage-fnv1a64 0x%016llx\nwritable-bytes %llu\nstored-bytes %llu\n",
            unsigned(kVersion), unsigned(frame), (unsigned long long)g_sched.ticks,
            (unsigned long long)g_image_hash, (unsigned long long)writable, (unsigned long long)*stored);
    ok = fflush(m) == 0 && fsync(fileno(m)) == 0;
    ok = fclose(m) == 0 && ok;
  }
  if (!ok) {
    snprintf(why, size, "cannot write %s: %s", path, strerror(errno));
    return false;
  }
  return true;
}

void remove_dir(const char* dir) {   // what a save puts into a directory, then the directory
  char path[4200];
  snprintf(path, sizeof path, "%s/guest.bin", dir);
  unlink(path);
  snprintf(path, sizeof path, "%s/meta.txt", dir);
  unlink(path);
  rmdir(dir);
}

// Written into <dir>.tmp, then put in place by one rename: a kill during a save leaves the old
// state (or none) at <dir>, never a partial one. An old <dir> is swapped with the new one
// (renameat2 RENAME_EXCHANGE, docs/reference/rename(2)) and then removed.
bool write_state(uint32_t frame, uint64_t* stored, char* why, size_t size) {
  char tmp[4200];
  snprintf(tmp, sizeof tmp, "%s.tmp", g_save_dir);
  remove_dir(tmp);   // left by a save that was killed
  if (mkdir(tmp, 0755) != 0) {
    snprintf(why, size, "cannot make %s: %s", tmp, strerror(errno));
    return false;
  }
  if (!write_files(tmp, frame, stored, why, size)) {
    remove_dir(tmp);
    return false;
  }
  struct stat st;
  const bool old = stat(g_save_dir, &st) == 0;
  const int r = old ? renameat2(AT_FDCWD, tmp, AT_FDCWD, g_save_dir, RENAME_EXCHANGE)
                    : rename(tmp, g_save_dir);
  if (r != 0) {
    snprintf(why, size, "cannot put %s in place: %s", g_save_dir, strerror(errno));
    remove_dir(tmp);
    return false;
  }
  if (old) remove_dir(tmp);   // the old state, now under the temporary name
  return true;
}

// --- the load ---------------------------------------------------------------------------------

struct Pages {
  uint32_t addr, len;
  long at;   // the payload's offset in the file
};
Pages* g_pages = nullptr;
uint32_t g_page_count = 0, g_page_cap = 0;

char g_load_why[256];
const char* fail(const char* format, uint32_t a = 0, uint32_t b = 0) {
  snprintf(g_load_why, sizeof g_load_why, format, unsigned(a), unsigned(b));
  return g_load_why;
}

// Reads every record of f (size bytes) into the tables; the pages only as offsets.
const char* read_records(FILE* f, long size) {
  char magic[8];
  uint32_t head[2];
  uint64_t hash = 0;
  if (fread(magic, 1, 8, f) != 8 || fread(head, 4, 2, f) != 2 || fread(&hash, 8, 1, f) != 1)
    return "the file ends early (in its header)";
  if (memcmp(magic, kMagic, 8) != 0) return "not a state file (magic)";
  if (head[0] != kVersion) return fail("format version %u, this guest reads %u", head[0], kVersion);
  if (hash != g_image_hash) return "saved from another image";
  uint32_t seen[kRecCount] = {};
  bool end = false;
  g_range_count = g_object_count = g_handle_count = g_thread_count = g_page_count = 0;
  g_hid_anchor_count = g_dsp_input_count = 0;
  while (!end) {
    uint32_t rec[2];
    const long at = ftell(f);
    if (fread(rec, 4, 2, f) != 2) return fail("the file ends early (at byte %u)", uint32_t(at));
    const uint32_t type = rec[0], n = rec[1];
    if (type >= kRecCount) return fail("a record of unknown type %u at byte %u", type, uint32_t(at));
    if (uint64_t(n) > uint64_t(size - at - 8)) return fail("the file ends early (record type %u at byte %u)", type, uint32_t(at));
    if (type == kRecPages ? (n < 4 + kPage || (n - 4) % kPage != 0) : n != kRecSize[type])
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
      case kRecPages: {
        if (g_page_count == g_page_cap) {
          g_page_cap = g_page_cap * 2 + 64;
          g_pages = static_cast<Pages*>(realloc(g_pages, g_page_cap * sizeof(Pages)));
          if (g_pages == nullptr) return "out of memory";
        }
        uint32_t addr = 0;
        if (fread(&addr, 4, 1, f) != 1) return "the file ends early";
        g_pages[g_page_count++] = Pages{addr, n - 4, ftell(f)};
        if (fseek(f, long(n - 4), SEEK_CUR) != 0) return "the file ends early";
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
  const uint32_t once[] = {kRecMemory, kRecHandles, kRecSched, kRecGsp, kRecApt, kRecGx, kRecHid, kRecDsp};
  for (uint32_t t : once)
    if (seen[t] != 1) return fail("record type %u appears %u times, not once", t, seen[t]);
  if (g_sched.frames != head[1]) return "the header's frame is not the scheduler's";
  if (g_dsp_input_count != kDspInputs) return "fewer DSPINPUT records than the DSP has inputs";
  return nullptr;
}

// Every index names an object of the right kind, and every object's references are those the
// records give it (as a save's census counts them).
const char* check_records() {
  if (const char* why = memory_state_check(g_ranges, g_range_count)) return why;
  for (uint32_t i = 0; i < g_page_count; ++i) {
    const Pages& p = g_pages[i];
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
    // A session's service: a save refuses while fs:USER, hid:USER, dsp::DSP or y2r:u is open
    // (kModules), so only these can be stored. Any other would reach state that was not loaded,
    // and an fs file session's c is a host descriptor (ipc_fs.cpp: fd = c - 1).
    if (o.kind == uint32_t(ObjKind::session) && o.a != kServiceSrv && o.a != kServiceAptU &&
        o.a != kServiceGsp && o.a != kServiceCfg && o.a != kServiceNdm && o.a != kServiceHid &&
        o.a != kServiceDsp)
      return fail("object %u is a session of service %u, which a state cannot hold", i, o.a);
  }
  StateRange service = {0, 0, 1, 1};   // DSP memory, when the DSP record says it is mapped
  if (!dsp_state_memory(g_dsp, &service.addr, &service.len)) service.len = 0;
  if (const char* why = memory_state_made_check(g_ranges, g_range_count, g_objects, g_object_count,
                                                g_memory.linear_next, service))
    return why;
  uint32_t slots_seen[kHandleSlots / 32] = {};
  for (uint32_t i = 0; i < g_handle_count; ++i) {
    const StateHandle& h = g_handles[i];
    if (h.slot >= kHandleSlots || h.handle == 0 || h.object >= g_object_count ||
        (slots_seen[h.slot / 32] >> (h.slot % 32) & 1) != 0)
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
                                  g_dsp.semaphore_event};
  for (uint32_t r : module_refs)
    if (r != kStateNone) ++counted[r];
  for (uint32_t i = 0; i < g_object_count; ++i)
    if (counted[i] != g_objects[i].refs)
      return fail("object %u has %u references, the records give it another number", i, g_objects[i].refs);
  return nullptr;
}

}  // namespace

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

void state_image_set(const Image& image) {
  // The image as loaded and patched: every range below the stub area is one of its segments.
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
  g_image_hash = h;
  g_main_entry = image.entry;
  g_exec = StateExec{image.exec_addr, image.exec_size};
}

void state_at_frame(uint32_t frame, bool timeout) {
  if (g_save_frame == 0 || frame != g_save_frame) return;
  g_save_frame = 0;
  char why[512];
  if (refusal(why, sizeof why) != nullptr) {
    fprintf(stderr, "guest: STATE refused at frame %u: %s\n", unsigned(frame), why);
    return;
  }
  g_thread_count = threads_state_save(&g_sched, g_threads, timeout);
  uint64_t stored = 0;
  if (!write_state(frame, &stored, why, sizeof why)) {
    fprintf(stderr, "guest: STATE refused at frame %u: %s\n", unsigned(frame), why);
    return;
  }
  fprintf(stderr, "guest: STATE saved at frame %u to %s: %u ranges, %llu bytes stored, %u objects, %u threads\n",
          unsigned(frame), g_save_dir, unsigned(g_range_count), (unsigned long long)stored,
          unsigned(g_object_count), unsigned(g_thread_count));
}

bool state_load(const char* dir, const char** why) {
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
  // Nothing of this process changes until every record has been read and checked.
  const char* bad = read_records(f, long(st.st_size));
  if (bad == nullptr) bad = check_records();
  if (bad != nullptr) {
    fclose(f);
    *why = bad;
    return false;
  }
  // Memory: replaced ranges as zero pages, the stored pages into them, then their protection.
  bad = memory_state_map(g_ranges, g_range_count);
  for (uint32_t i = 0; bad == nullptr && i < g_page_count; ++i) {
    if (fseek(f, g_pages[i].at, SEEK_SET) != 0 ||
        fread(reinterpret_cast<void*>(g_pages[i].addr), 1, g_pages[i].len, f) != g_pages[i].len)
      bad = "cannot read the pages";
  }
  fclose(f);
  if (bad == nullptr) bad = memory_state_seal(g_ranges, g_range_count, g_memory.commit);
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
  threads_state_load(g_sched, g_threads, g_thread_count, g_made);
  fprintf(stderr, "guest: STATE loaded from %s: frame %u, %u ranges, %u objects, %u threads\n", dir,
          unsigned(g_sched.frames), unsigned(g_range_count), unsigned(g_object_count),
          unsigned(g_thread_count));
  return true;
}

void state_run_loaded() { threads_state_resume(g_main_entry); }
