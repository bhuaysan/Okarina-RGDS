// The Android equivalent of the Plus launcher's renderer options. The app
// process can run several Activities in succession. Keep paths and options
// local to the renderer, out of the process and guest environments.
#include "game.h"
#include "panel-size.h"
#include "shader_prep.h"
#include <jni.h>
#include <atomic>
#include <string>

int PanelScale = 2;
namespace {
std::string cache, game, code;
char key[65];
bool prepare;
std::atomic<jlong> progress{-1};
}

void boss::android_game(int scale, const char *files, const char *libs, const char *elf,
                        const char *romfs, bool warm) {
  PanelScale = scale;
  cache = files;
  code = cache + "/" + elf;
  game = *romfs == '/' ? romfs : cache + "/" + romfs;
  prepare = warm;
  progress.store(warm ? 0 : -1);
  // A snapshot stores portable SPIR-V, never the driver's pipeline binaries.
  auto build = shader_prep::build_id((std::string(libs) + "/liboot3d.so").c_str());
  auto image = shader_prep::build_id(code.c_str());
  snprintf(key, sizeof key, "%032llx%032llx", (unsigned long long)build, (unsigned long long)image);
  if (!build || !image) key[0] = 0;
}

const char *play_option(const char *name) {
  if (!strcmp(name, "XDG_CACHE_HOME")) return cache.c_str();
  if (!strcmp(name, "OKARINA_ROMFS")) return game.c_str();
  if (!strcmp(name, "OKARINA_ELF")) return code.c_str();
  if (!strcmp(name, "VK_PLAY_KEY")) return key;
  if (!strcmp(name, "VK_SKIP_PREPARE")) return prepare ? nullptr : "1";
  static const char *const enabled[] = {
      "DUAL_SCREEN", "SUBMIT_FIRST", "PACK_VERTEX", "KEEP_COMMANDS", "SECOND_COMMAND",
      "NATIVE_KEYS", "OVERLAP", "RECORD_AHEAD", "DEFER_IDLE", "DIRECT_PANEL", "QUICK_STORE",
      "REUSE_STATE", "STATE_TABLE", "TEXTURE_PAGES", "VK_PARALLEL_BOOT"};
  for (auto option : enabled)
    if (!strcmp(name, option)) return "1";
  return nullptr;
}

// Publish a consistent snapshot of the real counters for the blade and the
// legacy percentage view. High word: total. Low word: pipeline flag and done.
// -1 hides the overlay when the render callback can start the guest.
extern "C" void play_progress(unsigned done, unsigned total, int stages) {
  progress.store((jlong(total) << 32) | (stages ? 0 : 0x80000000u) | done);
}

void boss::android_ready() { progress.store(-1); }

extern "C" JNIEXPORT jlong JNICALL Java_dev_okarina_app_Main_vulkanProgress(JNIEnv*, jclass) {
  return progress.load();
}
