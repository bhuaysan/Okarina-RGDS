// Device-only fixture for TouchTest.java. Use the real queue without a render thread, window,
// game or files. Inspect the action instead of executing it. Link only the reachable functions.
#include <jni.h>

#include "app.cpp"

void app_log(const char*, ...) {}

namespace {
boundary::Control control{};
const menu::Canvas canvas{nullptr, 320, 240};
menu::Action expected;
}  // namespace

extern "C" JNIEXPORT jint JNICALL Java_dev_okarina_app_TouchTest_setup(JNIEnv*, jclass, jint row) {
  input_attach(&control);
  input_place(0, 0, 640, 480, 320);
  g_menu_open = row != 0;
  g_menu = menu::State{};
  g_menu.open = row != 0;
  const int items[]{menu::kResume, menu::kSaveState, menu::kLoadState, menu::kQuitGame, menu::kCounter};
  const menu::Action actions[]{menu::kNone, menu::kSave, menu::kLoad, menu::kQuit, menu::kSetting};
  expected = actions[row];
  g_menu.sel = items[row];
  g_menu.confirm = g_menu.sel == menu::kQuitGame;
  return 2 * (g_menu.sel * menu::list_row(g_menu, canvas) + 5);
}

extern "C" JNIEXPORT jboolean JNICALL Java_dev_okarina_app_TouchTest_check(JNIEnv*, jclass, jint stage) {
  // 0: down, 1: cancelled or stale event, 2: fresh tap.
  if (!g_menu_open) {
    boundary::Input in;
    return boundary::read_input(control, &in) && in.touch_down == unsigned(stage == 0) &&
           in.touch_xy == (stage == 0 ? 20u | 5u << 16 : 0u);
  }
  MenuInput e;
  menu::View v;
  menu::Action got = menu::kNone;
  while (menu_pop(&e)) {
    if (got != menu::kNone || e.key < menu::kKeys || e.key > menu::kFingerCancel) return false;
    got = menu::touch(g_menu, v, menu::Finger(e.key), e.x / 2, e.y / 2, canvas);
  }
  return got == (stage == 2 ? expected : menu::kNone) && g_menu.finger == (stage == 0);
}
