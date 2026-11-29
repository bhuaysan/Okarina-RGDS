// The applet manager "APT:U" (docs/overnight/023-apt-lock.md). Command headers:
// docs/reference/NS and APT Services - 3dbrew.html; request and reply of each command: its
// own saved page. Only the commands the game's own run has asked for are answered.
// HLE-STATUS [APT:U] partial: start-up only (A43, A50, A51); no HOME, no sleep
#include <string.h>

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

// Enable was answered (it is answered once). g_parameter: APT holds a parameter for the
// application, "the current parameter data from NS state" that ReceiveParameter returns once
// (docs/reference/APT_ReceiveParameter - 3dbrew.html). The only one is the start parameter
// Initialize puts there: command 1 COMMAND_WAKEUP from the Home Menu, no data, no handle (A50).
bool g_enabled = false;
bool g_parameter = false;

// Round 132: the notification queued for InquireNotification, 0 while none is (NOTIFICATION_NONE,
// NS and APT Services, "Notification"). One at a time: a second before the first is inquired
// stops (apt_notify), since what NS does then is on no saved page.
uint32_t g_notified = 0;
// Round 132: a SLEEP_QUERY was notified and not yet answered with ReplySleepQuery.
bool g_sleep_query = false;

KObject* apt_event(uint32_t signalled) {
  KObject* e = object_new(ObjKind::event);
  e->a = kResetSticky;
  e->b = signalled;
  object_retain(e);
  return e;
}

}  // namespace

