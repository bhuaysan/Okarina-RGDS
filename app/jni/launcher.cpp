// The same panel renderer as BananaOS, targeting an Android software bitmap.
#include <android/bitmap.h>
#include <jni.h>

#include <algorithm>
#include <string.h>
#include <string>

#include "../linux/text.h"
#include "romcore.h"
#include "menu.h"

// Choose Vulkan or GLES in Java using the same settings the menu reads at startup.
extern "C" JNIEXPORT jintArray JNICALL Java_dev_okarina_app_Launcher_displaySettings(
    JNIEnv* env, jclass, jstring path, jboolean dds) {
  const char* name = env->GetStringUTFChars(path, nullptr);
  if (!name) return nullptr;
  menu::Settings settings;
  menu::load(name, &settings);
  env->ReleaseStringUTFChars(path, name);
  const auto& view = menu::kAndroidViews[menu::android_view(settings.view, dds)];
  const jint values[] = {view.resolution, view.full, settings.counter};
  jintArray result = env->NewIntArray(3);
  if (result) env->SetIntArrayRegion(result, 0, 3, values);
  return result;
}

extern "C" JNIEXPORT jstring JNICALL Java_dev_okarina_app_Launcher_identify(
    JNIEnv* env, jclass, jstring path) {
  const char* name = env->GetStringUTFChars(path, nullptr);
  if (!name) return nullptr;
  const auto check = romcore::identify(name);
  env->ReleaseStringUTFChars(path, name);
  return env->NewStringUTF(check.kind == romcore::Kind::ok ? check.region.c_str()
                                                           : romcore::kind_name(check.kind));
}

extern "C" JNIEXPORT jint JNICALL Java_dev_okarina_app_Launcher_flashDuration(JNIEnv*, jclass) {
  return text::kFlashMs;
}

// Only the upper panel's copy instructions use this layout. Keep the
// controls at their usual scale so every touch row keeps its full height.
static void copy_guide(const text::Canvas& canvas, const char* heading, const char* copy,
                       const char* folder, const char* search, const char* note) {
  constexpr uint32_t bg = 0x182030, white = 0xf0f0e8, gold = 0xf8d050, muted = 0xabbad0;
  const int margin = canvas.height / 16;
  const int scale = std::max(1, canvas.width / 300);
  const int indent = margin + 3 * text::kCellW * scale;
  const auto block = [&](int x, int y, const char* label, int size, uint32_t color) {
    text::Canvas area{canvas.px + y * canvas.stride + x, canvas.width - margin - x,
                      canvas.height - y, canvas.stride};
    text::draw(area, label, size, 0, color, bg);
  };
  text::draw(canvas, heading, scale, margin, muted, bg);
  block(margin, 3 * margin, "1.", scale, gold);
  block(indent, 3 * margin, copy, scale, white);
  const int folderScale = std::min(scale + 1, (canvas.width - margin - indent) /
      (text::kCellW * int(strlen(folder) + 1)));
  block(indent, 7 * margin, folder, std::max(1, folderScale), gold);
  block(margin, 9 * margin, "2.", scale, gold);
  block(indent, 9 * margin, search, scale, white);
  block(margin, 14 * margin, note, scale, muted);
}

// Return the action row height so hit testing follows the actual glyph size.
extern "C" JNIEXPORT jint JNICALL Java_dev_okarina_app_Launcher_paint(
    JNIEnv* env, jclass, jobject bitmap, jboolean top, jstring label, jobjectArray guide,
    jint phase, jint done, jint total, jlong elapsed, jint finish) {
  AndroidBitmapInfo info{};
  void* pixels = nullptr;
  if (AndroidBitmap_getInfo(env, bitmap, &info) != ANDROID_BITMAP_RESULT_SUCCESS ||
      info.format != ANDROID_BITMAP_FORMAT_RGBA_8888 ||
      AndroidBitmap_lockPixels(env, bitmap, &pixels) != ANDROID_BITMAP_RESULT_SUCCESS)
    return 0;
  text::Canvas canvas{static_cast<uint32_t*>(pixels), int(info.width), int(info.height),
                      int(info.stride / 4)};
  const int scale = std::max(1, canvas.width / (top ? 240 : 165));
  const char* s = env->GetStringUTFChars(label, nullptr);
  if (s) {
    if (phase < 0 && top && guide && env->GetArrayLength(guide) == 4) {
      std::string fields[4];
      for (int i = 0; i < 4; ++i) {
        auto value = static_cast<jstring>(env->GetObjectArrayElement(guide, i));
        const char* bytes = env->GetStringUTFChars(value, nullptr);
        if (!bytes) break;
        fields[i] = bytes;
        env->ReleaseStringUTFChars(value, bytes);
        env->DeleteLocalRef(value);
      }
      copy_guide(canvas, s, fields[0].c_str(), fields[1].c_str(), fields[2].c_str(), fields[3].c_str());
    } else if (phase < 0) {
      text::draw(canvas, s, scale, canvas.height / 16, top ? 0xf0f0e8 : 0xf8d050, 0x182030);
    } else if (top) {
      const auto stage = phase == 1 ? text::Stage::Shaders : phase == 2 ? text::Stage::Pipelines
                       : phase == 3 ? text::Stage::Links : text::Stage::Materials;
      text::sword(canvas, {stage, unsigned(done), unsigned(total)}, elapsed, finish);
    } else {
      text::splash(canvas, s, elapsed);
    }
    env->ReleaseStringUTFChars(label, s);
    // text::Canvas is XRGB. The bitmap's bytes are R, G, B, A.
    for (int y = 0; y < canvas.height; ++y) {
      auto* row = canvas.px + y * canvas.stride;
      for (int x = 0; x < canvas.width; ++x) {
        const auto v = row[x];
        row[x] = 0xff000000u | ((v & 255) << 16) | (v & 0xff00) | ((v >> 16) & 255);
      }
    }
  }
  AndroidBitmap_unlockPixels(env, bitmap);
  return scale * text::kCellH;
}
