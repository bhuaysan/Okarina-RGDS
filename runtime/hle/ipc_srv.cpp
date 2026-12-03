// The service manager "srv:" (docs/overnight/020-ports-and-srv.md). The three request
// headers are listed in docs/reference/Services - 3dbrew.html; the reply headers are
// [from memory] (docs/guest-process.md §10).
// HLE-STATUS [srv:] partial: RegisterClient, EnableNotification, GetServiceHandle
#include "handles.h"
#include "ipc.h"

#include "svc_handlers.h"

namespace {

// The services we answer. Add one only when the game's own run asks for it: the next
// run's STOP line names which comes next.
struct ServiceEntry {
  const char* name;
  uint32_t length;
  ServiceId id;
};

constexpr ServiceEntry kServices[] = {
    {"APT:U", 5, kServiceAptU},
    {"fs:USER", 7, kServiceFsUser},
    {"gsp::Gpu", 8, kServiceGsp},
    {"dsp::DSP", 8, kServiceDsp},
    {"cfg:u", 5, kServiceCfg},
    {"hid:USER", 8, kServiceHid},
    {"ndm:u", 5, kServiceNdm},
    {"y2r:u", 5, kServiceY2r},   // round 135: on the wake-up from the Home Menu
};

// The services GetServiceHandle has handed a session of, one bit per ServiceId: a savestate
// refuses while one whose state it does not store yet was opened (state.cpp). Never cleared.
uint32_t g_opened = 0;

}  // namespace

bool srv_service_opened(uint32_t id) { return (g_opened >> id & 1) != 0; }

const char* service_name(uint32_t id) {
  switch (id) {
    case kServiceSrv:
      return "srv:";
    case kServiceAptU:
      return "APT:U";
    case kServiceFsUser:
      return "fs:USER";
    case kServiceGsp:
      return "gsp::Gpu";
    case kServiceDsp:
      return "dsp::DSP";
    case kServiceCfg:
      return "cfg:u";
    case kServiceHid:
      return "hid:USER";
    case kServiceNdm:
      return "ndm:u";
    case kServiceY2r:
      return "y2r:u";
    default:
      return "?";
  }
}

void srv_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x00010002:  // RegisterClient
      cmd[0] = ipc_header(1, 1, 0);
      cmd[1] = 0;
      return;
    case 0x00020000: {  // EnableNotification: the reply carries a semaphore handle
      // The semaphore counts the notifications waiting for this process (KObject::b).
      // Nothing publishes one, so it starts at 0 and stays there: a thread that waits on it
      // blocks (docs/overnight/022-semaphore-wait.md, ledger A40).
      KObject* n = object_new(ObjKind::semaphore);
      n->b = 0;
      const uint32_t h = handle_open(n);
      cmd[0] = ipc_header(2, 1, 2);
      cmd[1] = 0;
      cmd[2] = 0;
      cmd[3] = h;
      return;
    }
    case 0x00050100: {  // GetServiceHandle: the name starts at cmd[1], its length is cmd[3]
      const uint32_t length = cmd[3];
      if (length == 0 || length > 8) {
        hle_stop("GetServiceHandle name length %u", unsigned(length));
      }
      // An entry matches only when its own length equals `length` AND those `length` bytes
      // are equal: the bytes after the name are leftovers, not zeros, and a prefix of a
      // known name is not that name.
      const char* name = reinterpret_cast<const char*>(&cmd[1]);
      for (const ServiceEntry& e : kServices) {
        if (e.length != length || __builtin_memcmp(e.name, name, length) != 0) continue;
        KObject* s = object_new(ObjKind::session);
        s->a = e.id;
        g_opened |= 1u << e.id;
        cmd[0] = ipc_header(5, 1, 2);
        cmd[1] = 0;
        cmd[2] = 0;
        cmd[3] = handle_open(s);
        return;
      }
      hle_stop("GetServiceHandle '%.*s'", int(length), name);
    }
    default:
      hle_stop("service srv: command 0x%08x", unsigned(cmd[0]));
  }
}
