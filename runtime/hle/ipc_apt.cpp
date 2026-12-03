// The applet manager "APT:U" (docs/overnight/023-apt-lock.md). Command headers:
// docs/reference/NS and APT Services - 3dbrew.html; request and reply of each command: its
// own saved page. Only the commands the game's own run has asked for are answered.
// HLE-STATUS [APT:U] partial: start-up (A43, A50, A51); HOME and sleep notifications (round 132); JumpToHomeMenu with an at-once wake-up (round 135); the app's HOME and SLEEP through the boundary (round 138); savestate: stored
#include <stdio.h>
#include <string.h>

#include "handles.h"
#include "ipc.h"
#include "state.h"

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
// (docs/reference/APT_ReceiveParameter - 3dbrew.html): g_parameter_command from the Home Menu,
// no data, no handle. The first is the start parameter Initialize puts there: command 1
// COMMAND_WAKEUP (A50); round 132 adds the Home Menu's answers on the way to it and back.
bool g_enabled = false;
bool g_parameter = false;
uint32_t g_parameter_command = 0;

// Round 132: the notification queued for InquireNotification, 0 while none is (NOTIFICATION_NONE,
// NS and APT Services, "Notification"). One at a time: a second before the first is inquired
// stops (apt_notify), since what NS does then is on no saved page.
uint32_t g_notified = 0;
// Round 132: a SLEEP_QUERY was notified and not yet answered with ReplySleepQuery.
bool g_sleep_query = false;
// Round 135: NOTIFICATION_SLEEP_ACCEPTED was queued and ReplySleepNotificationComplete has not
// come yet.
bool g_sleep_accepted = false;
// Round 132: PrepareToJumpToHomeMenu was answered and JumpToHomeMenu has not come yet.
bool g_home_prepared = false;
// Round 138: HOME_BUTTON_1 was notified and the Home Menu's wake-up (11) not yet received: the
// game is on its way to the Home Menu or back (apt_can_notify), and the app's next event waits.
// ASSUMPTION: the game answers every HOME_BUTTON_1 by going to the Home Menu (JumpToHomeMenu)
// and receiving its wake-up, as in every traced run (rounds 132-138); flips if a run holds an app
// event ("guest: app ... held") after a HOME the game did not follow - its later events would
// then wait for ever.
bool g_home_away = false;

constexpr uint32_t kHomeMenu = 0x101;   // the Home Menu's AppID (NS and APT Services, AppIDs)

KObject* apt_event(uint32_t signalled) {
  KObject* e = object_new(ObjKind::event);
  e->a = kResetSticky;
  e->b = signalled;
  object_retain(e);
  return e;
}

}  // namespace

// --- savestates (state.h, docs/savestate.md): every global above, the objects as indices ------
void apt_state_account() {   // APT's own references: its lock and Initialize's two events
  object_account(g_apt_lock);
  object_account(g_notification);
  object_account(g_resume);
}

void apt_state_save(StateApt* s) {
  *s = StateApt{};
  s->lock = state_index(g_apt_lock);
  s->notification = state_index(g_notification);
  s->resume = state_index(g_resume);
  s->enabled = g_enabled;
  s->parameter = g_parameter;
  s->parameter_command = g_parameter_command;
  s->notified = g_notified;
  s->sleep_query = g_sleep_query;
  s->sleep_accepted = g_sleep_accepted;
  s->home_prepared = g_home_prepared;
  s->home_away = g_home_away;
}

const char* apt_state_check(const StateApt& s, const StateObject* objects, uint32_t n) {
  // Initialize makes both events at once (apt_event: sticky), so both are there or neither;
  // every flag is a bool; the parameter's command and the notification are values this file
  // sets (0, 1, 3, 11; 0, 1, 3, 5, 6).
  const bool events = s.notification != kStateNone && s.resume != kStateNone;
  if (!state_index_ok(s.lock, objects, n, ObjKind::mutex) ||
      !state_index_ok(s.notification, objects, n, ObjKind::event) ||
      !state_index_ok(s.resume, objects, n, ObjKind::event) ||
      (s.notification == kStateNone) != (s.resume == kStateNone) ||
      (events && (objects[s.notification].a != kResetSticky || objects[s.resume].a != kResetSticky)) ||
      s.enabled > 1 || s.parameter > 1 || s.sleep_query > 1 || s.sleep_accepted > 1 ||
      s.home_prepared > 1 || s.home_away > 1 ||
      (s.parameter_command != 0 && s.parameter_command != 1 && s.parameter_command != 3 &&
       s.parameter_command != 11) ||
      (s.notified != 0 && s.notified != 1 && s.notified != 3 && s.notified != 5 && s.notified != 6))
    return "the APT:U record is malformed";
  return nullptr;
}

