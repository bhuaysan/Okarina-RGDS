// The in-game menu (docs/architecture/08-boundary-and-app.md, "The menu"): what the player sees
// when the menu key - on the RG DS Plus the joypad's BTN_MODE, the key with Anbernic's mark - is
// pressed in play. The game stands still behind it (app.cpp menu_hold: no frame is read, the
// guest waits on the full frame queue as in a pause); the top screen keeps its last picture,
// dimmed, under a status line, and the bottom screen shows the list.
//
// This file is the menu without the run: its state, what a key or a finger does to it, its settings and
// their file, and its picture as pixels. Pure and single-threaded (the render thread's), so the
// host test goes through it key by key (tests/app/t_menu.cpp). What an entry does to the run -
// a savestate, a screenshot, the end - is app.cpp's, told by the Action a key returns.
#ifndef APP_JNI_MENU_H
#define APP_JNI_MENU_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../runtime/shared/boundary.h"
#include "../linux/text.h"
#include "input.h"
#include "state_picture.h"

namespace menu {

enum Key : int { kKeyUp, kKeyDown, kKeyLeft, kKeyRight, kKeyAccept, kKeyBack, kKeyToggle, kKeys };
// What the finger on the bottom screen did (touch()), numbered after the keys: one queue has both.
enum Finger : int { kFingerDown = kKeys, kFingerMove, kFingerUp, kFingerCancel };
// What the run does after a key: nothing, draw the menu again, close it, save or load the
// state of State::slot (the menu closes: the guest must run to answer), write a screenshot,
// end the run, or take State::set as it now is.
enum Action : int { kNone, kRedraw, kClose, kSave, kLoad, kShot, kQuit, kSetting };
enum Item : int {
  kResume, kSaveState, kLoadState, kFps60, kRender, kCounter, kControls, kLanguage,
  kScreenshot, kInfo, kQuitGame, kItems
};

// The controls' page (State::page 2), its own list.
enum Control : int { kL2, kR2, kPadLeft, kPadRight, kDeadZone, kControlsBack, kControlItems };

constexpr int kSlots = 4;  // savestates <states>/slot1 .. slot4; the chords keep <states>/quick

// The sizes the top screen can be rendered at, by okarina-linux's options (cli.h): the default
// (800x480 and 640x480, scaled onto the panels), the size the maintainer played on 2026-12-14
// (--native 1 --render 1024x576:640x480) and the panels' own (--native 1). They are the RG DS
// Plus's: its panels are 1024x768. A choice takes effect at the next start (the render targets
// are made once a run).
struct Render {
  const char* name;
  int native;     // cli::Options::native
  int render[4];  // cli::Options::render
  bool costs;     // it can show fewer pictures a second (docs/architecture/09-performance.md,
                  // "A higher resolution on the RG DS Plus"): hint() says so
};
constexpr int kRenders = 3;
constexpr Render kRenderList[kRenders] = {
    {"800x480", -1, {0, 0, 0, 0}, false},
    {"1024x576", 1, {1024, 576, 640, 480}, true},
    {"1024x768", 1, {0, 0, 0, 0}, true},
};

// Standalone Android uses the same row for resolution and top-screen shape.
// The RG DDS has a 5:3 panel, so only the resolution changes there.
struct AndroidView {
  const char* name;
  int resolution;
  bool full;
};
constexpr AndroidView kAndroidViews[] = {
    {"2x 4:3", 2, true}, {"Panel 4:3", 1, true}, {"1x 4:3", 0, true},
    {"2x 5:3", 2, false}, {"Panel 5:3", 1, false}, {"1x 5:3", 0, false}};
constexpr int kAndroidViewsCount = sizeof kAndroidViews / sizeof *kAndroidViews;
inline int android_view(int index, bool dds) {
  if (index < 0 || index >= kAndroidViewsCount) index = 0;
  return dds ? 3 + index % 3 : index;
}

// The game's language: cfg:u's language byte (runtime/guest/title.cpp: 1 EN, 2 FR, 3 DE, 4 IT,
// 5 ES), 0 Auto - what the platform passes (Android: the builder's choice, else the device's
// language; okarina-linux: none, the game's default, English). The game asks once, at its start,
// so a choice applies at the next start. Which languages each region's game offers is
// title.cpp's table again (tests/app/t_menu.cpp compares the two): USA EN FR ES, EUR EN FR DE
// IT ES, JPN only Japanese.
constexpr int kLanguageMax = 5;
inline const char* language_name(int v) {
  static const char* const names[kLanguageMax + 1] = {"Auto",   "English", "French",
                                                      "German", "Italian", "Spanish"};
  return v >= 0 && v <= kLanguageMax ? names[v] : "";
}
// The code the guest's --language takes for byte v (1..5); "" for Auto or anything else.
inline const char* language_code(int v) {
  static const char* const codes[kLanguageMax + 1] = {"", "en", "fr", "de", "it", "es"};
  return v >= 0 && v <= kLanguageMax ? codes[v] : "";
}
// The languages the game of cfg region `region` (0 JPN, 1 USA, 2 EUR) offers, in the order the
// menu steps through them; 0 for JPN or a region not known.
inline int languages(int region, const int** list) {
  static const int kUsa[] = {1, 2, 5}, kEur[] = {1, 2, 3, 4, 5};
  *list = region == 1 ? kUsa : region == 2 ? kEur : nullptr;
  return region == 1 ? 3 : region == 2 ? 5 : 0;
}
// The byte the game of `region` answers for the code `code` (the guest's --language): the
// region's own for a language it offers, else 1 English (title.cpp's language_default).
inline int language_of(int region, const char* code) {
  const int* list;
  const int n = languages(region, &list);
  for (int i = 0; i < n && code != nullptr; ++i)
    if (strcmp(language_code(list[i]), code) == 0) return list[i];
  return 1;
}
// The cfg region of the guest's title line ("guest: title <US|EUR|JPN> language <n>", the text
// after "guest: title "); -1 for anything else.
inline int region_of_title(const char* line) {
  return strncmp(line, "US ", 3) == 0 ? 1 : strncmp(line, "EUR ", 4) == 0 ? 2
         : strncmp(line, "JPN ", 4) == 0 ? 0 : -1;
}

// The settings the menu keeps from one start to the next, in <files>/settings.txt.
struct Settings {
  int view = -1;       // standalone Android only, index into kAndroidViews
  int render = 0;      // index into kRenderList
  int counter = 0;     // the counter of new pictures a second shown
  int dead_zone = 10;  // the stick's dead zone in percent of its range (input.h): 0..30 by 5
  int language = 0;    // the game's language at the next start (language_name): 0 Auto, 1..5
  int fps60 = -1;      // the pictures in between (app.cpp interp_default): 1 on, 0 off, -1 not
                       // chosen, the device's default; switched at once, while the game runs
  int trigger[2] = {kTriggerSlot1, kTriggerSlot2};  // what L2 and R2 do (input.h Trigger)
  int boots[2] = {boundary::kBootsIron, boundary::kBootsHover};  // the d-pad's left and right
                       // (boundary.h app_boots): the boots it puts on and takes off, 0 none
};
constexpr int kDeadZoneMax = 30, kDeadZoneStep = 5;
constexpr int kBootsChoices = 3;  // none, iron, hover

// "name=value" lines; an unknown name or a value out of range leaves the default. A file of
// before 2026-12-14 may hold "smooth=": the menu's smoothing, taken out that day (the smoothed
// upscale cost the GPU time the fight against Ganondorf did not have, docs/architecture/
// 07-audio.md); the name is unknown now. okarina-linux --smooth 1 still draws it.
inline void parse(const char* text, Settings* s) {
  *s = Settings();
  for (const char* p = text; p != nullptr && *p != '\0';) {
    char name[16];
    int v = 0;
    if (sscanf(p, "%15[a-z_]=%d", name, &v) == 2) {
      if (strcmp(name, "render") == 0 && v >= 0 && v < kRenders) s->render = v;
      else if (strcmp(name, "view") == 0 && v >= 0 && v < kAndroidViewsCount) s->view = v;
      else if (strcmp(name, "counter") == 0 && (v == 0 || v == 1)) s->counter = v;
      else if (strcmp(name, "dead_zone") == 0 && v >= 0 && v <= kDeadZoneMax && v % kDeadZoneStep == 0)
        s->dead_zone = v;
      else if (strcmp(name, "language") == 0 && v >= 0 && v <= kLanguageMax) s->language = v;
      else if (strcmp(name, "l_two") == 0 && v >= 0 && v < kTriggers) s->trigger[0] = v;
      else if (strcmp(name, "r_two") == 0 && v >= 0 && v < kTriggers) s->trigger[1] = v;
      else if (strcmp(name, "pad_left") == 0 && v >= 0 && v < kBootsChoices) s->boots[0] = v;
      else if (strcmp(name, "pad_right") == 0 && v >= 0 && v < kBootsChoices) s->boots[1] = v;
      else if (strcmp(name, "fps") == 0 && (v == 30 || v == 60)) s->fps60 = v == 60 ? 1 : 0;
    }
    p = strchr(p, '\n');
    if (p != nullptr) ++p;
  }
}
inline void format(const Settings& s, char* out, size_t size) {
  const int n = snprintf(out, size, "render=%d\ncounter=%d\ndead_zone=%d\nlanguage=%d\nl_two=%d\nr_two=%d\n"
                         "pad_left=%d\npad_right=%d\n", s.render, s.counter, s.dead_zone, s.language,
                         s.trigger[0], s.trigger[1], s.boots[0], s.boots[1]);
  if (n <= 0 || size_t(n) >= size) return;
  if (s.view >= 0) snprintf(out + n, size - size_t(n), "view=%d\n", s.view);
  if (s.fps60 >= 0) {
    const size_t used = strlen(out);
    snprintf(out + used, size - used, "fps=%d\n", s.fps60 == 1 ? 60 : 30);
  }
}
// False when the file is not there or cannot be read; *s is then the defaults.
inline bool load(const char* path, Settings* s) {
  *s = Settings();
  FILE* f = fopen(path, "r");
  if (f == nullptr) return false;
  char text[512];
  const size_t n = fread(text, 1, sizeof text - 1, f);
  fclose(f);
  text[n] = '\0';
  parse(text, s);
  return true;
}
// Written beside and renamed into place, so a cut write leaves the old file.
inline bool save(const char* path, const Settings& s) {
  char tmp[1300], text[160];
  if (size_t(snprintf(tmp, sizeof tmp, "%s.tmp", path)) >= sizeof tmp) return false;
  format(s, text, sizeof text);
  FILE* f = fopen(tmp, "w");
  if (f == nullptr) return false;
  const bool ok = fputs(text, f) >= 0;
  return (fclose(f) == 0) && ok && rename(tmp, path) == 0;
}

struct State {
  bool open = false;
  int page = 0;  // 0 the list, 1 the info page, 2 the controls
  int sel = kResume;
  int control = kL2;  // the controls' page's choice
  int slot = 1;  // 1..kSlots
  Settings set;
  bool standalone = false, dds = false;
  bool sizes = true;     // the platform takes Settings::render at its start (Android: the APK's own)
  bool confirm = false;  // "Quit game" was chosen once: the next A ends the run
  int region = -1;       // the game's cfg region (languages()); -1 until the guest's title line
  int fps60_default = 0; // Settings::fps60's meaning at -1: the device's (app.cpp interp_default)
  char message[64] = ""; // one line for the player on the top screen ("" none)
  // The finger (touch()): whether one that went down in the menu is still there, where it was last,
  // and the row that was the chosen one before it came and has been since (-1: none).
  bool finger = false;
  int finger_x = 0, finger_y = 0, finger_row = -1;
};

inline void say(State& s, const char* text) { snprintf(s.message, sizeof s.message, "%s", text); }

// Whether the pictures in between are on as the menu now has them.
inline bool fps60_on(const State& s) { return s.set.fps60 >= 0 ? s.set.fps60 == 1 : s.fps60_default == 1; }

inline int step(int v, int by, int lo, int hi) {
  v += by;
  return v < lo ? lo : v > hi ? hi : v;
}

// The next language of the game's region after s.set.language, by d (+1 or -1): Auto, then the
// region's in languages() order, round. False when the region offers no choice.
inline bool step_language(State& s, int d) {
  const int* list;
  const int n = languages(s.region, &list);
  if (n == 0) return false;
  int at = 0;  // 0 Auto, i + 1 list[i]; a value the region does not offer counts as Auto
  for (int i = 0; i < n; ++i)
    if (list[i] == s.set.language) at = i + 1;
  at = (at + n + 1 + d) % (n + 1);
  s.set.language = at == 0 ? 0 : list[at - 1];
  return true;
}

// A key on the controls' page. B and "Back" go to the list.
inline Action key_controls(State& s, Key k) {
  const int d = k == kKeyLeft ? -1 : 1;
  switch (k) {
    case kKeyUp:
      s.control = (s.control + kControlItems - 1) % kControlItems;
      return kRedraw;
    case kKeyDown:
      s.control = (s.control + 1) % kControlItems;
      return kRedraw;
    case kKeyBack:
      s.page = 0;
      return kRedraw;
    case kKeyAccept:
      if (s.control == kControlsBack) {
        s.page = 0;
        return kRedraw;
      }
      if (s.control == kDeadZone) return kNone;
      break;
    case kKeyLeft:
    case kKeyRight: break;
    default: return kNone;
  }
  switch (s.control) {
    case kL2:
    case kR2: {
      int& t = s.set.trigger[s.control - kL2];
      t = (t + kTriggers + d) % kTriggers;
      return kSetting;
    }
    case kPadLeft:
    case kPadRight: {
      int& b = s.set.boots[s.control - kPadLeft];
      b = (b + kBootsChoices + d) % kBootsChoices;
      return kSetting;
    }
    case kDeadZone:
      s.set.dead_zone = step(s.set.dead_zone, d * kDeadZoneStep, 0, kDeadZoneMax);
      return kSetting;
    default: return kNone;
  }
}

inline void cancel_touch(State& s) {
  s.finger = false;
  s.finger_x = s.finger_y = 0;
  s.finger_row = -1;
}

// One key. The menu is open; kKeyToggle and B close it.
inline Action key(State& s, Key k) {
  // A button takes over even if later keys return to the same row, page or slot.
  // A tap dispatches its own key only after the finger is up.
  cancel_touch(s);
  if (k == kKeyToggle) return kClose;
  if (s.page == 1) {
    if (k == kKeyAccept || k == kKeyBack) {
      s.page = 0;
      return kRedraw;
    }
    return kNone;
  }
  if (s.page == 2) return key_controls(s, k);
  const bool was_confirm = s.confirm;
  s.confirm = false;
  if (k != kKeyAccept || s.sel != kQuitGame) s.message[0] = '\0';
  switch (k) {
    case kKeyUp:
      s.sel = (s.sel + kItems - 1) % kItems;
      return kRedraw;
    case kKeyDown:
      s.sel = (s.sel + 1) % kItems;
      return kRedraw;
    case kKeyBack:
      return kClose;
    case kKeyLeft:
    case kKeyRight: {
      const int d = k == kKeyRight ? 1 : -1;
      switch (s.sel) {
        case kSaveState:
        case kLoadState:
          s.slot = (s.slot - 1 + kSlots + d) % kSlots + 1;
          return kRedraw;
        case kRender:
          if (s.standalone) {
            s.set.view = android_view((s.set.view + kAndroidViewsCount + d) % kAndroidViewsCount, s.dds);
            return kSetting;
          }
          if (!s.sizes) return kNone;
          s.set.render = (s.set.render + kRenders + d) % kRenders;
          return kSetting;
        case kCounter:
          s.set.counter ^= 1;
          return kSetting;
        case kFps60:
          s.set.fps60 = fps60_on(s) ? 0 : 1;
          return kSetting;
        case kLanguage:
          return step_language(s, d) ? kSetting : kNone;
        default:
          return was_confirm ? kRedraw : kNone;
      }
    }
    case kKeyAccept:
      switch (s.sel) {
        case kResume: return kClose;
        case kSaveState: return kSave;
        case kLoadState: return kLoad;
        case kCounter:
          s.set.counter ^= 1;
          return kSetting;
        case kFps60:
          s.set.fps60 = fps60_on(s) ? 0 : 1;
          return kSetting;
        case kLanguage: return step_language(s, 1) ? kSetting : kNone;
        case kScreenshot: return kShot;
        case kControls:
          s.page = 2;
          return kRedraw;
        case kInfo:
          s.page = 1;
          return kRedraw;
        case kQuitGame:
          if (was_confirm) return kQuit;
          s.confirm = true;
          say(s, "A or a tap again quits. Save first.");
          return kRedraw;
        default: return kNone;
      }
    default:
      return kNone;
  }
}

// What the run tells the menu's picture.
constexpr int kInfoLines = 10, kInfoCols = 48;
struct View {
  char clock[8] = "";            // "12:41"; "" when the time is not known
  int battery = -1;              // percent; -1: none
  char slot[kSlots][20] = {};    // when each slot was saved ("12-14 12:31"); "" empty
  int render_now = 0;            // the kRenderList entry this run renders at; -1: none of them
  int language_now = 0;          // Settings::language as this run started with it
  int language_auto = 1;         // the language Auto gives this run (language_of the platform's)
  int fps60 = 0;                 // the guest's word on the pictures in between (boundary.h
                                 // guest_interp): 0 not told yet, 1 available, 2 not available
  int boots = 0;                 // the guest's word on the d-pad's boots (boundary.h guest_boots)
  char info[kInfoLines][kInfoCols] = {};
  const state_picture::Picture* picture = nullptr;  // the chosen slot's; nullptr: it has none
};

// --- The picture: RGBA8 pixels, row 0 the top, each pixel R, G, B, A in memory order. --------
constexpr uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 255) {
  return r | g << 8 | b << 16 | a << 24;
}
constexpr uint32_t kText = rgba(240, 240, 235), kValue = rgba(170, 180, 195),
                   kDim = rgba(0, 0, 0, 130), kBar = rgba(10, 12, 18, 225),
                   kPanel = rgba(14, 17, 26, 240), kLine = rgba(60, 66, 80, 255),
                   kChosen = rgba(40, 92, 170, 255), kDanger = rgba(235, 110, 100),
                   kHint = rgba(140, 148, 160);

