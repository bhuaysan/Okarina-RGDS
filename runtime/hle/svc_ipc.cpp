// svc 0x2D ConnectToPort and 0x32 SendSyncRequest (docs/overnight/020-ports-and-srv.md).
// Port names are C strings of at most 11 characters (docs/reference/SVC - 3dbrew.html,
// ConnectToPort); a request travels in the calling thread's thread-local block at +0x80
// (docs/reference/Thread Local Storage - 3dbrew.html).
#include "handles.h"
#include "ipc.h"

#include "svc_handlers.h"

// svc 0x2D ConnectToPort. In: r1 pointer to the port name. Out: r0 result, r1 session handle.
void svc_connect_to_port(GuestCpu* cpu) {
  // The exact error code for a bad name is unknown; any value with bit 31 set is correct
  // for now.
  char name[12];
  uint32_t len = 0;
  bool terminated = false;
  while (len < 12 && guest_range_ok(cpu->r[1] + len, 1)) {
    const char c = *reinterpret_cast<const char*>(cpu->r[1] + len);
    if (c == 0) {
      terminated = true;
      break;
    }
    name[len++] = c;
  }
  if (!terminated) {  // no zero within 12 bytes, or a byte outside guest memory
    cpu->r[0] = kResultInvalidHandle;
    return;
  }
  if (len == 4 && __builtin_memcmp(name, "srv:", 4) == 0) {
    KObject* s = object_new(ObjKind::session);
    s->a = kServiceSrv;
    cpu->r[1] = handle_open(s);
    cpu->r[0] = kResultSuccess;
    return;
  }
  // The error display port (docs/reference/IPC - 3dbrew.html, ipc_err.cpp).
  if (len == 5 && __builtin_memcmp(name, "err:f", 5) == 0) {
    KObject* s = object_new(ObjKind::session);
    s->a = kServiceErrF;
    cpu->r[1] = handle_open(s);
    cpu->r[0] = kResultSuccess;
    return;
  }
  // name is not zero-terminated: print exactly the len characters read (len < 12 here).
  hle_stop("ConnectToPort '%.*s'", static_cast<int>(len), name);
}

// svc 0x32 SendSyncRequest. In: r0 session handle; request at thread-local block +0x80.
// Out: r0 result; reply in the same place.
void svc_send_sync_request(GuestCpu* cpu) {
  KObject* s = handle_get(cpu->r[0], ObjKind::session);
  if (s == nullptr) {
    cpu->r[0] = kResultInvalidHandle;
    return;
  }
  uint32_t* cmd = reinterpret_cast<uint32_t*>(cpu->guest_tls + 0x80);
  switch (s->a) {
    case kServiceSrv:
      srv_request(cmd);
      break;
    case kServiceAptU:
      apt_request(cmd);
      break;
    case kServiceFsUser:
      fs_request(cmd);
      break;
    case kServiceGsp:
      gsp_request(cmd);
      break;
    case kServiceDsp:
      dsp_request(cmd);
      break;
    case kServiceCfg:
      cfg_request(cmd);
      break;
    case kServiceHid:
      hid_request(cmd);
      break;
    case kServiceNdm:
      ndm_request(cmd);
      break;
    case kServiceY2r:
      y2r_request(cmd);
      break;
    case kServiceErrF:
      err_request(cmd);
      break;
    case kServiceFsFile:
      fs_file_request(s, cmd);
      break;
    default:
      hle_stop("service %s command 0x%08x", service_name(s->a), unsigned(cmd[0]));
  }
  cpu->r[0] = kResultSuccess;
}