void apt_state_load(const StateApt& s, KObject* const* objects) {
  g_apt_lock = state_object(s.lock, objects);
  g_notification = state_object(s.notification, objects);
  g_resume = state_object(s.resume, objects);
  g_enabled = s.enabled != 0;
  g_parameter = s.parameter != 0;
  g_parameter_command = s.parameter_command;
  g_notified = s.notified;
  g_sleep_query = s.sleep_query != 0;
  g_sleep_accepted = s.sleep_accepted != 0;
  g_home_prepared = s.home_prepared != 0;
  g_home_away = s.home_away != 0;
}

KObject* apt_notify(uint32_t notification) {
  if (g_notification == nullptr) hle_stop("notification %u before APT Initialize", unsigned(notification));
  if (g_notified != 0)
    hle_stop("notification %u while notification %u is not inquired yet", unsigned(notification),
             unsigned(g_notified));
  g_notified = notification;
  if (notification == 3) g_sleep_query = true;   // NOTIFICATION_SLEEP_QUERY
  if (notification == 1) g_home_away = true;     // NOTIFICATION_HOME_BUTTON_1
  fprintf(stderr, "guest: APT notification %u (%s)\n", unsigned(notification),
          notification == 1 ? "HOME_BUTTON_1" : notification == 3 ? "SLEEP_QUERY" : "?");
  return g_notification;   // APT's own reference keeps it alive after the game closes its handle
}

