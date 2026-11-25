// The applet manager "APT:U" (docs/overnight/023-apt-lock.md). Command headers:
// docs/reference/NS and APT Services - 3dbrew.html; request and reply of each command: its
// own saved page. Only the commands the game's own run has asked for are answered.
#include "handles.h"
#include "ipc.h"

#include "svc_handlers.h"
#include "threads.h"

namespace {

// The APT lock: one mutex for the whole process, created on the first GetLockHandle. APT
// keeps one reference of its own, so the object outlives every handle the game closes.
// It starts free: no other applet exists here to hold it (ledger A42).
KObject* g_apt_lock = nullptr;

// The two events of Initialize, made by the first Initialize. APT keeps one reference to
// each, as to the lock: APT is the one that signals them. Both are STICKY (ledger A44).
KObject* g_notification = nullptr;
KObject* g_resume = nullptr;

KObject* apt_event(uint32_t signalled) {
  KObject* e = object_new(ObjKind::event);
  e->a = kResetSticky;
  e->b = signalled;
  object_retain(e);
  return e;
}

}  // namespace

void apt_request(uint32_t* cmd) {
  switch (cmd[0]) {
    case 0x00010040: {  // GetLockHandle (docs/reference/APT_GetLockHandle - 3dbrew.html)
      // Request word 1 is "Flags"; the page does not say what a flag does. The game sends 0.
      if (cmd[1] != 0) hle_stop("GetLockHandle flags 0x%08x", unsigned(cmd[1]));
      if (g_apt_lock == nullptr) {
        g_apt_lock = object_new(ObjKind::mutex);
        object_retain(g_apt_lock);
      }
      cmd[0] = ipc_header(1, 3, 2);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // AppletAttr: AppletPos 0 = POS_APP, no other bit (ledger A43)
      cmd[3] = 0;               // APT state: power button not pressed, no order to close (A43)
      cmd[4] = 0;               // translate descriptor 0x0: one handle, copied (reference, IPC)
      cmd[5] = handle_open(g_apt_lock);
      return;
    }
    case 0x00020080: {  // Initialize (docs/reference/APT_Initialize - 3dbrew.html)
      // Request word 1 is the AppID, word 2 the AppletAttr. The game sends 0x300, "Application"
      // (NS and APT Services, AppIDs), and 0, AppletPos POS_APP. What NS does with other
      // values, beyond the svcBreak cases the page names, is not on a saved page.
      if (cmd[1] != 0x300 || cmd[2] != 0)
        hle_stop("Initialize AppID 0x%08x AppletAttr 0x%08x", unsigned(cmd[1]), unsigned(cmd[2]));
      if (g_notification != nullptr) hle_stop("Initialize a second time");   // not on the page
      // The notification event is "triggered" for APT:InquireNotification; nothing here sends a
      // notification, so it starts clear. The resume event is "triggered at start of
      // execution", so it starts signalled (both quotes: the page, Response).
      g_notification = apt_event(0);
      g_resume = apt_event(1);
      cmd[0] = ipc_header(2, 1, 3);
      cmd[1] = 0;               // result
      cmd[2] = 0x04000000;      // translate descriptor: two handles, copied (reference, IPC)
      cmd[3] = handle_open(g_notification);
      cmd[4] = handle_open(g_resume);
      return;
    }
    default:
      hle_stop("service APT:U command 0x%08x", unsigned(cmd[0]));
  }
}