KObject* apt_notify(uint32_t notification) {
  if (g_notification == nullptr) hle_stop("notification %u before APT Initialize", unsigned(notification));
  if (g_notified != 0)
    hle_stop("notification %u while notification %u is not inquired yet", unsigned(notification),
             unsigned(g_notified));
  g_notified = notification;
  if (notification == 3) g_sleep_query = true;   // NOTIFICATION_SLEEP_QUERY
  return g_notification;   // APT's own reference keeps it alive after the game closes its handle
}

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
      // ReceiveParameter "is called when the second APT:Initialize event is triggered. It
      // returns a signal type indicating why it was triggered" (its page): the start of
      // execution leaves a parameter waiting, the one this process gets (ledger A50).
      g_parameter = true;
      cmd[0] = ipc_header(2, 1, 3);
      cmd[1] = 0;               // result
      cmd[2] = 0x04000000;      // translate descriptor: two handles, copied (reference, IPC)
      cmd[3] = handle_open(g_notification);
      cmd[4] = handle_open(g_resume);
      return;
    }
    case 0x00030040: {  // Enable (docs/reference/APT_Enable - 3dbrew.html)
      // Request word 1 is the AppletAttr; the game sends that of its Initialize, 0, once and
      // after Initialize. The page gives only the layout: what NS does on Enable beyond its
      // reply is on no saved page, and nothing is done here (ledger A50).
      if (g_notification == nullptr) hle_stop("Enable before Initialize");
      if (cmd[1] != 0) hle_stop("Enable AppletAttr 0x%08x", unsigned(cmd[1]));
      if (g_enabled) hle_stop("Enable a second time");
      g_enabled = true;
      cmd[0] = ipc_header(3, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x000B0040:  // InquireNotification (docs/reference/APT_InquireNotification - 3dbrew.html)
      // Word 1 the AppID; the reply's word 2 the notification. The game sends 0x300 from its APT
      // thread once the notification event woke it (0x0041C0A4, wrapper 0x00423B74) and reads
      // the low byte of word 2. With none queued the game would take NOTIFICATION_NONE (0) as
      // an error (its jump table at 0x0041C104 sends 0 where it sends values past 11), and what
      // NS answers then is on no page: stopped.
      if (cmd[1] != 0x300) hle_stop("InquireNotification AppID 0x%08x", unsigned(cmd[1]));
      if (g_notified == 0) hle_stop("InquireNotification with no notification queued");
      cmd[0] = ipc_header(0xB, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = g_notified;      // the notification (NS and APT Services, "Notification")
      g_notified = 0;           // taken: the next one may be queued
      return;
    case 0x003E0080:  // ReplySleepQuery (docs/reference/APT_ReplySleepQuery - 3dbrew.html)
      // Word 1 the AppID, word 2 the QueryReply (NS and APT Services, "QueryReply": 0
      // REPLY_REJECT, 1 REPLY_ACCEPT, 2 REPLY_LATER); the reply is the result alone.
      if (cmd[1] != 0x300 || cmd[2] > 2)
        hle_stop("ReplySleepQuery AppID 0x%08x reply %u", unsigned(cmd[1]), unsigned(cmd[2]));
      if (g_sleep_query && cmd[2] != 1)
        hle_stop("ReplySleepQuery %u to a sleep query", unsigned(cmd[2]));
      if (g_sleep_query) {
        // REPLY_ACCEPT: the system goes to sleep and tells the application so. ASSUMPTION: NS
        // answers an accepted sleep query with NOTIFICATION_SLEEP_ACCEPTED (5) at once; flips
        // if the system is seen to send something else or nothing.
        g_sleep_query = false;
        if (g_notified != 0) hle_stop("ReplySleepQuery while notification %u is queued", unsigned(g_notified));
        g_notified = 5;
        threads_signal(g_notification);
      }
      // The game also sends REPLY_REJECT after a HOME notification, with no sleep query
      // outstanding (main thread, 0x002FA198). ASSUMPTION: NS accepts a reply with no query
      // outstanding and does nothing with it; flips if NS is seen to fail it.
      cmd[0] = ipc_header(0x3E, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00430040:  // NotifyToWait (docs/reference/APT_NotifyToWait - 3dbrew.html)
      // Word 1 is an AppID (the game sends 0x300). "This function is a stub in the NS module.
      // It does nothing and always returns 0."
      cmd[0] = ipc_header(0x43, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x000D0080: {  // ReceiveParameter (docs/reference/APT_ReceiveParameter - 3dbrew.html)
      // Word 1 the AppID, word 2 the parameter size the caller takes ("max is 0x1000"), and at
      // +0x100 the static buffer descriptor (size << 14) | 2 and its address. The game sends
      // 0x300, 0x1000 and an unaligned address (site 0x00493EDC).
      const uint32_t* buffer = cmd + 0x100 / 4;
      if (cmd[1] != 0x300) hle_stop("ReceiveParameter AppID 0x%08x", unsigned(cmd[1]));
      if (cmd[2] > 0x1000 || buffer[0] != ((cmd[2] << 14) | 2))
        hle_stop("ReceiveParameter size 0x%08x descriptor 0x%08x", unsigned(cmd[2]),
                 unsigned(buffer[0]));
      // Without a parameter the command "will return an error"; which one, the page does not say.
      if (!g_parameter) hle_stop("ReceiveParameter with no parameter");
      g_parameter = false;      // "NS will clear a flag in the NS state"
      cmd[0] = ipc_header(0xD, 4, 4);   // 0x000D0104, as on the page
      cmd[1] = 0;               // result
      cmd[2] = 0x101;           // sender AppID: Home Menu (NS and APT Services, AppIDs; A50)
      cmd[3] = 1;               // command: COMMAND_WAKEUP (NS and APT Services, Command; A50)
      cmd[4] = 0;               // actual parameter size: no data, so nothing is copied
      cmd[5] = 0x10;            // move handle descriptor (the page)
      cmd[6] = 0;               // no handle: "value 0x0 is written" (IPC, Handle Translation)
      cmd[7] = (0 << 14) | 2;   // static buffer descriptor of 0 bytes
      cmd[8] = buffer[1];       // the caller's buffer, left untouched
      return;
    }
    case 0x004B00C2: {  // AppletUtility (docs/reference/APT_AppletUtility - 3dbrew.html)
      // Word 1 the utility, 2 the input size, 3 the output size, 4 the descriptor
      // (input size << 14) | 0x402, 5 the input; at +0x100 the output's static buffer
      // descriptor (output size << 14) | 2 and its address. The game sends utility 7
      // UnlockTransition with the 4-byte transition 0x14, and utility 4 SleepIfShellClosed
      // with a 1-byte input 0; each with a 1-byte output (sites 0x002D3470, 0x002D3444).
      const uint32_t* out = cmd + 0x100 / 4;
      const uint32_t utility = cmd[1], in_size = cmd[2], out_size = cmd[3];
      uint32_t value = 0;
      if (!((utility == 7 && in_size == 4) || (utility == 4 && in_size == 1)) || out_size != 1 ||
          cmd[4] != ((in_size << 14) | 0x402) || out[0] != ((out_size << 14) | 2))
        hle_stop("AppletUtility %u input 0x%x output 0x%x", unsigned(utility), unsigned(in_size),
                 unsigned(out_size));
      if (!guest_range_ok(cmd[5], in_size))
        hle_stop("AppletUtility input at 0x%08x: not guest memory", unsigned(cmd[5]));
      memcpy(&value, reinterpret_cast<const void*>(cmd[5]), in_size);   // may be unaligned
      if (value != (utility == 7 ? 0x14u : 0u))
        hle_stop("AppletUtility %u value 0x%08x", unsigned(utility), unsigned(value));
      // Both are void on the page, so nothing is written to the output. The reply is the
      // page's three words; result and Applet Result 0, as the game needs (ledger A51).
      cmd[0] = ipc_header(0x4B, 2, 0);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // Applet Result
      return;
    }
    default:
      hle_stop("service APT:U command 0x%08x", unsigned(cmd[0]));
  }
}