struct Canvas {
  uint32_t* px;
  int w, h;
};
inline void fill(const Canvas& c, int x, int y, int w, int h, uint32_t colour) {
  for (int j = y < 0 ? 0 : y; j < y + h && j < c.h; ++j)
    for (int i = x < 0 ? 0 : x; i < x + w && i < c.w; ++i) c.px[j * c.w + i] = colour;
}
// `s` at (x, y), its glyphs' top left, each font pixel a scale x scale square.
inline void print(const Canvas& c, int x, int y, int scale, const char* s, uint32_t colour) {
  for (; *s != '\0'; ++s, x += text::kCellW * scale) {
    const uint8_t* g = text::glyph(static_cast<unsigned char>(*s));
    for (int r = 0; r < text::kGlyphH; ++r)
      for (int b = 0; b < text::kGlyphW; ++b)
        if ((g[r] >> (text::kGlyphW - 1 - b) & 1) != 0)
          fill(c, x + b * scale, y + r * scale, scale, scale, colour);
  }
}
inline int width(const char* s, int scale) { return int(strlen(s)) * text::kCellW * scale; }

// The glyph scale and the row height of a canvas: 2 and 28 pixels on the RG DS Plus's 512x384
// (half a 1024x768 panel: 40 characters a line between the margins), 1 and 14 on a 320x240 canvas.
// The top screen's canvas under the menu is the whole panel (app.cpp), for the slot's picture: there
// the scale is twice that of the half one, so the text has the same size on the panel.
inline int scale_of(const Canvas& c) { return c.h >= 768 ? 4 : c.h >= 384 ? 2 : 1; }
inline int row_of(const Canvas& c) { return 14 * scale_of(c); }