bool apt_can_notify() {
  return g_notification != nullptr && !g_parameter && g_notified == 0 && !g_sleep_query &&
         !g_sleep_accepted && !g_home_prepared && !g_home_away;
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
      g_parameter_command = 1;  // COMMAND_WAKEUP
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
        g_sleep_accepted = true;
        threads_signal(g_notification);
      }
      // The game also sends REPLY_REJECT after a HOME notification, with no sleep query
      // outstanding (main thread, 0x002FA198). ASSUMPTION: NS accepts a reply with no query
      // outstanding and does nothing with it; flips if NS is seen to fail it.
      cmd[0] = ipc_header(0x3E, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x003F0040:  // ReplySleepNotificationComplete
                      // (docs/reference/APT_ReplySleepNotificationComplete - 3dbrew.html)
      // Word 1 the AppID; the reply is the result. "Signals APT that the given AppID has prepared
      // and is ready for the system to go into sleep mode." The game sends 0x300 after
      // NOTIFICATION_SLEEP_ACCEPTED, once its DSP sleeps and the component is unloaded (site
      // 0x00453F98). The shell opens again at once here (ROADMAP D30, item 74): the system
      // sleeps and wakes, and tells the application so. ASSUMPTION: a system whose shell opens
      // at once answers ReplySleepNotificationComplete with NOTIFICATION_SLEEP_AWAKE (6) at
      // once and nothing else; flips if a 3DS is seen to send another notification or a
      // parameter on waking.
      if (cmd[1] != 0x300) hle_stop("ReplySleepNotificationComplete AppID 0x%08x", unsigned(cmd[1]));
      if (!g_sleep_accepted) hle_stop("ReplySleepNotificationComplete with no sleep accepted");
      if (g_notified != 0)
        hle_stop("ReplySleepNotificationComplete while notification %u is queued", unsigned(g_notified));
      g_sleep_accepted = false;
      g_notified = 6;           // NOTIFICATION_SLEEP_AWAKE
      fprintf(stderr, "guest: APT the shell opens at once: notification 6 (SLEEP_AWAKE)\n");
      threads_signal(g_notification);
      cmd[0] = ipc_header(0x3F, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00090040:  // IsRegistered (docs/reference/APT_IsRegistered - 3dbrew.html)
      // Word 1 the AppID; reply word 2 "u8 output: 0 = not registered, 1 = registered". "An
      // AppID is "registered" once the process associated with the AppID uses APT:Enable."
      // After a HOME notification the game asks for 0x400 (0x002CE780, from 0x002CE304), then,
      // before JumpToHomeMenu, for the Home Menu AppID of GetAppletManInfo, 0x101, every 10 ms
      // until it is registered (0x002D3540-0x002D35D8). No library applet runs here: 0x400 is
      // not registered. The Home Menu launched the application (ledger A50) and handles its
      // return (NS and APT Services: "Applets returning to home-menu ..."). ASSUMPTION: the Home
      // Menu counts as registered for the application's whole run; flips if a Home Menu is seen
      // to be unregistered while an application runs. Only what the game sends is answered.
      if (cmd[1] != 0x400 && cmd[1] != kHomeMenu)
        hle_stop("IsRegistered AppID 0x%08x", unsigned(cmd[1]));
      cmd[2] = cmd[1] == kHomeMenu ? 1 : 0;   // registered
      cmd[0] = ipc_header(9, 2, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00050040:  // GetAppletManInfo (docs/reference/APT_GetAppletManInfo - 3dbrew.html)
      // Word 1 an AppletPos; reply words 2-5: AppletPos, requested AppID, Home Menu AppID,
      // current AppID. The game sends 0xFF, POS_NONE as a byte (NS and APT Services,
      // "AppletPos": -1), from 0x002D34C8 between PrepareToJumpToHomeMenu and JumpToHomeMenu,
      // and of the reply reads only the Home Menu AppID (0x002D3520), 0x101 on the same page's
      // AppIDs. ASSUMPTION: the other words, which no page settles for POS_NONE and the game
      // does not read there, are POS_APP and the application's own AppID 0x300 (the one applet
      // that runs); flips if the game is seen to read them, or a page gives them.
      if (cmd[1] != 0xFF) hle_stop("GetAppletManInfo AppletPos 0x%08x", unsigned(cmd[1]));
      cmd[0] = ipc_header(5, 5, 0);
      cmd[1] = 0;               // result
      cmd[2] = 0;               // AppletPos: POS_APP
      cmd[3] = 0x300;           // requested AppID
      cmd[4] = kHomeMenu;       // Home Menu AppID
      cmd[5] = 0x300;           // current AppID: Application
      return;
    case 0x002B0000:  // PrepareToJumpToHomeMenu (docs/reference/APT_PrepareToJumpToHomeMenu - 3dbrew.html)
      // No request words; the reply is the result. "Applets returning to home-menu first use
      // commands APT:PrepareToJumpToHomeMenu and APT:JumpToHomeMenu" (NS and APT Services).
      if (g_home_prepared) hle_stop("PrepareToJumpToHomeMenu a second time");
      g_home_prepared = true;
      cmd[0] = ipc_header(0x2B, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x000C0104: {  // SendParameter (docs/reference/APT_SendParameter - 3dbrew.html)
      // Words 1-4 source AppID, destination AppID, command, parameter size ("max is 0x1000");
      // 5 the descriptor 0x0 and 6 a handle; 7 (size << 14) | 2 and 8 the parameter. "This
      // sets the parameter data state" for the destination. After a HOME notification the game
      // sends, before JumpToHomeMenu, 0x20 bytes from the application (0x300) to the Home Menu
      // (0x101) with command 0x10, COMMAND_REQUEST_FOR_SYS_APPLET, and no handle (NS and APT
      // Services, AppIDs and Command). No Home Menu runs here: the parameter is for it alone and
      // nothing reads it. ASSUMPTION: a parameter for the Home Menu never comes back to the
      // application; flips if the application is seen to receive it.
      const uint32_t size = cmd[4];
      if (cmd[1] != 0x300 || cmd[2] != kHomeMenu || cmd[3] != 0x10 || size > 0x1000 ||
          cmd[5] != 0 || cmd[6] != 0 || cmd[7] != ((size << 14) | 2))
        hle_stop("SendParameter from 0x%x to 0x%x command 0x%x size 0x%x handle 0x%08x",
                 unsigned(cmd[1]), unsigned(cmd[2]), unsigned(cmd[3]), unsigned(size),
                 unsigned(cmd[6]));
      if (!guest_range_ok(cmd[8], size))
        hle_stop("SendParameter parameter at 0x%08x: not guest memory", unsigned(cmd[8]));
      // The game then waits for the Home Menu's parameter: sender 0x101 and command 3,
      // COMMAND_RESPONSE; other parameters it takes and waits again (0x0048A0C4-0x0048A198,
      // called from 0x002CE70C). A parameter comes with the resume event: ReceiveParameter "is
      // called when the second APT:Initialize event is triggered" (its page). The Home Menu is
      // played here, at once. ASSUMPTION: the Home Menu answers COMMAND_REQUEST_FOR_SYS_APPLET
      // with COMMAND_RESPONSE, no data and no handle, before anything else; flips if a Home Menu
      // is seen to answer otherwise or the game to read data from it.
      if (g_parameter) hle_stop("SendParameter while the application's parameter is not received");
      g_parameter = true;
      g_parameter_command = 3;  // COMMAND_RESPONSE
      threads_signal(g_resume);
      cmd[0] = ipc_header(0xC, 1, 0);
      cmd[1] = 0;               // result
      return;
    }
    case 0x002C0044:  // JumpToHomeMenu (docs/reference/APT_JumpToHomeMenu - 3dbrew.html)
      // Words 1 the parameter size, 2 the descriptor 0x0, 3 a handle, 4 (size << 14) | 2, 5 the
      // parameters; the reply is the result. "Applets returning to home-menu first use commands
      // APT:PrepareToJumpToHomeMenu and APT:JumpToHomeMenu" (NS and APT Services). The game sends
      // no parameters and no handle (size 0, buffer 0; wrapper 0x00485C48 from 0x002D3644), after
      // PrepareToJumpToHomeMenu, with the DSP asleep and the GPU rights released, and then waits
      // for its wake-up: sub_0030D69C receives parameters until one has command 1, 10-15 or 17
      // (0x0030D7E0-0x0030D804) and maps each to its own resume path (0x0030D894-0x0030D908).
      // The Home Menu shows and returns at once here (ROADMAP D30, item 74): its answer is the
      // parameter the game waits for, with the resume event, as SendParameter's answer is.
      // ASSUMPTION: a Home Menu that the user leaves at once wakes the application with
      // COMMAND_WAKEUP_BY_PAUSE (11), sender 0x101, no data and no handle; flips if a Home Menu
      // is seen to wake an application from HOME with another command (the game also takes 10,
      // WAKEUP_BY_EXIT, and 12-15, 17).
      if (!g_home_prepared) hle_stop("JumpToHomeMenu without PrepareToJumpToHomeMenu");
      if (cmd[1] != 0 || cmd[2] != 0 || cmd[3] != 0 || cmd[4] != 2)
        hle_stop("JumpToHomeMenu size 0x%x handle 0x%08x descriptor 0x%08x", unsigned(cmd[1]),
                 unsigned(cmd[3]), unsigned(cmd[4]));
      if (g_parameter) hle_stop("JumpToHomeMenu while the application's parameter is not received");
      g_home_prepared = false;
      g_parameter = true;
      g_parameter_command = 11;   // COMMAND_WAKEUP_BY_PAUSE
      fprintf(stderr, "guest: APT JumpToHomeMenu: the Home Menu wakes the application at once "
                      "(WAKEUP_BY_PAUSE)\n");
      threads_signal(g_resume);
      cmd[0] = ipc_header(0x2C, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00400042:  // SendCaptureBufferInfo (docs/reference/APT_SendCaptureBufferInfo - 3dbrew.html)
      // Word 1 the size, 2 (size << 14) | 2, 3 the CaptureBufferInfo. "The input size is clamped
      // to 0x20-bytes by NS. The input buffer with the clamped size is then copied to a NS state
      // buffer." The game sends 0x20 bytes after a HOME notification, before JumpToHomeMenu.
      // Only ReceiveCaptureBufferInfo reads that buffer back, and only the Home Menu would send
      // it, which is absent here: nothing is kept. Other sizes are not sent and stop.
      if (cmd[1] != 0x20 || cmd[2] != ((0x20u << 14) | 2))
        hle_stop("SendCaptureBufferInfo size 0x%x descriptor 0x%08x", unsigned(cmd[1]),
                 unsigned(cmd[2]));
      if (!guest_range_ok(cmd[3], 0x20))
        hle_stop("SendCaptureBufferInfo buffer at 0x%08x: not guest memory", unsigned(cmd[3]));
      cmd[0] = ipc_header(0x40, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x00430040:  // NotifyToWait (docs/reference/APT_NotifyToWait - 3dbrew.html)
      // Word 1 is an AppID (the game sends 0x300). "This function is a stub in the NS module.
      // It does nothing and always returns 0."
      cmd[0] = ipc_header(0x43, 1, 0);
      cmd[1] = 0;               // result
      return;
    case 0x000D0080:    // ReceiveParameter (docs/reference/APT_ReceiveParameter - 3dbrew.html)
    case 0x000E0080: {  // GlanceParameter (docs/reference/APT_GlanceParameter - 3dbrew.html)
      // Word 1 the AppID, word 2 the parameter size the caller takes ("max is 0x1000"), and at
      // +0x100 the static buffer descriptor (size << 14) | 2 and its address. The game sends
      // 0x300, 0x1000 and an unaligned address (ReceiveParameter: site 0x00493EDC; round 132,
      // GlanceParameter from its APT thread after the Home Menu's answer: wrapper 0x0044B1B8).
      // GlanceParameter "is exactly the same as APT:ReceiveParameter (except for the word value
      // prior to the output handle), except this will not clear the flag (except when
      // responseword[3] == 8 || responseword[3] == 9)".
      const bool glance = cmd[0] == 0x000E0080;
      const char* name = glance ? "GlanceParameter" : "ReceiveParameter";
      const uint32_t* buffer = cmd + 0x100 / 4;
      if (cmd[1] != 0x300) hle_stop("%s AppID 0x%08x", name, unsigned(cmd[1]));
      if (cmd[2] > 0x1000 || buffer[0] != ((cmd[2] << 14) | 2))
        hle_stop("%s size 0x%08x descriptor 0x%08x", name, unsigned(cmd[2]), unsigned(buffer[0]));
      // Without a parameter the command "will return an error"; which one, the page does not say.
      if (!g_parameter) hle_stop("%s with no parameter", name);
      // "NS will clear a flag in the NS state"; Glance does not (no command 8 or 9 here).
      if (!glance) g_parameter = false;
      if (!glance && g_parameter_command == 11) g_home_away = false;   // back from the Home Menu
      cmd[0] = glance ? 0x000E0104 : 0x000D0104;   // as on the pages
      cmd[1] = 0;               // result
      cmd[2] = 0x101;           // sender AppID: Home Menu (NS and APT Services, AppIDs; A50)
      cmd[3] = g_parameter_command;   // NS and APT Services, Command; A50, round 132
      cmd[4] = 0;               // actual parameter size: no data, so nothing is copied
      cmd[5] = glance ? 0 : 0x10;   // the word before the handle: 0x0 (Glance), move (Receive)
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
      // Round 132: utility 6 TryLockTransition with the 4-byte transition 1, after a HOME
      // notification (0x00466568, wrapper 0x0047E118, which reads the output byte as a bool).
      const uint32_t utility = cmd[1], in_size = cmd[2], out_size = cmd[3];
      uint32_t value = 0;
      if (!((utility == 7 && in_size == 4) || (utility == 6 && in_size == 4) ||
            (utility == 4 && in_size == 1)) || out_size != 1 ||
          cmd[4] != ((in_size << 14) | 0x402) || out[0] != ((out_size << 14) | 2))
        hle_stop("AppletUtility %u input 0x%x output 0x%x", unsigned(utility), unsigned(in_size),
                 unsigned(out_size));
      if (!guest_range_ok(cmd[5], in_size))
        hle_stop("AppletUtility input at 0x%08x: not guest memory", unsigned(cmd[5]));
      memcpy(&value, reinterpret_cast<const void*>(cmd[5]), in_size);   // may be unaligned
      // Round 135: on its wake-up from the Home Menu the game unlocks transition 1, the one it
      // locked with TryLockTransition at HOME (UnlockTransition through 0x002D3470 from
      // 0x0030D9E8), after the start-up's 0x14 again (from 0x0030D98C). As TryLockTransition
      // keeps nothing about the lock, the unlock has nothing to undo.
      const bool unlock_one = utility == 7 && value == 1;
      if (value != (utility == 7 ? 0x14u : utility == 6 ? 1u : 0u) && !unlock_one)
        hle_stop("AppletUtility %u value 0x%08x", unsigned(utility), unsigned(value));
      if (utility == 6) {
        // "bool TryLockTransition(u32 transition)": the bool is the one output byte. The page
        // gives no model of transition locks; here no other applet exists to hold one.
        // ASSUMPTION: TryLockTransition of transition 1 succeeds (true) for the application
        // and nothing about the lock is kept; flips if the system is seen to answer false, or
        // the game is seen to rely on the lock staying held.
        if (!guest_range_ok(out[1], 1))
          hle_stop("AppletUtility output at 0x%08x: not guest memory", unsigned(out[1]));
        *reinterpret_cast<uint8_t*>(out[1]) = 1;
      }
      // 4 and 7 are void on the page, so nothing is written to their output. The reply is the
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
