// The in-game menu without the run (app/jni/menu.h), key by key, its settings file, its picture,
// and the screenshot's PNG (app/jni/png_store.h) read back. Prints "PASS menu" or each failure.
// Usage: t_menu <scratch dir>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <utility>
#include <vector>

#include "menu.h"
#include "png_store.h"
#include "title.h"

namespace {
int failures = 0;
void expect(bool ok, int line, const char* what) {
  if (ok) return;
  printf("FAIL line %d: %s\n", line, what);
  ++failures;
}
#define EXPECT(c) expect((c), __LINE__, #c)

menu::State opened() {
  menu::State s;
  s.open = true;
  return s;
}
// `n` presses of `k`; the last one's action.
menu::Action press(menu::State& s, menu::Key k, int n = 1) {
  menu::Action a = menu::kNone;
  for (int i = 0; i < n; ++i) a = menu::key(s, k);
  return a;
}
uint32_t be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
int count(const menu::Canvas& c, uint32_t colour) {
  int n = 0;
  for (int i = 0; i < c.w * c.h; ++i) n += c.px[i] == colour ? 1 : 0;
  return n;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  using namespace menu;
  {  // the list: starts at Resume, wraps both ways
    State s = opened();
    EXPECT(s.sel == kResume);
    EXPECT(press(s, kKeyUp) == kRedraw && s.sel == kQuitGame);
    EXPECT(press(s, kKeyDown) == kRedraw && s.sel == kResume);
    EXPECT(press(s, kKeyDown, kItems) == kRedraw && s.sel == kResume);
  }
  {  // closing: Resume's A, B anywhere, the menu key anywhere, also on the info page
    State s = opened();
    EXPECT(press(s, kKeyAccept) == kClose);
    press(s, kKeyDown, 3);
    EXPECT(press(s, kKeyBack) == kClose);
    EXPECT(press(s, kKeyToggle) == kClose);
    s.sel = kInfo;
    EXPECT(press(s, kKeyAccept) == kRedraw && s.page == 1);
    EXPECT(press(s, kKeyDown) == kNone && s.page == 1 && s.sel == kInfo);
    EXPECT(press(s, kKeyToggle) == kClose);
    EXPECT(press(s, kKeyBack) == kRedraw && s.page == 0);
  }
  {  // savestates: the slot is chosen with left and right on either entry, wraps 1..4
    State s = opened();
    s.sel = kSaveState;
    EXPECT(s.slot == 1);
    EXPECT(press(s, kKeyLeft) == kRedraw && s.slot == kSlots);
    EXPECT(press(s, kKeyRight) == kRedraw && s.slot == 1);
    EXPECT(press(s, kKeyRight, 2) == kRedraw && s.slot == 3);
    EXPECT(press(s, kKeyAccept) == kSave && s.slot == 3);
    s.sel = kLoadState;
    EXPECT(press(s, kKeyRight) == kRedraw && s.slot == 4);
    EXPECT(press(s, kKeyAccept) == kLoad && s.slot == 4);
  }
  {  // Standalone Android keeps the view and counter together with the other menu settings.
    State s = opened();
    s.sel = kRender;
    s.standalone = true;
    s.sizes = false;
    s.set.view = android_view(s.set.view, false);
    EXPECT(s.set.view == 0 && kAndroidViews[0].full && kAndroidViews[0].resolution == 2);
    s.set.counter = s.set.fps60 = 1;
    for (int i = 0; i < kAndroidViewsCount; ++i) {
      EXPECT(s.set.view == i);
      EXPECT(kAndroidViews[i].resolution == 2 - i % 3 && kAndroidViews[i].full == (i < 3));
      Settings saved;
      char text[160];
      format(s.set, text, sizeof text);
      parse(text, &saved);
      EXPECT(saved.view == i && saved.fps60 == 1 && saved.counter == 1);
      EXPECT(press(s, kKeyRight) == kSetting);
    }
    EXPECT(s.set.view == 0 && press(s, kKeyLeft) == kSetting && s.set.view == 5);
    s.dds = true;
    EXPECT(press(s, kKeyRight) == kSetting && s.set.view == 3);
    EXPECT(press(s, kKeyLeft) == kSetting && s.set.view == 5);
    EXPECT(android_view(-1, true) == 3 && android_view(99, false) == 0);
  }
  {  // the settings: each change is told as kSetting; the ranges hold
    State s = opened();
    s.sel = kRender;
    EXPECT(press(s, kKeyRight) == kSetting && s.set.render == 1);
    EXPECT(press(s, kKeyRight, 2) == kSetting && s.set.render == 0);
    EXPECT(press(s, kKeyLeft) == kSetting && s.set.render == kRenders - 1);
    EXPECT(press(s, kKeyAccept) == kNone);
    s.sel = kCounter;
    EXPECT(press(s, kKeyRight) == kSetting && s.set.counter == 1);
    EXPECT(press(s, kKeyAccept) == kSetting && s.set.counter == 0);
    EXPECT(press(s, kKeyLeft) == kSetting && s.set.counter == 1);
    s.sizes = false;    // a platform that sets the size elsewhere: nothing moves either
    s.sel = kRender;
    const int render = s.set.render;
    EXPECT(press(s, kKeyRight) == kNone && s.set.render == render);
    s.sizes = true;
    s.sel = kControls;  // its own page
    EXPECT(press(s, kKeyRight) == kNone && press(s, kKeyAccept) == kRedraw && s.page == 2);
    s.control = kDeadZone;
    EXPECT(s.set.dead_zone == 10);
    EXPECT(press(s, kKeyLeft, 5) == kSetting && s.set.dead_zone == 0);
    EXPECT(press(s, kKeyRight, 9) == kSetting && s.set.dead_zone == kDeadZoneMax);
  }
  {  // the controls: L2 and R2 hold a button of the bottom screen, the d-pad puts boots on
    State s = opened();
    View v;
    char val[48];
    s.sel = kControls;
    press(s, kKeyAccept);
    EXPECT(s.set.trigger[0] == kTriggerSlot1 && s.set.trigger[1] == kTriggerSlot2);
    EXPECT(s.set.boots[0] == 1 && s.set.boots[1] == 2);  // iron left, hover right
    EXPECT(press(s, kKeyLeft) == kSetting && s.set.trigger[0] == kTriggerOff);
    EXPECT(press(s, kKeyLeft) == kSetting && s.set.trigger[0] == kTriggerView);
    press(s, kKeyDown);
    EXPECT(s.control == kR2 && press(s, kKeyAccept) == kSetting && s.set.trigger[1] == kTriggerOcarina);
    press(s, kKeyDown);
    EXPECT(press(s, kKeyRight) == kSetting && s.set.boots[0] == 2);
    EXPECT(press(s, kKeyRight) == kSetting && s.set.boots[0] == 0);
    control_value(s, v, kPadLeft, val, sizeof val);
    EXPECT(strcmp(val, "< off >") == 0);
    v.boots = 2;  // the guest has no hook for this title
    control_value(s, v, kPadLeft, val, sizeof val);
    EXPECT(strcmp(val, "not available") == 0 && strstr(hint(s, v), "game version") != nullptr);
    s.control = kL2;
    EXPECT(press(s, kKeyUp) == kRedraw && s.control == kControlsBack);
    EXPECT(press(s, kKeyRight) == kNone && press(s, kKeyAccept) == kRedraw && s.page == 0 && s.sel == kControls);
    press(s, kKeyAccept);
    EXPECT(s.page == 2 && press(s, kKeyBack) == kRedraw && s.page == 0);
    press(s, kKeyAccept);
    EXPECT(press(s, kKeyToggle) == kClose);
    // Kept, and a value out of range or a file of before leaves the default.
    Settings b;
    char text[200];
    format(s.set, text, sizeof text);
    parse(text, &b);
    EXPECT(b.trigger[0] == kTriggerView && b.trigger[1] == kTriggerOcarina && b.boots[0] == 0 && b.boots[1] == 2);
    parse("l_two=9\nr_two=0\npad_left=3\npad_right=1\n", &b);
    EXPECT(b.trigger[0] == kTriggerSlot1 && b.trigger[1] == kTriggerOff && b.boots[0] == 1 && b.boots[1] == 1);
    // The page on the RG DS Plus's canvas: every line fits.
    std::vector<uint32_t> px(512 * 384);
    const Canvas c{px.data(), 512, 384};
    const int cols = (512 - 2 * 6 * 2) / (text::kCellW * 2);
    s.page = 2;
    for (int boots = 0; boots <= 2; ++boots)
      for (int t = 0; t < kTriggers; ++t)
        for (int i = 0; i < kControlItems; ++i) {
          s.control = i, v.boots = boots;
          s.set.trigger[0] = s.set.trigger[1] = t;
          s.set.boots[0] = s.set.boots[1] = t % kBootsChoices;
          control_value(s, v, i, val, sizeof val);
          EXPECT(int(strlen(control_label(i)) + 1 + strlen(val)) <= cols);
          EXPECT(int(strlen(hint(s, v))) <= cols);
        }
    s.control = kR2;
    paint_bottom(s, v, c);
    EXPECT(c.px[(kR2 * list_row(s, c) + 1) * 512] == kChosen);
  }
  {  // Quit game asks once: the second A ends the run, anything else takes the question back
    State s = opened();
    s.sel = kQuitGame;
    EXPECT(press(s, kKeyAccept) == kRedraw && s.confirm && s.message[0] != '\0');
    EXPECT(press(s, kKeyAccept) == kQuit);
    s = opened();
    s.sel = kQuitGame;
    press(s, kKeyAccept);
    EXPECT(press(s, kKeyUp) == kRedraw && !s.confirm && s.message[0] == '\0');
    press(s, kKeyDown);
    EXPECT(press(s, kKeyAccept) == kRedraw && s.confirm);  // asked again, not ended
    EXPECT(press(s, kKeyLeft) == kRedraw && !s.confirm);
    EXPECT(press(s, kKeyAccept) == kRedraw);
  }
  {  // the settings file: written, read back, an unknown name and a value out of range left out
    Settings a;
    a.render = 2, a.counter = 1, a.dead_zone = 25;
    char path[600];
    snprintf(path, sizeof path, "%s/settings.txt", argv[1]);
    EXPECT(save(path, a));
    Settings b;
    EXPECT(load(path, &b));
    EXPECT(b.render == 2 && b.counter == 1 && b.dead_zone == 25);
    EXPECT(b.language == 0);
    a.language = 3;
    EXPECT(save(path, a) && load(path, &b) && b.language == 3);
    // "smooth" was the menu's smoothing until 2026-12-14: an unknown name now, as "foo".
    parse("render=7\nsmooth=1\nfoo=1\ndead_zone=12\ncounter=1\nlanguage=6\n", &b);
    EXPECT(b.render == 0 && b.counter == 1 && b.dead_zone == 10 && b.language == 0);
    char text[200];
    format(b, text, sizeof text);
    EXPECT(strstr(text, "smooth") == nullptr);
    parse("language=5\n", &b);
    EXPECT(b.language == 5);
    snprintf(path, sizeof path, "%s/none.txt", argv[1]);
    EXPECT(!load(path, &b) && b.render == 0 && b.dead_zone == 10);
  }
  {  // pictures a second: the device's default until chosen, switched at once, kept as fps=30/60
    State s = opened();
    s.sel = kFps60;
    EXPECT(!fps60_on(s));                       // the RG DS and the Plus: 30
    s.fps60_default = 1;                        // the RG DDS: 60
    EXPECT(fps60_on(s) && s.set.fps60 == -1);
    EXPECT(press(s, kKeyRight) == kSetting && s.set.fps60 == 0 && !fps60_on(s));
    EXPECT(press(s, kKeyAccept) == kSetting && s.set.fps60 == 1 && fps60_on(s));
    EXPECT(press(s, kKeyLeft) == kSetting && s.set.fps60 == 0);
    Settings b;
    char text[200];
    format(b, text, sizeof text);
    EXPECT(strstr(text, "fps=") == nullptr);    // not chosen: not written
    b.fps60 = 1;
    format(b, text, sizeof text);
    EXPECT(strstr(text, "fps=60\n") != nullptr);
    parse("fps=30\n", &b);
    EXPECT(b.fps60 == 0);
    parse("fps=45\n", &b);
    EXPECT(b.fps60 == -1);
    View v;
    v.fps60 = 2;                                // the guest has no hooks for this title
    char val[48];
    value(s, v, kFps60, val, sizeof val);
    EXPECT(strcmp(val, "30") == 0);
    v.fps60 = 1;
    value(s, v, kFps60, val, sizeof val);
    EXPECT(strcmp(val, "< 30 >") == 0);
  }
  {  // the game's language: offered only once the region is known, Auto then the region's own
    State s = opened();
    s.sel = kLanguage;
    EXPECT(press(s, kKeyRight) == kNone && s.set.language == 0);  // no title line yet
    s.region = 0;                                                  // JPN: always Japanese
    EXPECT(press(s, kKeyRight) == kNone && press(s, kKeyAccept) == kNone && s.set.language == 0);
    s.region = 1;  // USA: Auto, English, French, Spanish, round
    EXPECT(press(s, kKeyRight) == kSetting && s.set.language == 1);
    EXPECT(press(s, kKeyRight) == kSetting && s.set.language == 2);
    EXPECT(press(s, kKeyAccept) == kSetting && s.set.language == 5);
    EXPECT(press(s, kKeyRight) == kSetting && s.set.language == 0);
    EXPECT(press(s, kKeyLeft) == kSetting && s.set.language == 5);
    s.set.language = 3;  // German from another dump counts as Auto on a USA game
    EXPECT(press(s, kKeyRight) == kSetting && s.set.language == 1);
    s.region = 2;  // EUR: all five
    s.set.language = 0;
    EXPECT(press(s, kKeyLeft) == kSetting && s.set.language == 5);
    EXPECT(press(s, kKeyLeft) == kSetting && s.set.language == 4);
    EXPECT(press(s, kKeyLeft) == kSetting && s.set.language == 3);
    // The guest's title line names the region; Auto shows what the platform's code gives.
    EXPECT(region_of_title("US language 1") == 1 && region_of_title("EUR language 3") == 2 &&
           region_of_title("JPN language 0") == 0 && region_of_title("USA") == -1);
    EXPECT(language_of(2, "de") == 3 && language_of(1, "de") == 1 && language_of(2, "") == 1 &&
           language_of(2, nullptr) == 1 && language_of(0, "ja") == 1);
    EXPECT(strcmp(language_code(3), "de") == 0 && language_code(0)[0] == '\0');
    // Each region's list is title.cpp's (runtime/guest/title.cpp), value and code alike.
    for (const char* opt : {"usa", "eur", "jpn"}) {
      const Title* t = title_by_option(opt);
      EXPECT(t != nullptr);
      if (t == nullptr) continue;
      const int* list;
      const int n = languages(t->cfg_region, &list);
      EXPECT(n == int(t->language_count));
      for (int i = 0; i < n && i < int(t->language_count); ++i)
        EXPECT(list[i] == int(t->languages[i].value) &&
               strcmp(language_code(list[i]), t->languages[i].code) == 0);
      EXPECT(t->language_count == 0 || t->language_default == 1);
    }
    // What the entry says.
    View v;
    char val[48];
    s.region = -1;
    value(s, v, kLanguage, val, sizeof val);
    EXPECT(strcmp(val, "not known yet") == 0);
    s.region = 0;
    value(s, v, kLanguage, val, sizeof val);
    EXPECT(strcmp(val, "Japanese") == 0 && strstr(hint(s, v), "Japanese") != nullptr);
    s.region = 2, s.set.language = 0, v.language_auto = 4, v.language_now = 0;
    value(s, v, kLanguage, val, sizeof val);
    EXPECT(strcmp(val, "< Auto: Italian >") == 0 && strstr(hint(s, v), "next start") == nullptr);
    s.set.language = 3;
    value(s, v, kLanguage, val, sizeof val);
    EXPECT(strcmp(val, "< German >") == 0 && strstr(hint(s, v), "next start") != nullptr);
  }
  {  // the picture on the RG DS Plus's canvas (half of 1024x768): every line fits its 40 columns
    std::vector<uint32_t> a(512 * 384), b(512 * 384);
    const Canvas top{a.data(), 512, 384}, bottom{b.data(), 512, 384};
    EXPECT(scale_of(top) == 2 && row_of(top) == 28);
    const int cols = (512 - 2 * 6 * 2) / (text::kCellW * 2);
    State s = opened();
    View v;
    snprintf(v.clock, sizeof v.clock, "12:41");
    v.battery = 100;
    for (int i = 0; i < kSlots; ++i) snprintf(v.slot[i], sizeof v.slot[i], "12-14 12:31");
    for (int region = -1; region <= 2; ++region)
      for (int lang = 0; lang <= kLanguageMax; ++lang)
        for (int i = 0; i < kItems; ++i) {
          char val[48];
          s.sel = i, s.region = region, s.set.language = lang;
          value(s, v, i, val, sizeof val);
          EXPECT(int(strlen(label(i)) + strlen(val)) + 1 <= cols);
          EXPECT(int(strlen(hint(s, v))) <= cols);
        }
    s.region = -1, s.set.language = 0;
    // The size: every entry but the default says it can cost speed, chosen for the next start or
    // running already; a change says when it applies.
    s.sel = kRender;
    for (int now = -1; now < kRenders; ++now)
      for (int r = 0; r < kRenders; ++r) {
        s.set.render = r, v.render_now = now;
        const char* h = hint(s, v);
        EXPECT(int(strlen(h)) <= cols);
        EXPECT((strstr(h, "next start") != nullptr) == (r != now));
        EXPECT(kRenderList[r].costs == (r != 0));
        if (r != 0 || now == 0) EXPECT(strstr(h, "can cost speed") != nullptr || strstr(h, "Can cost speed") != nullptr);
      }
    s.set.render = 1, v.render_now = 0;
    EXPECT(kItems * list_row(s, bottom) + row_of(bottom) <= bottom.h &&
           list_row(s, bottom) == 32);  // the list and the hint line
    const int high = list_row(s, bottom);
    // The chosen row is one bar of the accent colour, as wide as the canvas.
    s.sel = kCounter;
    paint_bottom(s, v, bottom);
    EXPECT(count(bottom, kChosen) > 512 * high * 3 / 4 && count(bottom, kChosen) < 512 * high);
    EXPECT(bottom.px[(kCounter * high + 1) * 512] == kChosen);
    EXPECT(bottom.px[((kCounter + 1) * high + 5) * 512] == kPanel);
    EXPECT(count(bottom, kText) > 0 && count(bottom, kDanger) > 0);
    // The top: the game's picture shows through everywhere but the bars.
    say(s, "Slot 2 is empty.");
    paint_top(s, v, top);
    EXPECT(top.px[200 * 512 + 256] == kDim && (kDim >> 24) < 255);
    EXPECT(top.px[0] == kBar && top.px[383 * 512] == kBar);
    s.message[0] = '\0';
    paint_top(s, v, top);
    EXPECT(top.px[383 * 512] == kDim);
    // A toast: one bar at the lower edge, the rest clear.
    paint_toast("Saved: slot2", top);
    EXPECT(top.px[0] == 0 && top.px[200 * 512 + 256] == 0 && top.px[383 * 512] == kBar);
    // A small canvas (a 640x480 surface's half) draws at scale 1 and holds the list too.
    std::vector<uint32_t> sm(320 * 240);
    const Canvas small{sm.data(), 320, 240};
    EXPECT(scale_of(small) == 1 && kItems * list_row(s, small) + row_of(small) <= small.h &&
           list_row(s, small) == 20);
    paint_bottom(s, v, small);
    EXPECT(count(small, kChosen) > 0);
  }
  {  // the finger: the row under it is chosen while it is down, lifting it does what the row does
    State s = opened();
    View v;
    for (int i = 0; i < kSlots; ++i) snprintf(v.slot[i], sizeof v.slot[i], "12-14 12:31");
    for (const auto& size : {std::pair<int, int>{512, 384}, {320, 240}, {480, 360}}) {
      const Canvas c{nullptr, size.first, size.second};
      s = opened();
      s.region = 1;
      auto row_y = [&](int item) { return item * list_row(s, c) + list_row(s, c) / 2; };
      auto tap = [&](int x, int y) {
        touch(s, v, kFingerDown, x, y, c);
        return touch(s, v, kFingerUp, 0, 0, c);  // Android gives no point with the lift
      };
      const int label_x = 20, right = c.w - 8 * scale_of(c);
      auto lift = [&] { return touch(s, v, kFingerUp, 0, 0, c); };
      // Android can interrupt a confirmation. Neither a stale move nor a lift may revive it.
      for (int item : {kSaveState, kLoadState, kQuitGame, kRender}) {
        s = opened();
        s.sel = item;
        s.confirm = item == kQuitGame;
        const int x = item == kRender ? right : label_x;
        EXPECT(touch(s, v, kFingerDown, x, row_y(item), c) == kNone);
        EXPECT(touch(s, v, kFingerCancel, 0, 0, c) == kNone);
        EXPECT(!s.finger && s.finger_row == -1);
        EXPECT(touch(s, v, kFingerMove, x, row_y(kResume), c) == kNone);
        EXPECT(lift() == kNone && s.sel == item && s.set.render == 0 && s.slot == 1);
        const Action expected = item == kSaveState ? kSave : item == kLoadState ? kLoad :
                                item == kQuitGame ? kQuit : kSetting;
        EXPECT(tap(x, row_y(item)) == expected);
      }
      // A button takes over until the next finger down, even if it returns to the same target.
      s = opened();
      s.region = 1;
      EXPECT(touch(s, v, kFingerDown, label_x, row_y(kResume), c) == kNone);
      EXPECT(key(s, kKeyDown) == kRedraw && s.sel == kSaveState);
      EXPECT(lift() == kNone);
      for (int item : {kSaveState, kLoadState}) {
        s.sel = item;
        EXPECT(touch(s, v, kFingerDown, label_x, row_y(item), c) == kNone);
        EXPECT(key(s, kKeyRight) == kRedraw && s.slot == 2);
        EXPECT(lift() == kNone);
        EXPECT(touch(s, v, kFingerDown, right, row_y(item), c) == kNone);
        EXPECT(key(s, kKeyLeft) == kRedraw && s.slot == 1);
        EXPECT(lift() == kNone && s.slot == 1);
        EXPECT(touch(s, v, kFingerDown, label_x, row_y(item), c) == kNone);
        EXPECT(key(s, kKeyDown) == kRedraw);
        EXPECT(touch(s, v, kFingerMove, label_x, row_y(item), c) == kNone);
        EXPECT(key(s, kKeyUp) == kRedraw && s.sel == item);
        EXPECT(lift() == kNone);
      }
      EXPECT(touch(s, v, kFingerDown, label_x, row_y(kInfo), c) == kRedraw);
      EXPECT(key(s, kKeyAccept) == kRedraw && s.page == 1);
      EXPECT(lift() == kNone && s.page == 1);
      EXPECT(key(s, kKeyBack) == kRedraw && s.page == 0);
      EXPECT(tap(label_x, row_y(kControls)) == kRedraw && s.page == 2);
      EXPECT(touch(s, v, kFingerDown, label_x, row_y(kL2), c) == kNone);
      EXPECT(key(s, kKeyDown) == kRedraw && s.control == kR2);
      EXPECT(lift() == kNone);
      EXPECT(touch(s, v, kFingerDown, label_x, row_y(kR2), c) == kNone);
      EXPECT(key(s, kKeyBack) == kRedraw && s.page == 0);
      EXPECT(lift() == kNone && s.page == 0);
      EXPECT(tap(label_x, row_y(kResume)) == kClose);
      EXPECT(tap(label_x, row_y(kScreenshot)) == kShot && s.sel == kScreenshot);
      // A value: its right half one on, its left half one back, its label what A does.
      EXPECT(tap(right, row_y(kRender)) == kSetting && s.set.render == 1);
      char val[48];
      value(s, v, kRender, val, sizeof val);
      const int left = c.w - 6 * scale_of(c) - width(val, scale_of(c));
      EXPECT(tap(left, row_y(kRender)) == kSetting && s.set.render == 0);
      EXPECT(tap(label_x, row_y(kRender)) == kNone && s.set.render == 0);
      EXPECT(tap(label_x, row_y(kCounter)) == kSetting && s.set.counter == 1);
      // Load: the first tap only chooses it, its value turns the slot, the second tap loads.
      EXPECT(tap(label_x, row_y(kLoadState)) == kNone && s.sel == kLoadState);
      EXPECT(tap(right, row_y(kLoadState)) == kRedraw && s.slot == 2);
      EXPECT(tap(label_x, row_y(kLoadState)) == kLoad);
      EXPECT(tap(label_x, row_y(kSaveState)) == kNone && tap(label_x, row_y(kSaveState)) == kSave);
      // A slide: the row under the finger is the chosen one, and coming back is no second tap.
      EXPECT(touch(s, v, kFingerDown, label_x, row_y(kSaveState), c) == kNone);
      EXPECT(touch(s, v, kFingerMove, label_x, row_y(kLoadState), c) == kRedraw && s.sel == kLoadState);
      EXPECT(touch(s, v, kFingerMove, label_x, row_y(kSaveState), c) == kRedraw && s.sel == kSaveState);
      EXPECT(touch(s, v, kFingerUp, 0, 0, c) == kNone);
      // Quit asks; a tap elsewhere takes the question back.
      EXPECT(tap(label_x, row_y(kQuitGame)) == kRedraw && s.confirm);
      EXPECT(tap(label_x, row_y(kSaveState)) == kNone && !s.confirm && s.message[0] == '\0');
      EXPECT(tap(label_x, row_y(kQuitGame)) == kRedraw && tap(label_x, row_y(kQuitGame)) == kQuit);
      // The hint's line and a point off the screen are no row; a lift or a move without its down is nothing.
      const int sel = s.sel;
      EXPECT(tap(label_x, c.h - 2) == kNone && tap(-1000, -1000) == kNone && s.sel == sel);
      EXPECT(touch(s, v, kFingerMove, label_x, row_y(kResume), c) == kNone && s.sel == sel);
      EXPECT(touch(s, v, kFingerUp, label_x, row_y(kResume), c) == kNone);
      // The other pages.
      EXPECT(tap(label_x, row_y(kInfo)) == kRedraw && s.page == 1);
      EXPECT(tap(label_x, 10) == kRedraw && s.page == 0);
      EXPECT(tap(label_x, row_y(kControls)) == kRedraw && s.page == 2);
      EXPECT(tap(right, row_y(kDeadZone)) == kSetting && s.control == kDeadZone && s.set.dead_zone == 15);
      EXPECT(tap(label_x, row_y(kControlsBack)) == kRedraw && s.page == 0);
    }
  }
  {  // a slot's picture: made of a surface's part, kept, read back, shown in the middle of the top
    const int sw = 1024, sh = 768;  // the RG DS Plus's top, its picture 1024x614 with bars
    std::vector<uint8_t> surface(size_t(sw) * sh * 4, 0);
    for (int y = 77; y < 77 + 614; ++y)  // GL's rows: the upper half red, the lower one blue
      for (int x = 0; x < sw; ++x) {
        uint8_t* p = &surface[(size_t(y) * sw + x) * 4];
        p[0] = y >= 77 + 307 ? 200 : 0, p[2] = y >= 77 + 307 ? 0 : 200, p[3] = 255;
      }
    state_picture::Picture a, b;
    state_picture::make(surface.data(), sw, 0, 77, sw, 614, &a);
    EXPECT(a.w == 480 && a.h == 287 && a.rgb.size() == 480u * 287 * 3);
    EXPECT(a.rgb[0] == 200 && a.rgb[2] == 0 && a.rgb[a.rgb.size() - 3] == 0 && a.rgb.back() == 200);
    char path[600];
    snprintf(path, sizeof path, "%s/%s", argv[1], state_picture::kFile);
    EXPECT(state_picture::write(path, a) && state_picture::read(path, &b));
    EXPECT(b.w == a.w && b.h == a.h && b.rgb == a.rgb);
    EXPECT(truncate(path, 5000) == 0 && !state_picture::read(path, &b) && b.empty());
    snprintf(path, sizeof path, "%s/none.ppm", argv[1]);
    EXPECT(!state_picture::read(path, &b) && b.empty() && !state_picture::write(path, b));
    state_picture::make(nullptr, 0, 0, 0, 0, 0, &b);
    EXPECT(b.empty());
    for (const auto& size : {std::pair<int, int>{1024, 768}, {640, 480}, {1200, 720}}) {
      const int w = size.first, h = size.second;
      std::vector<uint32_t> px(size_t(w) * h);
      const Canvas c{px.data(), w, h};
      State s = opened();
      View v;
      snprintf(v.slot[0], sizeof v.slot[0], "12-19 12:31");
      v.picture = &a;
      s.sel = kLoadState;
      paint_top(s, v, c);
      const uint32_t red = rgba(200, 0, 0), blue = rgba(0, 0, 200);
      EXPECT(px[size_t(h / 2 - 20) * w + w / 2] == red && px[size_t(h / 2 + 20) * w + w / 2] == blue);
      EXPECT(px[size_t(h / 2 - 20) * w + w * 3 / 10 + 2] == red && px[size_t(h / 2 - 20) * w + w * 7 / 10 - 3] == red);
      EXPECT(px[size_t(h / 2) * w + w / 4] == kDim && px[size_t(h / 2) * w + w * 3 / 4] == kDim);
      EXPECT(count(c, kText) > 0);
      v.picture = nullptr;  // a slot of before, then an empty one
      paint_top(s, v, c);
      EXPECT(count(c, red) == 0 && count(c, kPanel) > 0 && count(c, kHint) > 0);
      v.slot[0][0] = '\0';
      paint_top(s, v, c);
      EXPECT(count(c, kPanel) > 0);
      s.sel = kResume;  // any other entry: the game's picture alone
      paint_top(s, v, c);
      EXPECT(count(c, kPanel) == 0 && px[size_t(h / 2) * w + w / 2] == kDim);
    }
  }
  {  // the PNG: the checksums' published values, then a file read back block by block
    EXPECT(png_store::crc32(0, reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xCBF43926u);
    EXPECT(png_store::adler32(1, reinterpret_cast<const uint8_t*>("Wikipedia"), 9) == 0x11E60398u);
    const uint32_t w = 300, h = 100;  // 90100 bytes of scanlines: two stored blocks
    std::vector<uint8_t> rgb(w * h * 3);
    for (size_t i = 0; i < rgb.size(); ++i) rgb[i] = uint8_t(i * 7 + i / 251);
    char path[600];
    snprintf(path, sizeof path, "%s/shot.png", argv[1]);
    EXPECT(png_store::write(path, rgb.data(), w, h));
    std::vector<uint8_t> f;
    if (FILE* in = fopen(path, "rb")) {
      uint8_t buf[4096];
      for (size_t n; (n = fread(buf, 1, sizeof buf, in)) > 0;) f.insert(f.end(), buf, buf + n);
      fclose(in);
    }
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    EXPECT(f.size() > 8 + 25 + 12 + 12 && memcmp(f.data(), sig, 8) == 0);
    std::vector<uint8_t> idat;
    int chunks = 0;
    bool crc_ok = true, end = false;
    for (size_t at = 8; at + 12 <= f.size() && !end;) {
      const uint32_t n = be32(&f[at]);
      if (at + 12 + n > f.size()) break;
      crc_ok = crc_ok && png_store::crc32(0, &f[at + 4], 4 + n) == be32(&f[at + 8 + n]);
      if (memcmp(&f[at + 4], "IHDR", 4) == 0) {
        EXPECT(n == 13 && be32(&f[at + 8]) == w && be32(&f[at + 12]) == h && f[at + 16] == 8 &&
               f[at + 17] == 2);
      } else if (memcmp(&f[at + 4], "IDAT", 4) == 0) {
        idat.assign(&f[at + 8], &f[at + 8] + n);
      } else if (memcmp(&f[at + 4], "IEND", 4) == 0) {
        end = n == 0 && at + 12 == f.size();
      }
      ++chunks, at += 12 + n;
    }
    EXPECT(chunks == 3 && crc_ok && end);
    EXPECT(idat.size() > 6 && (idat[0] * 256 + idat[1]) % 31 == 0 && (idat[0] & 15) == 8);
    std::vector<uint8_t> raw;
    size_t at = 2;
    bool last = false;
    while (!last && at + 5 <= idat.size()) {
      last = (idat[at] & 1) != 0;
      EXPECT((idat[at] >> 1) == 0);  // stored
      const uint32_t n = idat[at + 1] | uint32_t(idat[at + 2]) << 8;
      EXPECT((n ^ (idat[at + 3] | uint32_t(idat[at + 4]) << 8)) == 0xFFFF);
      if (at + 5 + n > idat.size()) break;
      raw.insert(raw.end(), &idat[at + 5], &idat[at + 5] + n);
      at += 5 + n;
    }
    EXPECT(last && raw.size() == size_t(h) * (1 + w * 3) && at + 4 == idat.size());
    if (last && at + 4 == idat.size())
      EXPECT(be32(&idat[at]) == png_store::adler32(1, raw.data(), raw.size()));
    bool same = raw.size() == size_t(h) * (1 + w * 3);
    for (uint32_t y = 0; same && y < h; ++y)
      same = raw[y * (1 + w * 3)] == 0 &&
             memcmp(&raw[y * (1 + w * 3) + 1], &rgb[y * w * 3], w * 3) == 0;
    EXPECT(same);
  }
  if (failures != 0) return 1;
  printf("PASS menu\n");
  return 0;
}