// The rows of the list (page 0) or the controls (page 2) on the bottom canvas: they share the
// height above the hint's line, so that a finger finds them, each at most an eighth of the canvas.
// The list's 11 rows are 32 pixels of 384 on the RG DS Plus (64 of the panel's 768), 20 of 240 on
// the RG DS and 31 of 360 on the RG DDS.
inline int rows(const State& s) { return s.page == 2 ? int(kControlItems) : int(kItems); }
inline int list_row(const State& s, const Canvas& c) {
  const int h = (c.h - row_of(c)) / rows(s);
  return h < c.h / 8 ? h : c.h / 8;
}

inline const char* label(int item) {
  static const char* const names[kItems] = {
      "Resume", "Save state", "Load state", "Pictures a second", "Top screen size", "Frame counter",
      "Controls", "Game language", "Screenshot", "Info", "Quit game"};
  return item >= 0 && item < kItems ? names[item] : "";
}
inline void value(const State& s, const View& v, int item, char* out, size_t size) {
  out[0] = '\0';
  switch (item) {
    case kSaveState:
    case kLoadState: {
      const char* at = v.slot[s.slot - 1];
      snprintf(out, size, "< Slot %d: %s >", s.slot, at[0] != '\0' ? at : "empty");
      break;
    }
    case kRender:
      if (s.standalone) snprintf(out, size, "< %s >", kAndroidViews[s.set.view].name);
      else if (!s.sizes) snprintf(out, size, "not available");
      else snprintf(out, size, "< %s >", kRenderList[s.set.render].name);
      break;
    case kCounter: snprintf(out, size, "< %s >", s.set.counter ? "on" : "off"); break;
    case kFps60:
      if (v.fps60 == 2) snprintf(out, size, "30");
      else snprintf(out, size, "< %s >", fps60_on(s) ? "60" : "30");
      break;
    case kControls: snprintf(out, size, "..."); break;
    case kLanguage: {
      const int* list;
      if (s.region < 0) snprintf(out, size, "not known yet");
      else if (languages(s.region, &list) == 0) snprintf(out, size, "Japanese");
      else if (s.set.language == 0) snprintf(out, size, "< Auto: %s >", language_name(v.language_auto));
      else snprintf(out, size, "< %s >", language_name(s.set.language));
      break;
    }
    default: break;
  }
}
inline const char* control_label(int item) {
  static const char* const names[kControlItems] = {"L2",          "R2",   "D-pad left",
                                                   "D-pad right", "Stick dead zone", "Back"};
  return item >= 0 && item < kControlItems ? names[item] : "";
}
inline void control_value(const State& s, const View& v, int item, char* out, size_t size) {
  static const char* const triggers[kTriggers] = {"off", "Item slot I", "Item slot II", "Ocarina", "View"};
  static const char* const boots[kBootsChoices] = {"off", "Iron Boots", "Hover Boots"};
  out[0] = '\0';
  switch (item) {
    case kL2:
    case kR2: snprintf(out, size, "< %s >", triggers[s.set.trigger[item - kL2]]); break;
    case kPadLeft:
    case kPadRight:
      if (v.boots == int(boundary::kBootsUnavailable)) snprintf(out, size, "not available");
      else snprintf(out, size, "< %s >", boots[s.set.boots[item - kPadLeft]]);
      break;
    case kDeadZone: snprintf(out, size, "< %d %% >", s.set.dead_zone); break;
    default: break;
  }
}
inline const char* hint(const State& s, const View& v) {
  if (s.page == 1) return "A or B: back";
  if (s.page == 2) {
    if (s.control != kPadLeft && s.control != kPadRight) return "Left/Right: choose   B: back";
    return v.boots == int(boundary::kBootsUnavailable) ? "Not in this game version."
                                                       : "Press: on. Press again: off.";
  }
  switch (s.sel) {
    case kLoadState: return "A or a second tap: load this slot";
    case kSaveState: return "A or a second tap: save in this slot";
    case kRender:
      if (s.standalone) return "Applies at the next start.";
      if (!s.sizes) return "Set in this build's own settings.";
      if (s.set.render != v.render_now)
        return kRenderList[s.set.render].costs ? "At the next start. Can cost speed."
                                               : "Applies at the next start.";
      return kRenderList[s.set.render].costs ? "This size can cost speed."
                                             : "Larger sizes can cost speed.";
    case kLanguage: {
      const int* list;
      if (s.region < 0) return "Known once the game has started.";
      if (languages(s.region, &list) == 0) return "This version is always in Japanese.";
      return s.set.language != v.language_now ? "Applies at the next start."
                                              : "The language of the game's text.";
    }
    case kFps60:
      if (v.fps60 == 2) return "This game version has 30 only.";
      return fps60_on(s) ? "60: a picture between the game's steps." : "30: the game's own pictures.";
    case kScreenshot: return "A: both screens into one picture";
    default: return "D-pad: choose   A: select   B: back";
  }
}

// The chosen slot on the top screen: its picture (state_picture.h) in the middle, 2/5 of the screen
// wide, and under it which slot it is and when it was saved. A slot without one - empty, or saved
// before 2026-12-19 - says so in the picture's place.
inline void paint_slot(const State& s, const View& v, const Canvas& c) {
  const int k = scale_of(c), row = row_of(c), up = (row - text::kGlyphH * k) / 2 + k;
  const state_picture::Picture* p = v.picture;
  const bool has = p != nullptr && !p->empty();
  int w = c.w * 2 / 5, h = has ? int(long(w) * p->h / p->w) : w * 3 / 5;
  if (h > c.h / 2) w = int(long(w) * (c.h / 2) / h), h = c.h / 2;
  const int x = (c.w - w) / 2, y = (c.h - h) / 2;
  fill(c, x - k, y - k, w + 2 * k, h + 2 * k, kValue);
  const char* at = v.slot[s.slot - 1];
  if (has) {
    state_picture::scale(
        p->w, p->h, w, h,
        [p](int i, int j) { return &p->rgb[(size_t(j) * size_t(p->w) + size_t(i)) * 3]; },
        [&](int i, int j, uint8_t r, uint8_t g, uint8_t b) { c.px[(y + j) * c.w + x + i] = rgba(r, g, b); });
  } else {
    const char* none = at[0] != '\0' ? "No picture" : "Empty";
    fill(c, x, y, w, h, kPanel);
    print(c, x + (w - width(none, k)) / 2, y + (h - text::kGlyphH * k) / 2, k, none, kHint);
  }
  char line[40];
  snprintf(line, sizeof line, at[0] != '\0' ? "Slot %d: %s" : "Slot %d", s.slot, at);
  const int lw = width(line, k), bar = lw + 8 * k > w + 2 * k ? lw + 8 * k : w + 2 * k;
  fill(c, (c.w - bar) / 2, y + h + k, bar, row, kBar);
  print(c, (c.w - lw) / 2, y + h + k + up, k, line, kText);
}

// The top screen's overlay: the picture under it dimmed, the status line, the message.
inline void paint_top(const State& s, const View& v, const Canvas& c) {
  const int k = scale_of(c), row = row_of(c), pad = 4 * k;
  fill(c, 0, 0, c.w, c.h, kDim);
  fill(c, 0, 0, c.w, row, kBar);
  print(c, pad, (row - text::kGlyphH * k) / 2 + k, k, "Paused", kText);
  char right[48] = "";
  if (v.battery >= 0 && v.clock[0] != '\0') snprintf(right, sizeof right, "%s   Battery %d %%", v.clock, v.battery);
  else if (v.battery >= 0) snprintf(right, sizeof right, "Battery %d %%", v.battery);
  else snprintf(right, sizeof right, "%s", v.clock);
  print(c, c.w - pad - width(right, k), (row - text::kGlyphH * k) / 2 + k, k, right, kValue);
  if (s.message[0] != '\0') {
    fill(c, 0, c.h - row, c.w, row, kBar);
    print(c, pad, c.h - row + (row - text::kGlyphH * k) / 2 + k, k, s.message, kText);
  }
  if (s.page == 0 && (s.sel == kSaveState || s.sel == kLoadState)) paint_slot(s, v, c);
}
// The bottom screen: the list, the controls or the info page.
inline void paint_bottom(const State& s, const View& v, const Canvas& c) {
  const int k = scale_of(c), row = row_of(c), pad = 6 * k, up = (row - text::kGlyphH * k) / 2 + k;
  fill(c, 0, 0, c.w, c.h, kPanel);
  if (s.page == 1) {
    for (int i = 0; i < kInfoLines; ++i) print(c, pad, 2 * k + i * row + up, k, v.info[i], kText);
  } else {
    const bool controls = s.page == 2;
    const int sel = controls ? s.control : s.sel, high = list_row(s, c);
    const int mid = (high - text::kGlyphH * k) / 2 + k;
    for (int i = 0; i < rows(s); ++i) {
      const int y = i * high;
      if (i == sel) fill(c, 0, y, c.w, high, kChosen);
      else if (i > 0) fill(c, pad, y, c.w - 2 * pad, 1, kLine);
      print(c, pad, y + mid, k, controls ? control_label(i) : label(i),
            !controls && i == kQuitGame && i != sel ? kDanger : kText);
      char val[48];
      if (controls) control_value(s, v, i, val, sizeof val);
      else value(s, v, i, val, sizeof val);
      print(c, c.w - pad - width(val, k), y + mid, k, val, i == sel ? kText : kValue);
    }
  }
  fill(c, 0, c.h - row, c.w, 1, kLine);
  print(c, pad, c.h - row + up, k, hint(s, v), kHint);
}
// The finger on the bottom screen, in the pixels of its canvas `c` (only the size is read). The row
// under it becomes the chosen one while it is down, so a finger that landed beside its row can slide
// onto it; lifting it does what the row does: on a value "< ... >" its left half is the left key and
// its right half the right one, anywhere else on the row A. Saving and loading cannot be taken
// back, so there the first tap only chooses the row and shows the slot's picture; a tap on the row
// that is the chosen one already is A. The info page goes back at a tap. A finger whose going down the menu did
// not see does nothing.
inline Action touch(State& s, const View& v, Finger what, int x, int y, const Canvas& c) {
  if (what == kFingerCancel) {
    cancel_touch(s);
    return kNone;
  }
  if (what == kFingerDown) s.finger = true;
  if (!s.finger) return kNone;
  if (what == kFingerUp) s.finger = false;  // it was lifted where it was last
  else s.finger_x = x, s.finger_y = y;
  if (s.page == 1) return what == kFingerUp ? key(s, kKeyAccept) : kNone;
  const bool controls = s.page == 2;
  const int row = s.finger_y < 0 ? -1 : s.finger_y / list_row(s, c);
  const int item = row < rows(s) ? row : -1;
  int& chosen = controls ? s.control : s.sel;
  if (what != kFingerUp) {
    if (what == kFingerDown) s.finger_row = chosen;
    if (item < 0 || item == chosen) return kNone;
    chosen = item, s.finger_row = -1;
    if (!controls) s.confirm = false, s.message[0] = '\0';
    return kRedraw;
  }
  if (item < 0 || item != chosen) return kNone;
  char val[48];
  if (controls) control_value(s, v, item, val, sizeof val);
  else value(s, v, item, val, sizeof val);
  const int k = scale_of(c), w = width(val, k), left = c.w - 6 * k - w;
  if (val[0] == '<' && s.finger_x >= left - 2 * text::kCellW * k)
    return key(s, s.finger_x < left + w / 2 ? kKeyLeft : kKeyRight);
  if (!controls && (item == kSaveState || item == kLoadState) && s.finger_row != item) return kNone;
  return key(s, kKeyAccept);
}

// A line for the player over the running game (a savestate's answer): a bar at the top screen's
// lower edge, the rest of the canvas clear.
inline void paint_toast(const char* line, const Canvas& c) {
  const int k = scale_of(c), row = row_of(c);
  fill(c, 0, 0, c.w, c.h, rgba(0, 0, 0, 0));
  fill(c, 0, c.h - row, c.w, row, kBar);
  print(c, 4 * k, c.h - row + (row - text::kGlyphH * k) / 2 + k, k, line, kText);
}

}  // namespace menu

#endif  // APP_JNI_MENU_H
